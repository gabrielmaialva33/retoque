#!/usr/bin/env python3
"""Host contracts and mutants for the post-NR picture adjustments (docs/dlssnr/design/post-adjust.md)."""
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
RETOQUE = ROOT / 'retoque'
OPTI = ROOT / 'OptiScaler'
sys.path.insert(0, str(HERE.parent / '_support'))
from nr_sources import renderer_source  # noqa: E402

FLAGS = [
    'g++', '-std=c++20', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
    '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer',
]

# The neutral gate, the white cap, the hue-preserving chroma scale and the HDR tone roll are the guards the review
# name: each mutant must fail cases.cpp.
RULE_MUTANTS = [
    ('neutral_no_longer_identity', 'shaders/dlssnr/precompile/dlssnr_post_adjust_rule.h',
     'if (PostAdjustNeutral(exposure, brightness, gamma, blacks, whites, contrast, temperature, saturation))\n'
     '        return v;',
     '((void) exposure, (void) brightness, (void) gamma, (void) blacks, (void) whites, (void) contrast, '
     '(void) temperature, (void) saturation);'),
    ('white_cap_removed', 'shaders/dlssnr/precompile/dlssnr_post_adjust_rule.h',
     '            float ratio = PASrgbDecode(t2) / y;\n'
     '            if (ratio > 1.0f)\n'
     '            {\n'
     '                const float m = max(max(light.x, light.y), light.z);\n'
     '                ratio = min(ratio, m > 1.0f ? 1.0f : 1.0f / m);\n'
     '            }',
     '            float ratio = PASrgbDecode(t2) / y;'),
    ('chroma_scale_breaks_hue', 'shaders/dlssnr/precompile/dlssnr_post_adjust_rule.h',
     'return PAOklabToLinear(float3(lab.x, lab.y * f, lab.z * f));',
     'return PAOklabToLinear(float3(lab.x, lab.y * f, lab.z));'),
    ('tone_roll_removed', 'shaders/dlssnr/precompile/dlssnr_post_adjust_rule.h',
     '    const float s = clamp((t - 0.6f) / (1.0f - 0.6f), 0.0f, 1.0f);\n'
     '    return 1.0f - s * s * (3.0f - 2.0f * s);',
     '    return 1.0f + 0.0f * t;'),
]

DEPENDENCIES = (
    'dlssnr/DlssNr_PostAdjust.h',
    'shaders/dlssnr/precompile/dlssnr_post_adjust_rule.h',
)


def check_source_guards(renderer: str, lifetime: str, internal: str, pass_cpp: str, vcxproj: str, filters: str) -> None:
    for item in (
        '..\\retoque\\dlssnr\\DlssNr_PostAdjust.h',
        '..\\retoque\\shaders\\dlssnr\\DlssNr_PostAdjust_Dx12.h',
        '..\\retoque\\shaders\\dlssnr\\precompile\\dlssnr_post_adjust_rule.h',
        '..\\retoque\\shaders\\dlssnr\\precompile\\DlssNr_PostAdjust_Shader.h',
        '..\\retoque\\shaders\\dlssnr\\DlssNr_PostAdjust_Dx12.cpp',
    ):
        assert vcxproj.count(f'Include="{item}"') == 1, f'OptiScaler.vcxproj missing {item}'
        assert filters.count(f'Include="{item}"') == 1, f'OptiScaler.vcxproj.filters missing {item}'

    # Off-path no-dispatch contract: the scratch is parked while every control is neutral, and the dispatch runs only
    # when an adjustment is wanted AND the resolve actually wrote the frame.
    assert 'const bool postAdjustWanted = DlssNr::PostAdjust::Requested(postAdjustParams);' in renderer
    assert 'if (!postAdjustWanted)\n        ParkNrResource(g_nr.postAdjustScratch);' in renderer
    assert re.search(r'if \(postAdjustWanted && wrote && desc\.MipLevels == 1', renderer), \
        'Dispatch does not gate the picture adjustments on postAdjustWanted && wrote'
    assert 'g_nr.postAdjust->Dispatch(cmdList, target, g_nr.postAdjustScratch, width, height,' in renderer, \
        'Dispatch does not invoke DlssNr_PostAdjust_Dx12::Dispatch on the composed output'
    assert 'cmdList->CopyResource(target, g_nr.postAdjustScratch);' in renderer, \
        'Dispatch does not copy the graded scratch back over the output'
    assert 'retireMismatch(g_nr.postAdjustScratch, width, height);' in renderer, \
        'Dispatch does not retire the picture-adjustment scratch on a changed contract'

    # The pass itself refuses a neutral set, so a caller that skips the gate still records nothing.
    assert 'if (DlssNr::PostAdjust::IsNeutral(p))\n        return false;' in pass_cpp, \
        'DlssNr_PostAdjust_Dx12::Dispatch does not refuse a neutral set'

    # Lifetime: the shader object and scratch are retired with the device, not leaked or freed under the GPU.
    assert 'DlssNr_PostAdjust_Dx12* postAdjust = nullptr;' in internal, \
        'NrState does not hold the picture-adjustment pass'
    assert 'ID3D12Resource* postAdjustScratch = nullptr;' in internal, \
        'NrState does not hold the picture-adjustment scratch'
    assert 'shaders.postAdjust = std::exchange(g_nr.postAdjust, nullptr);' in lifetime, \
        'device migration does not retire the picture-adjustment pass'
    assert 'delete retired.postAdjust;' in lifetime, \
        'retired picture-adjustment pass is not released'


