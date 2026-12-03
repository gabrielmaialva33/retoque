#!/usr/bin/env python3
"""Release-while-off ([DlssNr] ReleaseWhenOff, docs/dlssnr/design/release-when-off.md).

Compiles the pure decision rule (retoque/dlssnr/DlssNr_MemoryRelease.h) under ASan/UBSan, plants mutants
into it that must fail, and checks the production wiring: config round trip, the tick's lock order and its
reuse of ParkUntrackedGeneration/TickNrRetired, the NR-off entry-point call sites, the DLSS-G out-of-VRAM
notes, the present-fence drain gate, and that native Vulkan and the menu get no control. No GPU.
"""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]

rule = (ROOT / 'retoque/dlssnr/DlssNr_MemoryRelease.h').read_text(encoding='utf-8-sig')
replay_clock = (ROOT / 'retoque/dlssnr/DlssNr_ReplayClock.h').read_text(encoding='utf-8-sig')
lifetime = (ROOT / 'retoque/shaders/dlssnr/DlssNr_Dx12_Lifetime.cpp').read_text(encoding='utf-8-sig')
dx12 = (ROOT / 'retoque/shaders/dlssnr/DlssNr_Dx12.cpp').read_text(encoding='utf-8-sig')
internal = (ROOT / 'retoque/shaders/dlssnr/DlssNr_Dx12_Internal.h').read_text(encoding='utf-8-sig')

CXX = ['g++', '-std=c++20', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
       '-fsanitize=address,undefined', '-fno-omit-frame-pointer']


def build_case(rule_text: str, out_dir: Path) -> Path:
    (out_dir / 'dlssnr').mkdir(parents=True, exist_ok=True)
    (out_dir / 'dlssnr/DlssNr_MemoryRelease.h').write_text(rule_text, encoding='utf-8')
    (out_dir / 'dlssnr/DlssNr_ReplayClock.h').write_text(replay_clock, encoding='utf-8')
    binary = out_dir / 'cases'
    subprocess.run(CXX + ['-I' + str(out_dir), '-I' + str(ROOT / 'retoque'),
                          str(HERE / 'cases.cpp'), '-o', str(binary)], check=True)
    return binary


with tempfile.TemporaryDirectory(prefix='retoque-nr-memory-release-') as folder:
    folder = Path(folder)
    baseline = build_case(rule, folder / 'base')
    subprocess.run([str(baseline)], check=True)

    mutants = (
        ('off timer ignored',
         'if (nowMs - *_offSinceMs < OffDelayMs)\n            return false;', ''),
        ('poll interval ignored',
         'if (_lastCheckMs && nowMs - *_lastCheckMs < PollMs)\n            return false;', ''),
        ('a frame NR ran on does not reset the timer', 'if (!nrOff || !hasOwner)', 'if (!nrOff && !hasOwner)'),
        ('nothing resident still due', 'if (!nrOff || !hasOwner)', 'if (!nrOff || hasOwner)'),
        ('off delay too short for quick toggles', 'OffDelayMs = 3000', 'OffDelayMs = 300'),
        ('headroom frees at exactly 1 GiB', '*headroomBytes < MinHeadroomBytes', '*headroomBytes <= MinHeadroomBytes'),
        ('unknown budget counts as no room',
         'if (budgetBytes == 0)\n        return std::nullopt; // no budget reported: unknown, not "no room"\n    ', ''),
        ('out-of-VRAM hint ignored',
         'if (sinceOutOfVramMs && *sinceOutOfVramMs <= OutOfVramWindowMs)',
         'if (false && sinceOutOfVramMs && *sinceOutOfVramMs <= OutOfVramWindowMs)'),
        ('out-of-VRAM window shrinks', '*sinceOutOfVramMs <= OutOfVramWindowMs', '*sinceOutOfVramMs < OutOfVramWindowMs'),
        ('hint reported as headroom', 'return Reason::DlssgOutOfVram;', 'return Reason::LowHeadroom;'),
    )
    for index, (label, old, new) in enumerate(mutants):
        assert rule.count(old) == 1, f'mutant target missing: {label}'
        assert old != new, label
        mutated = rule.replace(old, new)
        try:
            binary = build_case(mutated, folder / f'mutant-{index}')
        except subprocess.CalledProcessError:
            continue  # rejected at compile time, e.g. by the contract's pinned constants
        result = subprocess.run([str(binary)], capture_output=True)
        assert result.returncode != 0, 'surviving mutation: ' + label
    print(f'PASS: {len(mutants)} unsafe release-rule mutations rejected')


