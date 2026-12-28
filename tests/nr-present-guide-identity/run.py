#!/usr/bin/env python3
"""Present-guide identity, step 1 (docs/dlssnr/design/present-real-guides.md): the production decision header on the
host, the production glue sliced out of the renderer and run against fakes, and source guards that the present pass
and the bridge read only the slot the identity rules return. No GPU, no D3D12, no NGX, no game."""
from pathlib import Path
import re
import subprocess
import tempfile
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / '_support'))
from nr_sources import present_identity_glue, renderer_with_internal_types as renderer_source  # noqa: E402  every DlssNr_Dx12*.cpp unit, in a fixed order

here = Path(__file__).resolve().parent
root = here.parents[1]
retoque = root / 'retoque'

renderer = renderer_source()
header = (retoque / 'dlssnr/DlssNr_PresentGuideIdentity.h').read_text()
feature = (retoque / 'dlssnr/DlssNrFeature_Dx12.h').read_text()
host = (retoque / 'dlssnr/DlssNr_PresentHost.cpp').read_text()
config = (root / 'OptiScaler/Config.h').read_text()


def between(text, start, end):
    assert text.count(start) == 1, f'production boundary changed: {start!r}'
    begin = text.index(start)
    return text[begin:text.index(end, begin)]


def function(text, signature):
    """The body of the one definition that starts with `signature`, braces matched outside strings and comments."""
    assert text.count(signature) == 1, f'expected one definition: {signature!r}'
    i = text.index('{', text.index(signature))
    depth, j = 0, i
    while True:
        c = text[j]
        if text.startswith('//', j):
            j = text.index('\n', j)
            continue
        if c in '"\'':
            j += 1
            while text[j] != c:
                j += 2 if text[j] == '\\' else 1
        elif c == '{':
            depth += 1
        elif c == '}':
            depth -= 1
            if depth == 0:
                return text[i:j + 1]
        j += 1


def flat(text):
    return re.sub(r'\s+', ' ', text)


# --- Source guards -----------------------------------------------------------------------------------------------

# The header is pure: the standard library and the ring whose answer it narrows.
includes = sorted(l.strip() for l in header.splitlines() if l.startswith('#include'))
assert includes == sorted(['#include "DlssNr_PresentGuideRing.h"', '#include "DlssNr_PresentGuideBudget.h"',
                           '#include "DlssNr_PictureFit.h"', '#include <array>', '#include <chrono>',
                           '#include <cstddef>', '#include <cstdint>', '#include <string>']), includes
assert '#include <dlssnr/DlssNr_PresentGuideIdentity.h>' in renderer

# The fixture must reject missing and duplicate shared declarations instead of selecting the first.
from unittest.mock import patch
import nr_sources
original_core = nr_sources.renderer_with_internal_types()
original_header = nr_sources.renderer_internal_header()
for source, anchor in (("core", "struct PresentGuideIdentityState\n"),
                       ("core", "PresentGuideIdentityState Dx12Internal::g_guideIdentity;"),
                       ("header", "struct GuideAsk\n"),
                       ("core", "std::atomic<uint64_t> Dx12Internal::g_bridgePresentedExtent")):
    original = original_core if source == "core" else original_header
    assert original.count(anchor) == 1
    for altered in (original.replace(anchor, "", 1), original + "\n" + original[original.index(anchor):]):
        with patch.object(nr_sources, "renderer_with_internal_types", return_value=altered if source == "core" else original_core), \
             patch.object(nr_sources, "renderer_internal_header", return_value=altered if source == "header" else original_header):
            try:
                present_identity_glue()
            except AssertionError:
                pass
            else:
                raise AssertionError(f"fixture accepted missing/duplicate {anchor}")

glue = present_identity_glue()

# The glue reads the ring and never changes it: it never picks, records, invalidates or tracks a slot, never touches a
# clone's read bookkeeping, and never writes a flag the pass decides on. Its one write outside its own state is the
# model reset a lasting source change owes (D3), in NoteGuideSource only.
for forbidden in ('PickForPresent(', 'AcquireForRecord(', 'CommitRecord(', 'InvalidateSlot(', 'g_presentGuideRing.Reset',
                  'Submission::', 'readUsage', 'presentReadUsage', 'readTracked', 'writeUsage',
                  'g_nrLastEnhancedRecordedSeq', 'g_bridgeRead', 'g_presentGuideClones', 'g_temporalValid', 'g_nr.',
                  'g_presentSkips'):
    assert forbidden not in glue, f'the identity glue must not touch {forbidden}'
