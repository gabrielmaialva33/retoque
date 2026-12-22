#!/usr/bin/env python3
"""Host contracts and mutants for re-applied NR passes (docs/dlssnr/design/2026-12-22-reapply-pass.md)."""
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
RETOQUE = ROOT / 'retoque'
sys.path.insert(0, str(HERE.parent / '_support'))
from nr_sources import renderer_source  # noqa: E402

FLAGS = ['g++', '-std=c++20', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
         '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer']
POLICY = 'dlssnr/DlssNr_Reapply.h'
RULE = 'shaders/dlssnr/precompile/dlssnr_reapply_rule.h'
CHAIN = 'dlssnr/DlssNr_Chain.h'
CONFIG = 'dlssnr/DlssNr_PassSettings.h'
COPIED = (POLICY, RULE, CHAIN, CONFIG, 'dlssnr/DlssNr_PassClamp.h',
          'shaders/dlssnr/precompile/dlssnr_pass_clamp_rule.h')

RULE_MUTANTS = [
    ('first pass re-applies', POLICY, 'return pass > 0 && pass < passes.Count', 'return pass < passes.Count'),
    ('run passes the count', POLICY, 'pass < passes.Count && pass < passes.Settings.size()',
     'pass < passes.Settings.size()'),
    ('target may be what the model was shown', POLICY, 'if (first != answer && first != shown)',
     'if (first != answer)'),
    ('spare never allocated', POLICY, '            return true;\n    return false;', '            return false;\n    return false;'),
    ('spare allocated under the clamp', POLICY, 'if (clampActive)\n        return false;', '(void) clampActive;'),
    ('unbounded gain', POLICY, 'std::clamp(configured, 0.0f, MaxGain)', 'configured'),
    ('change not repeated', RULE, 'base + gain * (base - from)', 'base + gain * (from - base)'),
    ('passthrough crushed to one', RULE, 'max(1.0f, max(base, from))', '1.0f'),
    ('non-finite answer turns grey', RULE, 'isfinite(answer) ? answer : (isfinite(shown) ? shown : 0.0f)',
     'isfinite(answer) ? answer : 0.5f'),
    ('output follows pass parity', CHAIN, 'return answer == first ? second : first;',
     'return completed % 2 == 0 ? first : second;'),
    ('re-applied passes counted as models', CHAIN, 'return completed - reapplied;', 'return completed;'),
    ('first pass keeps the key', CONFIG, 'if (index == 0) // the first pass always runs the model\n        value.Reapply.reset();', ''),
    ('ignored settings still count', CONFIG, '        DlssNrResolvedPassSettings reapplied;',
     '        DlssNrResolvedPassSettings reapplied = master;'),
]


def build(include: Path, binary: Path) -> subprocess.CompletedProcess:
    return subprocess.run([*FLAGS, '-I', str(include), str(HERE / 'cases.cpp'), '-o', str(binary)],
                          capture_output=True, text=True)


with tempfile.TemporaryDirectory(prefix='nr-reapply-') as temporary:
    folder = Path(temporary)
    built = build(RETOQUE, folder / 'cases')
    assert built.returncode == 0, built.stderr
    subprocess.run([str(folder / 'cases')], check=True)
    print('PASS: re-apply math, settings and surface routing hold for every shape of 1..10 passes, clamp on and off')
    for index, (name, rel, old, new) in enumerate(RULE_MUTANTS):
        text = (RETOQUE / rel).read_text()
        assert text.count(old) == 1, f'mutant {name!r} no longer matches uniquely'
        overlay = folder / f'mutant-{index}'
        for copied in COPIED:
            (overlay / copied).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(RETOQUE / copied, overlay / copied)
        (overlay / rel).write_text(text.replace(old, new))
        built = build(overlay, overlay / 'cases')
        assert built.returncode == 0, f'mutant {name!r} does not compile:\n{built.stderr}'
        assert subprocess.run([str(overlay / 'cases')], capture_output=True).returncode != 0, f'mutant {name!r} escaped'
    print(f'PASS: {len(RULE_MUTANTS)} rule mutants compile and fail')