def body(text: str, signature: str) -> str:
    assert text.count(signature) == 1, f'expected one definition: {signature!r}'
    start = text.index(signature)
    brace = text.index('{', start)
    depth = 0
    for i in range(brace, len(text)):
        depth += (text[i] == '{') - (text[i] == '}')
        if depth == 0:
            return text[start:i + 1]
    raise AssertionError('unterminated: ' + signature)


# 1. The rule stays pure and stdlib-only: no Windows/D3D12/DXGI headers, no logging, its clock is the replay seam's.
for forbidden in ('#include <d3d', '#include <dxgi', '#include <windows', 'LOG_', 'Windows.h'):
    assert forbidden not in rule, forbidden
assert '#include "DlssNr_ReplayClock.h"' in rule
assert 'shyvortex-presr' in rule and 'GPL-3.0' in rule, 'the header must credit its source and licence'

# 2. Config round trip, all four points, default off.
config_h = (ROOT / 'OptiScaler/Config.h').read_text(encoding='utf-8-sig')
config_cpp = (ROOT / 'OptiScaler/Config.cpp').read_text(encoding='utf-8-sig')
assert 'CustomOptional<bool> DlssNrReleaseWhenOff { false };' in config_h
assert 'readBool("DlssNr", "ReleaseWhenOff")' in config_cpp[:config_cpp.index('bool Config::SaveIni()')]
assert 'ini.SetValue("DlssNr", "ReleaseWhenOff",' in config_cpp
ini = (ROOT / 'OptiScaler.ini').read_text(encoding='utf-8-sig')
assert re.search(r'docs/dlssnr/design/release-when-off\.md\r?\n; true or false - Default \(auto\) is false\r?\n'
                 r'ReleaseWhenOff=auto\r?$', ini, re.M)
config_md = (ROOT / 'Config.md').read_text(encoding='utf-8-sig')
assert re.search(r'Default \(auto\) is false\r?\nReleaseWhenOff=auto', config_md)

# 3. The tick: key checked before the lock, enabled re-read under it, no new free path, no waits.
tick = body(lifetime, 'void TickNrReleaseWhenOff()')
gate = tick.index('if (!Config::Instance()->DlssNrReleaseWhenOff.value_or_default())\n        return;')
assert gate < tick.index('std::lock_guard<std::mutex> nrLock(g_nrMutex);'), 'the key is read before the lock is taken'
enabled_recheck = tick.index('if (Config::Instance()->DlssNrEnabled.value_or_default())')
assert enabled_recheck > tick.index('nrLock(g_nrMutex)'), 'DlssNrEnabled is re-read under the lock'
assert tick.index('s_releaseWhenOff.Reset();\n        return;') > enabled_recheck, 'a mid-frame flip resets, then leaves'
assert tick.index('if (s_trackingTransition)') > enabled_recheck, 'never stacked onto the tracking transition'
assert 'ParkUntrackedGeneration(false);' in tick, 'the release is the migration detach, nothing else'
assert 's_releaseDrainPending.store(true' in tick
assert tick.index('ParkUntrackedGeneration(false);') < tick.index('s_releaseDrainPending.store(true'), \
    'the drain flag is armed after the park'
