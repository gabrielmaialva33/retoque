#!/usr/bin/env python3
"""The effect reading (docs/dlssnr/design/effect-reading.md): the production rule under ASan/UBSan, and source guards
that it costs nothing while the menu is closed. No GPU, no shader compile."""
from pathlib import Path
import subprocess
import sys
import tempfile
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / '_support'))
from nr_sources import renderer_source  # noqa: E402

here = Path(__file__).resolve().parent
root = here.parents[1]
renderer = renderer_source()
menu = (root / 'retoque/dlssnr/DlssNr_Menu.cpp').read_text()
shader = (root / 'retoque/shaders/dlssnr/precompile/dlssnr_pulse.hlsl').read_text()


def body(text, signature):
    text = text[text.index(signature):]
    return text[:text.index('\n}\n')]


# Only the menu's ask makes the renderer measure, and only the panel asks.
assert renderer.count('g_effectAskedAtMs = NowMs();') == 1
assert 'g_effectAskedAtMs = NowMs();' in body(renderer, 'Effect::Reading GetEffectReading()')
callers = [p for d in ('OptiScaler', 'retoque') for p in (root / d).rglob('*.cpp')
           if 'GetEffectReading()' in p.read_text(errors='ignore')]
assert sorted(p.name for p in callers) == ['DlssNr_Dx12.cpp', 'DlssNr_Menu.cpp'], callers
assert menu.count('GetEffectReading()') == 1
assert 'if (enabled && !vulkan && routeNotice == nullptr && DlssNr::IsRunning())\n            RenderEffectReading(config);' in menu
wanted = body(renderer, 'static bool EffectWanted(const Config& cfg)')
assert 'Effect::Asked(g_effectAskedAtMs.load(), NowMs()) &&' in wanted and 'Effect::Measurable(' in wanted

# Decided once a frame: the untouched copy the reading needs is kept on exactly the frames that are measured.
dispatch = renderer[renderer.index('bool DlssNr_Dx12::Dispatch('):]
assert dispatch.count('EffectWanted(cfg)') == 1
assert (dispatch.index('const bool effectWanted = EffectWanted(cfg);') < dispatch.index('!effectWanted &&')
        < dispatch.index('OriginalInTargetUsable(') < dispatch.index('effectWanted, isHdrBuffer, target,'))

# A frame counts by what was true when it was recorded, not when its readback arrived, and a stale one not at all.
update = body(renderer, 'void UpdatePulse(')
assert update.index('if (slot.stale)') < update.index('if (effect && slot.effect)')
assert 'EffectSample(done[k], slot.linearLight)' in update
assert 'slot.effect = effect;' in update and 'slot.linearLight = linearLight;' in update
assert 'ResetEffect();' in body(renderer, 'static void StopPulseLocked()')

# The channel the rule reads is the one the shader writes, per pixel and before the tile is summed.
assert 'Luma(abs(shown - frame))' in shader and 'gGrid[groupId.xy] = gSum[0];' in shader

print('PASS: measured only while the panel asks, decided once a frame, frames judged by their own state', flush=True)
with tempfile.TemporaryDirectory(prefix='optiscaler-nr-effect-') as directory:
    binary = str(Path(directory) / 'cases')
    subprocess.run(['g++', '-std=c++20', '-O1', '-g', '-Wall', '-Wextra', '-Wno-missing-field-initializers', '-Werror',
                    '-fsanitize=address,undefined', '-fno-omit-frame-pointer', '-I', str(root / 'retoque'),
                    str(here / 'cases.cpp'), '-o', binary], check=True)
    subprocess.run([binary], check=True)