assert glue.count('g_resetOnReturn') == 1
source_note = function(renderer, 'static bool NoteGuideSource(')
assert 'if (!history.Note(game))\n        return history.Established() == 1;\n\n    g_resetOnReturn = true;' in source_note
# The bridge's list is not asked for its device on a ring that never recorded.
bridge_ask_fn = function(renderer, 'static GuideAsk AskBridgeGuides(')
assert bridge_ask_fn.index('if (g_presentGuideRing.NewestRecordedSequence() == 0)\n        return {};') < \
    bridge_ask_fn.index('GetDevice(')
# A use moves rule 5's record whether or not the present is logged.
count_fn = function(renderer, 'static void CountGuideIdentity(')
assert 'consumer.MarkUsed(g_presentGuideRing.GetSlot(picked).sequence);' in count_fn

# A ring that never recorded is not asked: no boundary, no presenter, no decision, no source.
ask_fn = function(renderer, 'static GuideAsk AskGuideIdentity(')
assert ask_fn.index('if (g_presentGuideRing.NewestRecordedSequence() == 0)\n        return ask;') < ask_fn.index('AtPresent(')
assert 'ask.present.enforceLag = enforceLag;' in ask_fn
assert 'return AskGuideIdentity(g_guideIdentity.present, device, presenter, width, height, picked, boundary);' in \
    function(renderer, 'GuideAsk AskPresentPassGuides(')
assert 'return AskGuideIdentity(g_guideIdentity.bridge, device, presenter, width, height, picked, false);' in \
    function(renderer, 'static GuideAsk AskBridgeGuides(')

# Two log calls, each a preformatted line: the window's, when Note says one is due, and the source change's, rationed.
assert glue.count('LOG_') == 2
assert re.search(r'consumer\.Note\([^;]*\)\)\s*\{\s*LOG_INFO\("\{\}", line\);\s*\}', glue, re.S)
assert re.search(r'if \(\+\+resets <= 3 \|\| resets % 100 == 0\)\s*\{\s*LOG_INFO\("\{\}",', source_note, re.S)

# RunPresentPass: the identity is asked right after the pick, and what the pass reads is the slot it answers -- never
# the pick itself, so a refused capture is never tracked or read. The skip stays, before any read, and is counted.
present = function(renderer, 'void RunPresentPass(')
pick = ('const size_t pickedSlot = g_presentGuideRing.PickForPresent(isEligible, nowMs);\n')
ask = ('const GuideAsk guides =\n'
       '        slBoundaryObserved ? AskObservedPresentGuides(slObservedPresent, device, presenter, width, height, pickedSlot)\n'
       '                           : AskPresentPassGuides(device, presenter, width, height, pickedSlot, boundary);\n'
       '    const size_t usableSlot = guides.decision.slot;\n')
assert present.count(pick) == 1 and present.count('PickForPresent(') == 1
assert present.count(ask) == 1 and present.index(pick) < present.index(ask)
assert present.count('AskPresentPassGuides(') == 1
assert 'const void* const presenter = PresentGuidePresenter(swapchain);' in present
assert present.index('PresentGuidePresenter(swapchain)') < present.index('std::unique_lock<std::mutex> nrLock(g_nrMutex);')
# pickedSlot is handed to the identity and the record only, and read for its sequence when it was refused.
assert len(re.findall(r'\bpickedSlot\b', present)) == 6, re.findall(r'.*\bpickedSlot\b.*', present)
for read in ('if (usableSlot < DlssNr::PresentGuides::kRingSize)', 'auto& clone = g_presentGuideClones[usableSlot];',
             'trackedSlot = usableSlot;', 'temporalSeq = g_presentGuideRing.GetSlot(usableSlot).sequence;'):
    assert present.count(read) == 1, f'the read changed: {read}'
assert len(re.findall(r'g_presentGuideClones\[', present)) == present.count('g_presentGuideClones[usableSlot]') + \
    present.count('g_presentGuideClones[trackedSlot]')