def guards(renderer: str) -> None:
    """What the renderer must do around the rules the cases above run."""
    def flat(text: str) -> str:
        return re.sub(r'\s+', ' ', text)

    dispatch = flat(renderer[renderer.index('bool DlssNr_Dx12::Dispatch('):])
    build_loop = dispatch[dispatch.index('Build at most one extra instance'):]
    assert build_loop.index('if (DlssNr::Reapply::IsReapplied(passSnapshot, i)) continue;') < \
           build_loop.index('if (g_nr.passFailed[i])'), 'a re-applied pass must not reach the instance build'
    assert 'if (g_nr.passFeature[i] && (i >= passSnapshot.Count || DlssNr::Reapply::IsReapplied(passSnapshot, i) ||' \
        in dispatch, 'a pass that starts re-applying must give its model back'

    run = dispatch[dispatch.index('DlssNr::Reapply::Run(passSnapshot, i)'):]
    run = run[:run.index('i += run - 1;')]
    assert 'auto* shown = prevPassInput;' in run and 'auto* changed = chain.answer;' in run
    assert 'DlssNr::Reapply::Target(changed, shown, chain.first, chain.second, g_nr.passReapplySpare)' in run
    assert 'static_cast<float>(run) * reapplyGain' in run
    assert 'g_nr.passReset[covered] = false;' in run, \
        'a reset left pending on a pass without a model would force a model frame forever'
    # Every transition into the read state has its way back.
    into = 'D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE'
    back = 'D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS'
    for name in ('changed', 'shown'):
        assert run.count(f'Barrier(cmdList, {name}, {into})') == run.count(f'Barrier(cmdList, {name}, {back})') == 1
    assert run.count('if (shown != modelInput)') == 2, 'the proxy already rests readable'

    assert 'timing.FinishOnScopeExit(carried ? 0u : chain.Models(), timingComplete);' in dispatch, \
        'GPU timing compares the model calls it bracketed with this count'
    assert 'cadenceSettings = Cadence::Mix(cadenceSettings, pass.Reapply ? 1u : 0u);' in dispatch
    assert 'cadenceSettings = Cadence::Mix(cadenceSettings, reapplyGain);' in dispatch

    for start, end in (('static void ParkUntrackedGeneration(', 'bool SecondGenerationFits('),
                       ('bool MakeRoomForGeneration()\n{', 'void ParkAltSurfaces()'),
                       ('void ParkAltSurfaces()', 'bool AltSurfacesFit('),
                       ('void ReleaseSurfacesIfFormatChanged(', 'void ParkNrClone(')):
        assert 'passReapplySpare' in renderer[renderer.index(start):renderer.index(end)], start
    assert 'shaders.passReapply = std::exchange(g_nr.passReapply, nullptr);' in renderer
    assert 'delete retired.passReapply;' in renderer and 'delete g_nr.passReapply;' in renderer


source = renderer_source()
guards(source)
SOURCE_MUTANTS = [
    ('instance built for a re-applied pass', 'if (DlssNr::Reapply::IsReapplied(passSnapshot, i))\n                continue;', ';'),
    ('pending reset kept', 'g_nr.passReset[covered] = false;', ';'),
    ('gain of one pass for the run', 'static_cast<float>(run) * reapplyGain', 'reapplyGain'),
    ('timing counts re-applied passes', 'carried ? 0u : chain.Models(), timingComplete', 'carried ? 0u : chain.completed, timingComplete'),
    ('shader leaked with its generation', 'delete retired.passReapply;', ''),
    ('spare left in the other format', 'std::swap(g_nr.passReapplySpare, alt.passReapplySpare);', ''),
    ('stale carried edit after a gain change', 'cadenceSettings = Cadence::Mix(cadenceSettings, reapplyGain);', ';'),
]
for name, old, new in SOURCE_MUTANTS:
    assert source.count(old) == 1, f'source mutant {name!r} matches {source.count(old)} times'
    try:
        guards(source.replace(old, new))
    except (AssertionError, ValueError):
        continue
    raise SystemExit(f'FAIL: source mutant {name!r} accepted')
print(f'PASS: renderer wiring holds; {len(SOURCE_MUTANTS)} source mutants rejected')