with tempfile.TemporaryDirectory(prefix='nr-post-adjust-') as temp_dir:
    folder = Path(temp_dir)
    binary = folder / 'cases'
    subprocess.run(FLAGS + ['-I', str(RETOQUE), str(HERE / 'cases.cpp'), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
    print('PASS: adjustment math (neutral identity, hue, white cap, HDR highlights, tone roll, gamut) holds')

    for idx, (name, rel, old, new) in enumerate(RULE_MUTANTS):
        src_text = (RETOQUE / rel).read_text()
        assert src_text.count(old) == 1, f'rule mutant {name!r} no longer matches uniquely'
        overlay = folder / f'mutant_{idx}'
        for copied in DEPENDENCIES:
            dest = overlay / copied
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(RETOQUE / copied, dest)
        (overlay / rel).write_text(src_text.replace(old, new, 1))
        mutant_bin = overlay / 'cases'
        built = subprocess.run(FLAGS + ['-I', str(overlay), str(HERE / 'cases.cpp'), '-o', str(mutant_bin)],
                               capture_output=True)
        assert built.returncode == 0, f'rule mutant {name!r} failed to compile:\n{built.stderr.decode()}'
        ran = subprocess.run([str(mutant_bin)], capture_output=True)
        assert ran.returncode != 0, f'rule mutant {name!r} escaped cases.cpp'
    print(f'PASS: {len(RULE_MUTANTS)} rule mutants compile and fail cases.cpp')

renderer = renderer_source()
lifetime = (RETOQUE / 'shaders/dlssnr/DlssNr_Dx12_Lifetime.cpp').read_text(encoding='utf-8-sig')
internal = (RETOQUE / 'shaders/dlssnr/DlssNr_Dx12_Internal.h').read_text(encoding='utf-8-sig')
pass_cpp = (RETOQUE / 'shaders/dlssnr/DlssNr_PostAdjust_Dx12.cpp').read_text(encoding='utf-8-sig')
vcxproj = (OPTI / 'OptiScaler.vcxproj').read_text(encoding='utf-8-sig')
filters = (OPTI / 'OptiScaler.vcxproj.filters').read_text(encoding='utf-8-sig')
check_source_guards(renderer, lifetime, internal, pass_cpp, vcxproj, filters)

SOURCE_MUTANTS = [
    ('dispatch_without_wanted', renderer.replace('if (postAdjustWanted && wrote &&', 'if (wrote &&', 1), lifetime,
     internal, pass_cpp, vcxproj, filters),
    ('scratch_not_parked_when_off',
     renderer.replace('if (!postAdjustWanted)\n        ParkNrResource(g_nr.postAdjustScratch);', '', 1), lifetime,
     internal, pass_cpp, vcxproj, filters),
    ('no_copy_back', renderer.replace('cmdList->CopyResource(target, g_nr.postAdjustScratch);', '', 1), lifetime,
     internal, pass_cpp, vcxproj, filters),
    ('scratch_not_retired_on_change', renderer.replace('retireMismatch(g_nr.postAdjustScratch, width, height);', '', 1),
     lifetime, internal, pass_cpp, vcxproj, filters),
    ('pass_does_not_refuse_neutral', pass_cpp.replace('if (DlssNr::PostAdjust::IsNeutral(p))\n        return false;',
                                                      '', 1),
     renderer, lifetime, internal, vcxproj, filters),
    ('missing_vcxproj_unit', renderer,
     vcxproj.replace('<ClCompile Include="..\\retoque\\shaders\\dlssnr\\DlssNr_PostAdjust_Dx12.cpp" />', '', 1),
     filters, lifetime, internal, pass_cpp),
]
for name, mr, ml, mi, mp, mv, mf in SOURCE_MUTANTS:
    assert (mr, ml, mi, mp, mv, mf) != (renderer, lifetime, internal, pass_cpp, vcxproj, filters), \
        f'source mutant {name!r} did not apply'
    try:
        check_source_guards(mr, ml, mi, mp, mv, mf)
    except AssertionError:
        continue
    raise SystemExit(f'FAIL: source guard accepted mutant {name!r}')
print(f'PASS: {len(SOURCE_MUTANTS)} source mutants rejected')