skip = 'newestRecordedSeq > 0 && newestRecordedSeq == g_nrLastEnhancedRecordedSeq'
assert present.count(skip) == 1 and present.index(ask) < present.index(skip)
skip_body = present[present.index(skip):present.index('if (usableSlot < DlssNr::PresentGuides::kRingSize)')]
assert 'CountPresentPassGuides(guides, pickedSlot, DlssNr::PresentGuideIdentity::Outcome::Skipped);' in skip_body
assert 'return;' in skip_body
count = ('const auto guideOutcome = DlssNr::PresentGuideIdentity::OutcomeOf(guides.decision, temporalValid);\n'
         '    CountPresentPassGuides(guides, pickedSlot, guideOutcome);')
assert present.count(count) == 1
assert present.index('trackedSlot = usableSlot;') < present.index(count) < \
       present.index('nrLock.unlock();', present.index('bool gameGuidesHold = false;'))
# The newest capture refused is decided on, like one used: the skip above then covers the presents after it. Only the
# newest: a refused older pick leaves a newer capture to the next present.
mark = ('if (guideOutcome == DlssNr::PresentGuideIdentity::Outcome::Refused &&\n'
        '        DlssNr::PresentGuideIdentity::SettlesNewest(guides.decision.reason) &&\n'
        '        g_presentGuideRing.GetSlot(pickedSlot).sequence == newestRecordedSeq)\n'
        '    {\n        g_nrLastEnhancedRecordedSeq = newestRecordedSeq;\n    }')
assert present.count(mark) == 1 and present.index(count) < present.index(mark)
assert present.count('g_nrLastEnhancedRecordedSeq = newestRecordedSeq;') == 2
source = ('if (temporalValid || !cfg.DlssNrRequireDlss.value_or_default())\n'
          '        gameGuidesHold = NotePresentPassGuideSource(temporalValid, !g_sourceIsPresent.load());')
assert present.count(source) == 1 and present.index(count) < present.index(source)
assert present.index(source) < present.index('if (!g_sourceIsPresent.exchange(true))')
# ZeroGuideReset waits while the game's guides hold the history; the RequireDlss skip says it waited.
assert present.count('frame.Reset = cfg.DlssNrZeroGuideReset.value_or_default() && !gameGuidesHold;') == 1
waiting = present[present.index('if (!temporalValid && cfg.DlssNrRequireDlss.value_or_default())'):]
waiting = waiting[:waiting.index('return;')]
assert 'NotePresentGuideWaiting();' in waiting
# The route the status names is the present entry's own word, set once the placement chose it.
assert present.count('g_presentRouteAtMs = NowMs();') == 1
assert present.index('if (verdict == DlssNr::PresentBoundary::PresentVerdict::Declined)') < \
    present.index('g_presentRouteAtMs = NowMs();') < present.index(pick)
# What a frame without the game's guides ran on, after the synthesized motion is recorded.
fallback = 'if (!temporalValid)\n        NotePresentGuideFallback(motion != s_dummyGuides.Motion());'
assert present.count(fallback) == 1
assert present.index('g_presentMotion->Record(') < present.index(fallback) < present.index('EvaluateAtPresent(')

# At the default HookMethod (1) and with the pass off, RunPresentPass returns before the pick.
assert 'CustomOptional<uint32_t> DlssNrHookMethod { 1 };' in config
assert present.index('if (!cfg.DlssNrEnabled.value_or_default())') < present.index(pick)
# The placement is decided by DlssNr_PresentBoundary.h (HookMethod=1 is Upscaled there, tests/nr-present-boundary).
assert present.index('if (verdict == DlssNr::PresentBoundary::PresentVerdict::Upscaled)') < present.index(pick)
assert present.index('if (verdict == DlssNr::PresentBoundary::PresentVerdict::Declined)') < present.index(pick)

# CapturedPresentGuides: the same for the bridge. It reads the slot the rules return through ReadCapturedGuides, which
# tracks the read before handing anything out.
bridge = function(renderer, 'bool CapturedPresentGuides(')
bridge_pick = 'const size_t pickedSlot = g_presentGuideRing.PickForPresent(isEligible, NowMs());\n'
bridge_ask = ('const GuideAsk guides = AskBridgeGuides(cmdList, presenter, presentWidth, presentHeight, pickedSlot);\n'
              '    const bool read = ReadCapturedGuides(guides.decision.slot, cmdList, depth, motion, frame);\n')