def vulkan_guards(route: str) -> None:
    """Both native Vulkan routes repeat the change between the model and the resolve."""
    def flat(text: str) -> str:
        return re.sub(r'\s+', ' ', text)

    prepare = flat(route[route.index('uint32_t PrepareReapply('):route.index('OwnedImage* RecordReapply(')])
    assert 'Reapply::Run(cfg.GetDlssNrPassSnapshot(), 1) : 0;' in prepare
    assert 'vkCmd' not in prepare and 'Transition' not in prepare, 'preparation records nothing'
    record = flat(route[route.index('OwnedImage* RecordReapply('):route.index('const char* PrepareGuideMatch(')])
    assert 'static_cast<float>(run) * gain' in record
    assert record.index('{ &g_vk.reapplied, VK_IMAGE_LAYOUT_GENERAL }') < record.index('g_vk.reapply.Record(') < \
        record.index('Transition(cmd, g_vk.reapplied, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)')

    for start, end in (('void EvaluateAfterUpscaleVk(', 'static bool RecordPreUpscaleVk('),
                       ('static bool RecordPreUpscaleVk(', 'std::atomic_flag g_preBorrow')):
        body = flat(route[route.index(start):route.index(end)])
        order = [body.index(step) for step in
                 ('.Pin(*recording, { g_vk.recording })', '= PrepareReapply(workWidth, workHeight);',
                  ' BeginRouteRecording();', 'const int evaluated = g_fwd.evaluate(',
                  'reapplyRun ? RecordReapply(cmdBuffer, *modelInput, reapplyRun) : &g_vk.output;',
                  'ImageInfoOf(*answer)', 'resolve, width, height, resolveProxy->view')]
        assert order == sorted(order), f'{start}: {order}'
        assert 'DestroyImage(g_vk.reapplied);' in body, 'a resize must drop the old size'

    begin = route[route.index('void BeginRouteRecording()'):]
    assert '&g_vk.reapplied' in begin[:begin.index('}')], 'a discarded recording must not lend its layout'
    assert 'RetireImage(g_vk.reapplied);' in route and '[retired = g_vk.reapply]() mutable' in route
    assert 'g_vk.reapplied = OwnedImage {};\n        g_vk.reapply.Abandon();' in route, 'a lost device takes both'


route = (RETOQUE / 'dlssnr/DlssNrFeature_Vk.cpp').read_text()
vulkan_guards(route)
VULKAN_MUTANTS = [
    ('gain of one pass for the run', 'static_cast<float>(run) * gain', 'gain'),
    ('layout kept from a discarded recording', '&g_vk.motionMatched, &g_vk.reapplied }', '&g_vk.motionMatched }'),
    ('shader leaked with its generation', '[retired = g_vk.reapply]() mutable', '[]() mutable'),
    ('old size kept', 'DestroyImage(g_vk.reapplied);\n        g_vk.reapplyRetryMs = 0;', ''),
    ('supersampling averages the unrepeated answer', 'ImageInfoOf(*answer)', 'ImageInfoOf(g_vk.output)'),
]
for name, old, new in VULKAN_MUTANTS:
    assert old in route, f'Vulkan mutant {name!r} no longer matches'
    try:
        vulkan_guards(route.replace(old, new))
    except (AssertionError, ValueError):
        continue
    raise SystemExit(f'FAIL: Vulkan mutant {name!r} accepted')
print(f'PASS: both native Vulkan routes are wired; {len(VULKAN_MUTANTS)} source mutants rejected')

for project in ('OptiScaler.vcxproj', 'OptiScaler.vcxproj.filters'):
    text = (ROOT / 'OptiScaler' / project).read_text(encoding='utf-8-sig')
    for item in ('dlssnr\\DlssNr_Reapply.h', 'shaders\\dlssnr\\DlssNr_Reapply_Dx12.h',
                 'shaders\\dlssnr\\DlssNr_Reapply_Dx12.cpp', 'shaders\\dlssnr\\precompile\\dlssnr_reapply_rule.h',
                 'shaders\\dlssnr\\precompile\\DlssNr_Reapply_Shader.h', 'shaders\\dlssnr\\DlssNr_Reapply_Vk.h',
                 'shaders\\dlssnr\\DlssNr_Reapply_Vk.cpp', 'shaders\\dlssnr\\precompile\\DlssNr_Reapply_Shader_Vk.h'):
        assert text.count(f'Include="..\\retoque\\{item}"') == 1, f'{project} missing {item}'
config = (ROOT / 'OptiScaler/Config.cpp').read_text(encoding='utf-8-sig')
assert 'DlssNrReapplyGain.set_from_config(readFloat("DlssNr", "ReapplyGain"));' in config
assert 'ini.SetValue("DlssNr", "ReapplyGain"' in config
ini = (ROOT / 'OptiScaler.ini').read_text(encoding='utf-8-sig')
assert '\nReapplyGain=auto\n' in ini.replace('\r\n', '\n') and '; Reapply (Pass2 and later)' in ini
print('PASS: project files, configuration and ini documentation carry the feature')
