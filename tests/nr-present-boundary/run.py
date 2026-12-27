#!/usr/bin/env python3
"""Exercise DlssNr::PresentBoundary: the present pass under the game's own DLSS-G, and the source guards that keep
both routes deciding through it."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / '_support'))
from nr_sources import renderer_source  # noqa: E402  every DlssNr_Dx12*.cpp unit, in a fixed order

here = Path(__file__).resolve().parent
root = here.parents[1]

# Source guards. The decision is only worth testing if production makes it here, so both call sites must go through
# the header, and the inline conditions they replaced must not come back beside it.
source = renderer_source()
run_present = source[source.index('void RunPresentPass('):]
run_present = run_present[:run_present.index('\n}\n')]
failures = []
if 'PresentBoundary::Decide(' not in run_present:
    failures.append('RunPresentPass no longer decides through PresentBoundary::Decide')
if 'PresentVerdict::Declined' not in run_present:
    failures.append('RunPresentPass no longer handles the Declined verdict')
if 'UpscaledDefersToPresent(' not in source or 'UpscaledCapturesForPresent(' not in source:
    failures.append('the upscaled route no longer asks PresentBoundary whether to defer and capture')
if re.search(r'hookMethod\s*==\s*0\s*&&\s*(g_temporalValid\.load\(\)\s*&&\s*)?PresentHookLive\(\)', source):
    failures.append('an inline Auto deferral (hookMethod == 0 && PresentHookLive()) is back beside the header')
# Step 0's probe (DlssNr_SlBoundaryProbe.cpp) only watches. It installs nothing outside [DlssNr] Enabled with
# HookMethod=2, every note returns at once when it is not installed, and each call site is there exactly once.
probe = (root / 'retoque/dlssnr/DlssNr_SlBoundaryProbe.cpp').read_text(encoding='utf-8-sig')
install = probe[probe.index('void DlssNr::SlBoundaryProbe::Install('):]
install = install[:install.index('\n}\n')]
gate = 'if (interposer == nullptr || !cfg.DlssNrEnabled.value_or_default() || cfg.DlssNrHookMethod.value_or_default() != 2)'
if gate not in install or install.index(gate) > install.index('DetourTransactionBegin()'):
    failures.append('the probe can install without [DlssNr] Enabled and HookMethod=2')
for note in ('NoteWrappedPresent(', 'NoteDlssgEvaluate(', 'NoteExecute('):
    body = probe[probe.index(f'void DlssNr::SlBoundaryProbe::{note}'):]
    first = body[body.index('{') + 1:].lstrip()
    if note == 'NoteDlssgEvaluate(':
        # Camera reset observation is independent of this diagnostic probe, but still NR-gated.
        reset_prefix = '''if (Config::Instance()->DlssNrEnabled.value_or_default() && params != nullptr)
    {
        unsigned int reset = 0;
        unsigned int multiFrameIndex = 1;
        params->Get("DLSSG.MultiFrameIndex", &multiFrameIndex);
        if (multiFrameIndex <= 1 && params->Get("DLSSG.Reset", &reset) == NVSDK_NGX_Result_Success)
            PresentReset::Instance().Observe(true, reset != 0);
    }'''
        assert first.startswith(reset_prefix), 'NGX reset forwarding changed outside its NR-only contract'
        first = first[len(reset_prefix):].lstrip()
    if not first.startswith('if (!g_installed.load()'):
        failures.append(f'{note} does work before checking that the probe is installed')
for hook in ('hkPresent(', 'hkPresent1('):
    # The definition, not the forward declaration: the signature followed by a body.
    definition = re.search(r'HRESULT STDMETHODCALLTYPE ' + re.escape(hook) + r'[^;{]*\)\n\{', probe)
    body = probe[definition.end():] if definition else ''
    body = body[:body.index('\n}\n')] if body else ''
    if not body.lstrip().startswith('if (!g_installed.load())'):
        failures.append(f'{hook} does work before checking that the probe is installed')
sites = {
    'OptiScaler/hooks/Streamline_Hooks.cpp': ('DlssNr::SlBoundaryProbe::Install(slInterposer);',
                                              'DlssNr::SlBoundaryProbe::Uninstall();'),
    'OptiScaler/inputs/NVNGX_DLSS_Dx12.cpp': ('DlssNr::SlBoundaryProbe::NoteDlssgEvaluate(InCmdList, InParameters);',),
    'OptiScaler/resource_tracking/ResTrack_dx12.cpp': (
        'DlssNr::SlBoundaryProbe::NoteExecute(This, NumCommandLists, ppCommandLists);',),
    'retoque/shaders/dlssnr/DlssNr_Dx12.cpp': ('DlssNr::SlBoundaryProbe::NoteWrappedPresent(queue, fgHook);',),
}
for path, calls in sites.items():
    text = (root / path).read_text(encoding='utf-8-sig')
    for call in calls:
        if text.count(call) != 1:
            failures.append(f'{path}: expected one {call}')

# Step 1: the boundary runs the pass before forwarding, on the game's native queue, and the entries below it stand down
# while it is live; at the boundary PresentSync=auto does not wait.
enter = probe[probe.index('void Enter(IUnknown* swapchain, UINT flags)'):]
enter = enter[:enter.index('\n}\n')]
if enter.count('DlssNr::RunPresentPass(sc3, queue, false, true);') != 1:
    failures.append('the boundary no longer runs the present pass (RunPresentPass(..., boundary=true)) in Enter')
if 'g_gameQueueNative.load()' not in enter:
    failures.append('the boundary pass is not submitted on the game\'s native queue')
stand_down = 'else if (entry == Entry::BelowBoundary)\n    {\n        return;\n    }'
if stand_down not in run_present or run_present.index(stand_down) > run_present.index('++g_presentFlip;'):
    failures.append('the entries below the boundary do not stand down, uncounted, while it is live')
# Which entry has the frame is asked once and answered by DecideEntry; the conditions it replaced, written out three
# times in the pass, must not come back beside it.
if run_present.count('PresentBoundary::DecideEntry(PresentEntryInputs(fgHook, boundary))') != 1:
    failures.append('RunPresentPass does not ask DecideEntry exactly once')
for inline in ('BoundaryLive()', 'FGInput::Synthesized', 'currentFGSwapchain', 'kFgHookTimeout'):
    if inline in re.sub(r'//[^\n]*', '', run_present):
        failures.append(f'RunPresentPass reads {inline} itself again instead of asking DecideEntry')
if run_present.index('if (entry != Entry::BelowFgHook)\n        ++g_presentFlip;') > run_present.index('const auto verdict = decide();'):
    failures.append('a present is no longer counted before its verdict')
if 'syncInputs.boundary = boundary;' not in run_present:
    failures.append('PresentSync is not told the pass ran at the boundary')

if failures:
    for failure in failures:
        print(f'FAIL: {failure}')
    sys.exit(1)
print('PASS: both routes decide through DlssNr_PresentBoundary.h; the boundary installs only with HookMethod=2, '
      'runs the pass before forwarding on the game\'s native queue, and the entries below stand down while it is live')

with tempfile.TemporaryDirectory(prefix='optiscaler-nr-present-boundary-') as directory:
    binary = Path(directory) / 'cases'
    subprocess.run(['g++', '-std=c++20', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                    '-I', str(root / 'retoque'),
                    str(here / 'cases.cpp'), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)

    # Execute the production no-new-capture admission condition, not a reimplementation. A movie can keep
    # presenting real app frames after the upscaler stops. Lower entries may instead see generated frames.
    admission = re.search(r'if \((newestRecordedSeq > 0.*?)\)\s*\{', run_present, re.S)
    assert admission, 'present capture admission condition moved'
    predicate = admission.group(1).replace('cfg.DlssNrRequireDlss.value_or_default()', 'requireDlss')
    quiet = Path(directory) / 'quiet.cpp'
    quiet.write_text('#include <cassert>\n#include <cstdint>\n#include <initializer_list>\n'
                     'bool skip(uint64_t newestRecordedSeq, uint64_t g_nrLastEnhancedRecordedSeq, '
                     '[[maybe_unused]] bool boundary, [[maybe_unused]] bool requireDlss) { return '
                     + predicate + '; }\nint main() {\n'
                     'for (bool boundary : {false, true}) for (bool require : {false, true}) {\n'
                     'assert(!skip(0, 0, boundary, require));\n'
                     'assert(!skip(7, 6, boundary, require));\n'
                     'for (int frame = 0; frame < 1000; ++frame) '
                     'assert(skip(7, 7, boundary, require) == (!boundary || require));\n'
                     'assert(!skip(8, 7, boundary, require));\n'
                     '} }\n')
    subprocess.run(['g++', '-std=c++20', '-Wall', '-Wextra', '-Werror',
                    str(quiet), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
    print('PASS: real app presents continue through a quiet upscaler; lower entries and required guides keep the skip')