assert bridge.count(bridge_pick) == 1 and bridge.count(bridge_ask) == 1
assert bridge.index(bridge_pick) < bridge.index(bridge_ask)
assert len(re.findall(r'\bpickedSlot\b', bridge)) == 3  # the pick, the ask, the record
assert 'g_presentGuideClones' not in bridge and 'Submission::Track' not in bridge
assert ('CountBridgeGuides(guides, pickedSlot, DlssNr::PresentGuideIdentity::OutcomeOf(guides.decision, read), '
        'presenter);') in flat(bridge)
read_fn = function(renderer, 'static bool ReadCapturedGuides(')
assert read_fn.index('if (slot >= DlssNr::PresentGuides::kRingSize)\n        return false;') < read_fn.index('Track(')
assert read_fn.index('Submission::Track(cmdList, clone.presentReadUsage)') < read_fn.index('*depth = clone.depth;')
assert 'g_bridgeRead = { true, slot, cmdList, savedUsage, savedPresentUsage, savedTracked };' in read_fn
bridge_count = function(renderer, 'static bool CountBridgeGuides(')
assert ('presenter != nullptr && cfg.DlssNrEnabled.value_or_default() && cfg.DlssNrHookMethod.value_or_default() == 2'
        in flat(bridge_count))
assert ('ID3D12CommandQueue* queue = nullptr, const void* presenter = nullptr, unsigned int presentWidth = 0, '
        'unsigned int presentHeight = 0, bool* gameGuidesHold = nullptr);') in flat(feature)
assert flat(host).count('CapturedPresentGuides(cmdList, &capturedDepth, &capturedMotion, &captured, queue, this, '
                        'sourceWidth, sourceHeight, &gameGuidesHold)') == 1
assert ('if (motion == _guides.Motion() && Config::Instance()->DlssNrZeroGuideReset.value_or_default() && '
        '!gameGuidesHold)') in flat(host)
assert '*gameGuidesHold = hold;' in bridge
assert 'if (capturedMotion == nullptr)\n        NotePresentGuideFallback(motion != _guides.Motion());' in host

# The capture: one stamp, after both copies are recorded and right before the commit, in the core both producers go
# through (CaptureGuides). A D3D12 evaluate's runs only where the capture does: HookMethod 2, or 0 with the present hook
# live; the native D3D11 transport's is CaptureBridgedGuides (tests/nr-dx11-native-guides).
core = function(renderer, 'static bool CaptureGuides(')
stamp = ('StampPresentGuide(slot, stamp, frame, clone.width, clone.height);\n'
         '    g_presentGuideRing.CommitRecord(')
assert core.count('StampPresentGuide(') == 1 and core.count(stamp) == 1
assert core.index('cmdList->CopyTextureRegion(&dstMotion') < core.index(stamp)
assert core.index('stamp.device = devId;') < core.index(stamp)
assert renderer.count('StampPresentGuide(') == 2  # its definition and its one call
assert renderer.count('CaptureGuides(cmdList, source, frame);') == 2
bridge_capture = function(renderer, 'bool CaptureBridgedGuides(')
assert 'const auto frame = GatherGuideFrame(params);' in bridge_capture
assert bridge_capture.index('PresentReset::Instance().Observe(') < bridge_capture.index('return CaptureGuides(cmdList, source, frame);')
assert renderer.count('CaptureGuides(') == 4  # its definition, two existing producers and opt-in Streamline tags