for forbidden in ('delete ', '->Release()', 'WaitFor', 'Sleep(', 'vkDeviceWaitIdle', 'WaitPresentLists',
                  'SetEventOnCompletion'):
    assert forbidden not in tick, f'no synchronous free or GPU wait in the tick: {forbidden}'
assert tick.index('AdvanceNrClock();') < tick.index('TickNrRetired();'), 'the collector steps in the normal order'
for fn in ('bool VideoMemory(', 'void TickNrRetired(', 'void ParkNrFeature(', 'void ParkNrResource(',
           'bool OffReleaseDrainPending()', 'void TickNrReleaseWhenOff()'):
    assert fn in lifetime or fn in internal, fn

# The timer is reset by every frame NR ran on, at the one place every running route passes.
advance = body(lifetime, 'void AdvanceNrClock()')
assert 'DlssNr::Submission::Advance(++g_nrTicks);' in advance
assert advance.index('DlssNr::Submission::Advance(++g_nrTicks);') < advance.index('s_releaseWhenOff.Reset();')

# 4. Every D3D12 NR-off entry branch ticks it, and the default path adds nothing else.
call_sites = [m for m in re.finditer(r'TickNrReleaseWhenOff\(\);', dx12)]
assert len(call_sites) == 5, f'expected five call sites, found {len(call_sites)}'
for entry in ('void RunPresentPass(', 'void EvaluateAfterUpscale(', 'bool EvaluateAtPresent(',
              'ScopedPreUpscale::ScopedPreUpscale(', 'bool EvaluateDx11SceneFrame('):
    start = dx12.index(entry)
    end = dx12.index('\n}\n', start)
    assert 'TickNrReleaseWhenOff();' in dx12[start:end], entry
present = body(dx12, 'void RunPresentPass(IDXGISwapChain3* swapchain, ID3D12CommandQueue* queue, bool fgHook, bool boundary)')
off_branch = present.index('if (!cfg.DlssNrEnabled.value_or_default())')
assert present.index('g_resetOnReturn = true;', off_branch) < present.index('TickNrReleaseWhenOff();', off_branch)
scene = body(dx12, 'bool EvaluateDx11SceneFrame(ID3D12GraphicsCommandList* list,')
assert scene.index('if (!nrEnabled)\n        TickNrReleaseWhenOff();') < scene.index('if (!frame.NativeDx11Scene || !nrEnabled)')
# And nothing else calls it anywhere in the codebase: the tick takes g_nrMutex, so a new caller is a reviewed
# lock-order event (nr-vulkan-present-host.md, "The driver-init gate", 2026-12-03).
allowed = {'retoque/shaders/dlssnr/DlssNr_Dx12.cpp',
           'retoque/shaders/dlssnr/DlssNr_Dx12_Internal.h',   # the declaration
           'retoque/shaders/dlssnr/DlssNr_Dx12_Lifetime.cpp',  # the definition
           'tests/nr-before-upscale/fakes.h'}                 # that harness's no-op fake
callers = sorted(str(p.relative_to(ROOT)) for root in ('OptiScaler', 'retoque', 'tests') for p in (ROOT / root).rglob('*')
                 if p.suffix in ('.cpp', '.h') and 'artifacts' not in p.parts
                 and 'TickNrReleaseWhenOff()' in p.read_text(errors='ignore'))
assert set(callers) <= allowed, f'new TickNrReleaseWhenOff caller/reference: {callers}'
assert 'retoque/shaders/dlssnr/DlssNr_Dx12.cpp' in callers

# 5. The present-fence notifier keeps the fence moving only while a release drain is outstanding; at the
#    default the NR-off path still returns before any COM/hook work.
note = body(dx12, 'void NoteSwapchainPresented(ID3D12CommandQueue* queue, PresentSignalSource source)')
assert ('if (!cfg.DlssNrEnabled.value_or_default() && !OffReleaseDrainPending())\n        return;') in note
for earlier in ('State::Instance().isShuttingDown', 'OffReleaseDrainPending()', 'Consumers::HandOverIfCompeting()'):
    assert note.index(earlier) < note.index('NrRealObject('), earlier