def assert_capture_guides_contract(core_src):
    assert 'g_presentGuideRing.AcquireForRecord(isReadInFlight, isWriteInFlight, isShapeMatch, &acquire)' in core_src
    retire_cap = core_src.index('if ((replaceDepth || replaceMotion || growing) && !PresentGuideRetirementCapacity())')
    alloc_depth = core_src.index('newDepth.Attach(CreatePresentGuideClone(device, depth));')
    alloc_motion = core_src.index('newMotion.Attach(CreatePresentGuideClone(device, motion));')
    track_call = core_src.index('const bool trackedNow = DlssNr::Submission::Track(cmdList, clone.writeUsage) &&')
    park_depth = core_src.index('ParkNrClone(clone.depth, savedWriteUsage, clone.tracked);')
    park_motion = core_src.index('ParkNrClone(clone.motion, savedWriteUsage, clone.tracked);')
    detach_depth = core_src.index('clone.depth = newDepth.Detach();')
    detach_motion = core_src.index('clone.motion = newMotion.Detach();')
    assert retire_cap < core_src.index('!AdmitGuideAllocation(') < alloc_depth < alloc_motion < track_call
    assert track_call < park_depth < park_motion < detach_depth < detach_motion < core_src.index('ActivateNext()')
    assert core_src.index('ActivateNext()') < core_src.index('CommitRecord(') < core_src.index('TryRetireLast(')
    for reason in ('MissingInput', 'Device', 'Incompatible', 'SlotsBusy', 'RetiredCap', 'AllocFailed', 'TrackRefused',
                   'Budget', 'Recorded'):
        assert f'ProducerReason::{reason}' in core_src, f'missing {reason}'

assert_capture_guides_contract(core)
cfg = (root / 'OptiScaler/Config.cpp').read_text()
assert 'CustomOptional<bool> DlssNrPresentGuideGrowth { false };' in config
assert 'DlssNrPresentGuideGrowth.set_from_config(readBool("DlssNr", "PresentGuideGrowth"))' in cfg
assert 'ini.SetValue("DlssNr", "PresentGuideGrowth", GetBoolValue(Instance()->DlssNrPresentGuideGrowth.value_for_config())' in flat(cfg)
assert 'PresentGuideGrowth=auto' in (root / 'OptiScaler.ini').read_text().split('\n[DlssNr]\n')[1].split('\n[')[0]

for mut_name, mut_core in (
    ('missing-write-in-flight', core.replace(
        'g_presentGuideRing.AcquireForRecord(isReadInFlight, isWriteInFlight, isShapeMatch, &acquire)',
        'g_presentGuideRing.AcquireForRecord(isReadInFlight)', 1)),
    ('missing-retire-cap', core.replace('!PresentGuideRetirementCapacity()', 'true', 1)),
    ('park-before-track', (
        core[:core.index('const auto savedWriteUsage = clone.writeUsage;')] +
        'ParkNrClone(clone.depth, savedWriteUsage, clone.tracked);\n' +
        core[core.index('const auto savedWriteUsage = clone.writeUsage;'):].replace(
            'ParkNrClone(clone.depth, savedWriteUsage, clone.tracked);', '', 1)
    )),
    ('missing-track-refused-reason', core.replace('ProducerReason::TrackRefused', 'ProducerReason::Recorded', 1)),
):
    try:
        assert_capture_guides_contract(mut_core)
    except (AssertionError, ValueError):
        pass
    else:
        raise AssertionError(f'capture_guides contract accepted mutant {mut_name}')
temporal = function(renderer, 'void CaptureTemporal(')
assert 'D3D12OutputExtent(params, &outputWidth, &outputHeight);' in temporal
assert 'cfg.DepthResourceBarrier.value_or(D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)' in temporal
assert renderer.count('CaptureTemporal(cmdList, params, frame);') == 1
# The capture happens only when a present pass would use it, decided by DlssNr_PresentBoundary.h.
assert 'const bool captureForPresent = DlssNr::PresentBoundary::UpscaledCapturesForPresent(boundary, PresentHookLive());' in renderer
assert 'if (captureForPresent)\n        CaptureTemporal(cmdList, params, frame);' in renderer

# Shutdown forgets the identity together with the ring.
release = function(renderer, 'static void ReleasePresentTemporal(')
assert release.index('g_presentGuideRing.Reset();') < release.index('g_guideIdentity = {};')

# The status line names the guides from the decisions of the last second, never from g_temporalValid (D3); the menu's
# guides line sits with it, and only a present host's decisions publish it.
status = function(renderer, 'const char* HookStatus(')
assert 'g_temporalValid' not in re.sub(r'//[^\n]*', '', status)
assert status.count('RecentGuideStatus(&guides)') == 1 and status.count('RouteText(') == 2
assert 'if (presenting && PresentRouteLive())' in status
assert 'waiting for DLSS temporal inputs' not in status  # one wording for waiting: RouteText's
assert 'swapchain source with DLSS temporal inputs' not in renderer
menu = (retoque / 'dlssnr/DlssNr_Menu.cpp').read_text()
# The panel reads the line once, after the hook status; "Copy NR diagnostics" (diagnostic-export.md) reads it once more,
# on its click only (tests/nr-diagnostic-report guards that).
panel = menu[menu.index('void RenderMenu('):]
assert panel.count('DlssNr::PresentGuidesLine()') == 1
assert panel.index('const char* status = DlssNr::HookStatus();') < panel.index('DlssNr::PresentGuidesLine()')
export = menu[menu.index('static std::string CollectDiagnosticReport('):menu.index('static void RenderDiagnosticExport(')]
assert menu.count('DlssNr::PresentGuidesLine()') == 2 and export.count('DlssNr::PresentGuidesLine()') == 1
assert glue.count('g_guideStatus = ') == 1 and 'g_guideStatus = ' in function(renderer, 'static void CountGuideIdentity(')

print('PASS: source guards -- pure header; the glue reads the ring and writes only the reset a held source change '
      'owes; RunPresentPass and CapturedPresentGuides read the slot the rules return, never the pick, and track it '
      'before use; the skip stays and is counted; rule 6 enforced at the boundary only; the status reads no latch; '
      'stamp before commit; inert at HookMethod=1, off, and on an empty ring', flush=True)

# --- The header's cases, then the glue as the renderer has it --------------------------------------------------

flags = ['g++', '-std=c++20', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
         '-fno-omit-frame-pointer', '-I', str(retoque), '-I', str(root / 'OptiScaler')]

with tempfile.TemporaryDirectory(prefix='optiscaler-nr-present-guide-identity-') as directory:
    directory = Path(directory)

    decide = directory / 'decide'
    subprocess.run(flags + [str(here / 'decide.cpp'), '-o', str(decide)], check=True)
    subprocess.run([str(decide)], check=True)

    budget = (retoque / 'dlssnr/DlssNr_PresentGuideBudget.h').read_text()
    overlay = directory / 'double-count'
    (overlay / 'dlssnr').mkdir(parents=True)
    (overlay / 'dlssnr/DlssNr_PresentGuideIdentity.h').write_text(header)
    (overlay / 'dlssnr/DlssNr_PresentGuideBudget.h').write_text(
        budget.replace('o.dxgiBudgetBytes - o.dxgiUsageBytes - reserve', 'o.dxgiBudgetBytes - o.dxgiUsageBytes - reserve - live'))
    mutant = overlay / 'decide'
    subprocess.run(['g++', '-std=c++20', '-O1', '-I', str(overlay), '-I', str(retoque / 'dlssnr'),
                    str(here / 'decide.cpp'), '-o', str(mutant)], check=True)
    assert 'CHECK failed' in subprocess.run([str(mutant)], capture_output=True, text=True).stderr

    unit = directory / 'glue.cpp'
    unit.write_text((here / 'glue_fakes.h').read_text() + '\nnamespace DlssNr\n{\n' + glue + '\n} // namespace DlssNr\n' +
                    (here / 'glue_cases.h').read_text())
    binary = directory / 'glue'
    subprocess.run(flags + ['-Wno-unused-function', str(unit), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)

    identity_header = (retoque / 'dlssnr/DlssNr_PresentGuideIdentity.h').read_text()
    for name, old, new in (
        ('lose-overflow-bit', 'static_cast<uint64_t>(overflow) << 63',
         'static_cast<uint64_t>(overflow && false) << 63'),
        ('format-saturated-as-exact', 'if (status.countsOverflow)', 'if (status.countsOverflow && false)'),
    ):
        assert old in identity_header
        overlay = directory / name
        (overlay / 'dlssnr').mkdir(parents=True)
        (overlay / 'dlssnr/DlssNr_PresentGuideIdentity.h').write_text(identity_header.replace(old, new, 1))
        binary = overlay / 'decide'
        subprocess.run(['g++', '-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror',
                        '-I', str(overlay), '-I', str(retoque / 'dlssnr'), '-I', str(retoque),
                        '-I', str(root / 'OptiScaler'), str(here / 'decide.cpp'), '-o', str(binary)], check=True)
        result = subprocess.run([str(binary)], capture_output=True, text=True)
        assert result.returncode != 0, f'mutant survived: {name}'
        print(f'PASS: {name}: compiled; status test killed mutant')