# The drain flag is read without the NR lock: it is atomic storage beside the tracker it belongs to.
state_block = lifetime[lifetime.index('DlssNr::MemoryRelease::Tracker s_releaseWhenOff;'):]
assert 'std::atomic<bool> s_releaseDrainPending { false };' in state_block
assert 'load(std::memory_order_acquire)' in body(lifetime, 'bool OffReleaseDrainPending()')

# 6. DLSS-G out-of-VRAM is noted where such a refusal can arrive; both results pass through unchanged.
hooks = (ROOT / 'OptiScaler/hooks/Streamline_Hooks.cpp').read_text(encoding='utf-8-sig')
hook_fn = body(hooks, 'sl::Result StreamlineHooks::hkslDLSSGSetOptions(const sl::ViewportHandle& viewport,')
assert hook_fn.count('NoteOutOfVram(DlssNr::MemoryRelease::NowMs())') == 1
assert 'if (result == sl::Result::eWarnOutOfVRAM)' in hook_fn
record_lambda = hook_fn[hook_fn.index('const auto recordGameRequest'):hook_fn.index('return result;')]
assert 'NoteOutOfVram' in record_lambda, 'the note rides the existing result-recording lambda'
dlssg = (ROOT / 'OptiScaler/framegen/dlssg/DLSSG_Common.cpp').read_text(encoding='utf-8-sig')
set_options = body(dlssg, 'bool DLSSG_Common::SetOptions(bool gameMarkersReachStreamline)')
assert set_options.count('NoteOutOfVram(DlssNr::MemoryRelease::NowMs())') == 1
assert set_options.index('NoteOutOfVram') < set_options.index("LOG_ERROR(\"Couldn't set DLSSG options"), \
    'noted on the same failure the log line reports'
for path, text in (('Streamline_Hooks.cpp', hooks), ('DLSSG_Common.cpp', dlssg)):
    assert '#include <dlssnr/DlssNr_MemoryRelease.h>' in text, path

# 7. No menu control and no Vulkan wiring: the key is ini-only and D3D12-only.
menu = (ROOT / 'retoque/dlssnr/DlssNr_Menu.cpp').read_text(encoding='utf-8-sig')
assert 'ReleaseWhenOff' not in menu, 'release-while-off gets no menu control'
for vk in (ROOT / 'retoque').rglob('*Vk*'):
    if vk.suffix in ('.cpp', '.h'):
        text = vk.read_text(encoding='utf-8-sig', errors='replace')
        assert 'ReleaseWhenOff' not in text and 'MemoryRelease' not in text, vk.name

# 8. Project entries, design note, capabilities row.
vcxproj = (ROOT / 'OptiScaler/OptiScaler.vcxproj').read_text(encoding='utf-8-sig')
filters = (ROOT / 'OptiScaler/OptiScaler.vcxproj.filters').read_text(encoding='utf-8-sig')
assert '<ClInclude Include="..\\retoque\\dlssnr\\DlssNr_MemoryRelease.h" />' in vcxproj
assert 'DlssNr_MemoryRelease.h' in filters
note_doc = (ROOT / 'docs/dlssnr/design/release-when-off.md')
assert note_doc.is_file()
note_text = note_doc.read_text(encoding='utf-8-sig')
for token in ('ReleaseWhenOff', '2708b9a6', '6ce814b5', 'b2d19482', 'Host evidence only'):
    assert token in note_text, token
capabilities = (ROOT / 'docs/capabilities.md').read_text(encoding='utf-8-sig')
assert 'ReleaseWhenOff=false' in capabilities and 'release-when-off.md' in capabilities

print('PASS: config round trip, tick lock order and retirement reuse, five NR-off call sites, fence drain gate, '
      'DLSS-G out-of-VRAM notes, no menu/Vulkan control, project and docs entries')
