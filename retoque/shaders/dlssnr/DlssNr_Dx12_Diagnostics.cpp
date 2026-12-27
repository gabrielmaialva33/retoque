#include "pch.h"

// The renderer's diagnostics: the timing contract and metadata, comparison-capture triggers, the detail-measure and
// pulse-metric helpers, the exposure meter and calibration readbacks, and the once-per-reason skip report. Moved
// whole from DlssNr_Dx12.cpp (split step 6, docs/dlssnr/design/dx12-internal.md); bodies and function-local
// statics are unchanged. The state they read and write is still defined in DlssNr_Dx12.cpp.

#include "DlssNr_Dx12_Internal.h"
#include "DlssNr_Dx12_LeanBarriers.h"
#include <dlssnr/DlssNr.h>
#include <dlssnr/DlssNr_Capture.h>
#include <dlssnr/DlssNr_PairCaptureDx12.h>
#include <dlssnr/DlssNr_Proxy.h>
#include <dlssnr/DlssNr_ModelFileFind.h>
#include <dlssnr/DlssNr_ExposureMatch.h>
#include <dlssnr/DlssNr_ExposureScan.h>
#include <dlssnr/DlssNr_Replay.h>
#include <dlssnr/DlssNr_ReplayClock.h>
#include <dlssnr/DlssNr_Exposure.h>
#include <dlssnr/DlssNr_Chain.h>
#include <dlssnr/DlssNr_Reapply.h>
#include <dlssnr/DlssNr_Consumers.h>
#include <dlssnr/DlssNr_Submission.h>
#include <dlssnr/DlssNr_ModelLog.h>
#include <dlssnr/DlssNr_Session.h>
#include <dlssnr/DlssNr_Dred.h>
#include <dlssnr/DlssNr_PresentBoundary.h>
#include <dlssnr/DlssNr_SlBoundaryProbe.h>
#include <dlssnr/DlssNr_DirectRuntime.h>
#include <dlssnr/DlssNr_NgxInfo.h>
#include <dlssnr/DlssNr_PresentColour.h>
#include <dlssnr/DlssNr_DisplayWhite.h>
#include <dlssnr/DlssNr_SwapchainColour.h>
#include <dlssnr/DlssNr_Enlarge.h>
#include <dlssnr/DlssNr_PrivateSr.h>
#include <dxgi1_4.h>
#include "DlssNr_Dx12.h"
#include <Config.h>
#include <State.h>
#include <Util.h>
#include <proxies/Nvngx_Proxy.h>
#include <hooks/D3D12_Hooks.h>
#include <dlssnr/DlssNr_GpuTiming.h>
#include <dlssnr/DlssNr_LogRate.h>
#include <dlssnr/DlssNr_ZeroGuides.h>
#include <dlssnr/DlssNr_RenderSize.h>
#include <dlssnr/DlssNr_WorkingScale.h>
#include <shaders/synth_motion/SynthMotion_Dx12.h>
#include <shaders/synth_motion/SynthMotion_Handoff.h>
#include <shaders/synth_motion/SynthMotionNvofa_Dx12.h>
#include <mutex>
#include <optional>
#include <tuple>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <vector>
#include <chrono>
#include <shaders/output_scaling/OS_Dx12.h>
#include "DlssNr_Stabilizer_Dx12.h"
#include "DlssNr_UiMask_Dx12.h"
#include "DlssNr_GuideMatch.h"
#include "DlssNr_GuideMatch_Dx12.h"
#include "DlssNr_Cadence_Dx12.h"
#include <dlssnr/DlssNr_Cadence.h>
#include <dlssnr/DlssNr_PresentSync.h>
#include <proxies/KernelBase_Proxy.h>
#include <framegen/IFGFeature_Dx12.h>
#include "DlssNr_Periphery.h"
#include "DlssNr_Periphery_Dx12.h"
#include <dlssnr/DlssNr_KernelProfile.h>
#include "DlssNr_DetailStats_Dx12.h"
#include <dlssnr/DlssNr_DetailStats.h>
#include "DlssNr_Pulse_Dx12.h"
#include "DlssNr_MotionProbe_Dx12.h"
#include "DlssNr_PresentHdr_Dx12.h"
#include <dlssnr/DlssNr_Pulse.h>
#include <dlssnr/DlssNr_PresentGuideRing.h>
#include <menu/menu_overlay_base.h>
#include <dlssnr/DlssNr_PresentGuideIdentity.h>
#include <dlssnr/DlssNr_ReplayRecorderDx12.h>

namespace DlssNr::Dx12Internal
{
// Timing identifies the loaded model file once per process. These file attributes are an audit
// label, not a content hash or proof that the file was unchanged while the process was running.
const std::string& TimingModelIdentity()
{
    static const std::string identity = []
    {
        wchar_t buffer[32768] {};
        const auto module = DlssNr::ModelFile::LoadedModule();
        const auto count = module ? GetModuleFileNameW(module, buffer, _countof(buffer)) : 0;
        if (!count || count >= _countof(buffer))
            return std::string("loaded-model-unidentified");
        const std::filesystem::path path(buffer);
        std::error_code sizeError, timeError;
        const auto bytes = std::filesystem::file_size(path, sizeError);
        const auto modified = std::filesystem::last_write_time(path, timeError);
        version_t version {};
        const bool hasVersion = Util::GetFileVersion(path.wstring(), &version);
        const auto label = std::format("file-bytes={};mtime={};version={}.{}.{}.{}", sizeError ? 0 : bytes,
                                       timeError ? 0 : modified.time_since_epoch().count(), version.major,
                                       version.minor, version.patch, version.reserved);
        LOG_INFO("DLSS-NR timing model-file: path={} label={} size_known={} mtime_known={} version_known={} "
                 "identity=file-attributes-not-content-hash; hash the installed model externally before/after A/B",
                 DlssNr::ModelFile::Display(path), label, !sizeError, !timeError, hasVersion);
        return label;
    }();
    return identity;
}

// Every setting that shapes the picture, as text: the timing contract, and the settings in a comparison capture's
// provenance (docs/dlssnr/design/comparison-capture.md, section 4.4). One function for both, so the two cannot drift.
std::string TimingContract(const Config& cfg, const DlssNrPassSnapshot& passes, const char* stage, unsigned renderWidth,
                           unsigned renderHeight, unsigned width, unsigned height, unsigned workWidth,
                           unsigned workHeight, float workScale, bool linearHdr, unsigned format, unsigned cadence,
                           uint32_t effectiveTransfer, const char* enlarge)
{
    auto contract = std::format(
        "stage={} render={}x{} compose={}x{} model={}x{} scale={} passes={} individual={} "
        "apply={} hold={} white_source={} white_scale={} white_trim={} scan_trim={} scan_inverted={} "
        "detail={} colour={} max_ratio={} transfer={} reversible={} debug={} compare={} split={} zoom={} swap={} "
        "downscaler={} exposure_scan={} linear_hdr={} compose_format={}",
        stage, renderWidth, renderHeight, width, height, workWidth, workHeight, workScale, passes.Count,
        passes.Individual, cfg.DlssNrApplyModel.value_or_default(), cfg.DlssNrHoldFrame.value_or_default(),
        cfg.DlssNrWhitePointSource.value_or_default(), cfg.DlssNrWhitePointScale.value_or_default(),
        cfg.DlssNrWhitePointTrim.value_or_default(), cfg.DlssNrScanTrim.value_or_default(),
        cfg.DlssNrScanInverted.value_or_default(), cfg.DlssNrTransferStrength.value_or_default(),
        cfg.DlssNrColourStrength.value_or_default(), cfg.DlssNrMaxRatio.value_or_default(),
        cfg.DlssNrTransfer.value_or_default(), cfg.DlssNrReversibleMode.value_or_default(),
        cfg.DlssNrDebugView.value_or_default(), cfg.DlssNrCompare.value_or_default(),
        cfg.DlssNrCompareSplit.value_or_default(), cfg.DlssNrCompareZoom.value_or_default(),
        cfg.DlssNrCompareSwap.value_or_default(), static_cast<unsigned>(cfg.DlssNrScalingDownscaler.value_or_default()),
        cfg.DlssNrScanExposure.value_or_default(), linearHdr, format);
    if (const float minimum = DlssNr::MinimumRatio(cfg.DlssNrMinRatio.value_or_default()); minimum > 0.0f)
        contract += std::format(" min_ratio={}", minimum);
    // What the resolve is actually sent and whether Transfer 2's private DLSS ran (its reason token otherwise):
    // that DLSS lands in outside_model_ms, so a sample from its warm-up is not a sample of it.
    contract += std::format(" effective_transfer={} enlarge={}", effectiveTransfer, enlarge ? enlarge : "unknown");
    for (unsigned i = 0; i < passes.Count; ++i)
    {
        const auto& pass = passes.Settings[i];
        if (DlssNr::Reapply::IsReapplied(passes, i))
        {
            contract += std::format(" pass{}=[reapply,gain={}]", i + 1,
                                    DlssNr::Reapply::SanitizeGain(cfg.DlssNrReapplyGain.value_or_default()));
            continue;
        }
        contract += std::format(" pass{}=[preset={},style={},intensity={},structure={},tone={},skin={},mask={}]", i + 1,
                                pass.Preset, pass.Style, pass.Intensity, pass.LocalStructure, pass.LocalTone,
                                pass.SkinStructure, pass.AutoMask);
    }
    // The cadence in effect is part of the configuration; whether this evaluation was a carried frame is not,
    // like the reset. Only named when it runs, so a contract with it off reads as it always did.
    if (cadence > 1)
        contract += std::format(" cadence={}", cadence);
    // Peripheral compression's layout, only while it is switched on, so the default contract keeps its text and
    // hash. Two centre bands at one packed extent cost the same pixels but are not the same measurement.
    if (cfg.DlssNrPeripheryCompression.value_or_default())
        contract += std::format(" periphery=[centre={},work={}]", cfg.DlssNrPeripheryCenter.value_or_default(),
                                cfg.DlssNrPeripheryWork.value_or_default());
    // Highlight recovery, only when the resolve is sent it (on, and the buffer is linear HDR), for the same reason:
    // it adds work per bright pixel, and off keeps the default contract's text and hash.
    if (linearHdr && cfg.DlssNrHighlightRecovery.value_or_default())
        contract += " highlight_recovery=1";
    return contract;
}

// Exact text comparison gives each configuration a session-local generation. Hash is only a compact
// lookup key; the INFO contract line carries the values and never claims cryptographic identity.
// Legacy scalar settings are not one atomic render transaction: keep configuration fixed during A/B.
DlssNr::GpuTiming::Metadata TimingMetadata(const Config& cfg, const DlssNrPassSnapshot& passes, uint64_t evaluation,
                                           uint64_t present, const char* stage, unsigned renderWidth,
                                           unsigned renderHeight, unsigned width, unsigned height, unsigned workWidth,
                                           unsigned workHeight, float workScale, bool reset, bool captureActive,
                                           bool linearHdr, unsigned format, unsigned cadence, bool carried,
                                           uint32_t effectiveTransfer, const char* enlarge)
{
    const auto contract = TimingContract(cfg, passes, stage, renderWidth, renderHeight, width, height, workWidth,
                                         workHeight, workScale, linearHdr, format, cadence, effectiveTransfer, enlarge);
    static std::string previous;
    static uint64_t generation = 0;
    static uint64_t hash = 0;
    if (previous != contract)
    {
        // An unchanged contract already has its hash; avoid rehashing the full text every evaluation.
        uint64_t updatedHash = 14695981039346656037ull;
        for (const unsigned char ch : contract)
            updatedHash = (updatedHash ^ ch) * 1099511628211ull;
        previous = contract;
        hash = updatedHash;
        ++generation;
        LOG_INFO("DLSS-NR timing contract generation={} hash={:016X}: {}", generation, hash, contract);
    }
    DlssNr::GpuTiming::Metadata metadata {};
    metadata.evaluationId = evaluation;
    metadata.presentId = present;
    metadata.settingsGeneration = generation;
    metadata.contractHash = hash;
    metadata.stage = stage;
    metadata.renderWidth = renderWidth;
    metadata.renderHeight = renderHeight;
    metadata.outputWidth = width;
    metadata.outputHeight = height;
    metadata.modelWidth = workWidth;
    metadata.modelHeight = workHeight;
    metadata.workingScale = workScale;
    metadata.requestedPasses = passes.Count;
    metadata.modelReset = reset;
    metadata.captureActive = captureActive;
    metadata.cadence = cadence > 1 ? cadence : 1;
    metadata.carried = carried;
    const auto& identity = TimingModelIdentity();
    std::snprintf(metadata.modelIdentity, sizeof(metadata.modelIdentity), "%s", identity.c_str());
    return metadata;
}

// Cleared once per run, so a session's captures are its own and nothing accumulates across launches.
void ClearCaptureDirectory()
{
    static bool cleared = false;

    if (cleared)
        return;

    cleared = true;

    std::error_code ec;
    const auto dir = Util::DllPath().remove_filename() / "dlssnr-capture";

    if (std::filesystem::exists(dir, ec))
    {
        std::filesystem::remove_all(dir, ec);

        if (ec)
            LOG_WARN("DLSS-NR could not clear {}: {}", dir.string(), ec.message());
    }
}

// Dropping a file named dlssnr-capture.trigger beside OptiScaler requests a capture, so a session can
// be asked for one from outside the game -- no alt-tab, no menu. Checked once a second, effectively.
//
// It asks for the comparison capture: one frame, read and written, as image files with provenance
// (docs/dlssnr/design/comparison-capture.md). A file whose content is the word "burst" asks for the raw
// eight-frame burst instead, which temporal research still uses.
void CheckCaptureTrigger()
{
    if ((g_frames % 60) != 0)
        return;

    std::error_code ec;
    const auto trigger = Util::DllPath().remove_filename() / "dlssnr-capture.trigger";

    if (std::filesystem::exists(trigger, ec))
    {
        char content[16] = {};
        if (std::FILE* f = _wfopen(trigger.wstring().c_str(), L"rb"))
        {
            std::fread(content, 1, sizeof(content) - 1, f);
            std::fclose(f);
        }
        std::filesystem::remove(trigger, ec);

        // Letters only, so a newline, spaces or an editor's byte-order mark around the word do not change it.
        std::string word(content);
        word.erase(
            std::remove_if(word.begin(), word.end(), [](unsigned char c) { return c >= 0x80 || std::isalpha(c) == 0; }),
            word.end());
        std::transform(word.begin(), word.end(), word.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

        if (word == "burst")
        {
            DlssNr::RequestCapture(capture::kMaxFrames);
            LOG_INFO("DLSS-NR capture: the raw burst requested by trigger file");
        }
        else if (word == "replay")
        {
            // A replay clip (offline-replay-recorder.md): the next after-upscale evaluation starts it.
            const char* why = nullptr;
            if (!DlssNr::ReplayRecorder::Request(&why))
                LOG_INFO("DLSS-NR replay recorder: trigger file ignored: {}", why != nullptr ? why : "not taken");
        }
        else if (const char* why = nullptr; !DlssNr::RequestPairCapture(&why))
        {
            LOG_INFO("DLSS-NR capture: trigger file ignored: {}", why != nullptr ? why : "the request was not taken");
        }
    }
}

// The encoded mean is aimed here. Mid-grey rather than anything brighter: the model has to see both the
// shadow detail it might lift and the highlights it must not blow out.
constexpr float kTargetEncodedMean = 0.45f;

// Recomputes the white point from a measured mean. Inverting the encode for the white point that puts
// that mean at the target gives wp = mean * (1 - t^g) / t^g.
float WhitePointForMean(float meanLuma)
{
    const float encoded = powf(kTargetEncodedMean, 2.2f);
    const float ratio = encoded / (1.0f - encoded);
    const float wp = meanLuma / ratio;
    // A black frame between scenes would otherwise drive this to zero and divide the next frame by it.
    return wp < 0.01f ? 0.01f : (wp > 10000.0f ? 10000.0f : wp);
}

// Parks the pass and the frame copies through the retirement list. Caller holds g_nrMutex and the session mutex.
void ParkDetailMeasureLocked()
{
    ParkNrDetailStats(g_detailMeasure.pass);
    for (auto& outRes : g_detailMeasure.outputs)
        ParkNrResource(outRes);
    for (auto& inRes : g_detailMeasure.inputs)
        ParkNrResource(inRes);
    g_detailMeasure.outputReadable[0] = g_detailMeasure.outputReadable[1] = false;
    g_detailMeasure.inputReadable[0] = g_detailMeasure.inputReadable[1] = false;
    for (bool& p : g_detailMeasure.slotPending)
        p = false;
    g_detailMeasure.running = false;
}

void DetailMeasureCopy(ID3D12GraphicsCommandList* cmdList, ID3D12Device* device, ID3D12Resource*& copy, bool& readable,
                       ID3D12Resource* from, D3D12_RESOURCE_STATES fromState)
{
    if (copy != nullptr)
    {
        const auto have = copy->GetDesc();
        const auto want = from->GetDesc();
        if (have.Width != want.Width || have.Height != want.Height || have.Format != want.Format)
        {
            ParkNrResource(copy);
            readable = false;
        }
    }

    if (copy == nullptr)
    {
        D3D12_RESOURCE_DESC desc = from->GetDesc();
        desc.Flags = D3D12_RESOURCE_FLAG_NONE;
        desc.Alignment = 0;
        D3D12_HEAP_PROPERTIES heap {};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST,
                                                   nullptr, IID_PPV_ARGS(&copy))))
            return;
        readable = false;
    }

    if (readable)
        Barrier(cmdList, copy, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);

    Barrier(cmdList, from, fromState, D3D12_RESOURCE_STATE_COPY_SOURCE);
    cmdList->CopyResource(copy, from);
    DlssNr::Dx12Internal::BarrierBatch copyDone(cmdList, Config::Instance()->DlssNrLeanBarriers.value_or_default());
    copyDone.Transition(from, D3D12_RESOURCE_STATE_COPY_SOURCE, fromState);
    copyDone.Transition(copy, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    copyDone.Flush();
    readable = true;
}

// At the top of every Dispatch that got as far as reading the present counter. A second call in one present is the
// same present; where presents are not counted (the counter stays 0) every call is a new one.
void NotePulsePresent(uint64_t present)
{
    if (present == 0 || present != g_pulse.lastEntered)
        ++g_pulse.entered;
    g_pulse.lastEntered = present;
}

void PublishPulse(bool running, bool failed)
{
    std::lock_guard<std::mutex> lock(g_pulse.statusMutex);
    g_pulse.status.running = running;
    g_pulse.status.failed = failed;
    g_pulse.status.words = g_pulse.tracker.Latest().Words();
}

static void PublishEffect(const DlssNr::Effect::Reading& reading)
{
    std::lock_guard<std::mutex> lock(g_pulse.statusMutex);
    g_pulse.effectReading = reading;
}

static void ResetEffect()
{
    g_pulse.effect.Reset();
    PublishEffect({});
}

// One more measured frame, and a line in the log when what it comes to changes: a session's log then says whether the
// edit could be seen, not only that it was composed.
static void AddEffect(const DlssNr::Effect::Sample& sample)
{
    g_pulse.effect.Add(sample);
    const auto reading = g_pulse.effect.Latest();
    PublishEffect(reading);

    if (reading.verdict == DlssNr::Effect::Verdict::Measuring || reading.verdict == g_pulse.effectSaid)
        return;
    g_pulse.effectSaid = reading.verdict;
    LOG_INFO("DLSS-NR effect: the edit moves {:.2f}% of the frame's light, {:.2f}% where it is strongest: {}",
             reading.frame * 100.0, reading.regions * 100.0,
             reading.verdict == DlssNr::Effect::Verdict::Faint ? "too little to notice" : "visible");
}

// Off: the pass is parked, the readings forgotten. Its slots' readbacks may still be in flight; they belong to the
// parked object and are freed with it.
static void StopPulseLocked()
{
    if (!g_pulse.active && g_pulse.pass == nullptr)
        return;

    ParkNrPulse(g_pulse.pass);
    for (auto& slot : g_pulse.slots)
        slot = {};
    g_pulse.next = 0;
    g_pulse.active = false;
    g_pulse.saidFailure = false;
    g_pulse.shape.reset();
    g_pulse.tracker.Reset();
    g_pulse.logGate.Reset();
    PublishPulse(false, false);
    ResetEffect();
}

// Once per Dispatch, after everything that writes the target. Collects the readbacks that completed, oldest first;
// starts over if what is measured changed; then measures this frame if the pass wrote it. A present it cannot measure
// -- the pass returned early, did not write, the slot is still in flight, the list cannot be tracked -- still took a
// sequence number in NotePulsePresent, so the pair across it is broken rather than bridged.
//
// `meter`: the exposure scan's match wants the game's frame's light ([DlssNr] ScanMatch,
// docs/dlssnr/design/exposure-scan-match.md). The same reduction serves it, so the pass also runs for the meter alone;
// the metric's window, log and steps then stay empty, as with the metric off.
//
// `effect`: the menu is open and shows how much the edit changes the picture (DlssNr_Effect.h); the same reduction
// again. `linearLight`: the frame holds light, not tone-mapped codes.
void UpdatePulse(ID3D12GraphicsCommandList* cmdList, ID3D12Device* device, bool enabled, bool meter, bool effect,
                 bool linearLight, ID3D12Resource* target, ID3D12Resource* input, bool wrote, uint32_t width,
                 uint32_t height, uint32_t format, uint32_t cadenceRequested, bool cadenceSmoothing,
                 float residualLimit, float minRatio, uint32_t cadenceInEffect, bool carried, uint64_t present,
                 int64_t nowMs)
{
    if ((!enabled && !meter && !effect) || !DlssNr_Pulse_Dx12::Available())
    {
        StopPulseLocked();
        return;
    }

    // Without the key nothing is filed under the metric, so turning it on later starts its window afresh.
    if (!enabled)
    {
        g_pulse.tracker.Reset();
        g_pulse.logGate.Reset();
    }
    if (!effect)
        ResetEffect();

    if (g_pulse.pass != nullptr && !g_pulse.pass->BuiltFor(device))
        StopPulseLocked();

    if (g_pulse.pass == nullptr)
    {
        // A failed pass is kept, so it is not rebuilt, and logged again, every frame.
        g_pulse.pass = new DlssNr_Pulse_Dx12("DLSS-NR pulse", device);
        g_pulse.active = true;
        if (!g_pulse.pass->IsInit())
            LOG_ERROR("DLSS-NR pulse: the measuring pass could not be built; the metric is off for this device");
        PublishPulse(g_pulse.pass->IsInit(), !g_pulse.pass->IsInit());
    }

    if (!g_pulse.pass->IsInit())
        return;

    // The readbacks whose recordings completed, in the order they were recorded.
    uint32_t done[DLSSNR_PULSE_SLOTS];
    uint32_t doneCount = 0;
    for (uint32_t i = 0; i < DLSSNR_PULSE_SLOTS; ++i)
    {
        if (g_pulse.slots[i].pending && DlssNr::Submission::Completed(g_pulse.slots[i].usage))
            done[doneCount++] = i;
    }
    std::sort(done, done + doneCount,
              [](uint32_t a, uint32_t b) { return g_pulse.slots[a].seq < g_pulse.slots[b].seq; });

    for (uint32_t k = 0; k < doneCount; ++k)
    {
        auto& slot = g_pulse.slots[done[k]];
        slot.pending = false;

        // The game's frame's light, whatever the metric's window: a change of shape does not change the scene.
        if (meter)
            DlssNr::ExposureScan::NoteMeter(
                DlssNr::ExposureMatch::Meter(g_pulse.pass->InputLuma(done[k]), slot.preExposure));

        if (slot.stale)
            continue;

        if (effect && slot.effect)
            AddEffect(g_pulse.pass->EffectSample(done[k], slot.linearLight));

        if (enabled && g_pulse.tracker.Add(slot.seq, slot.ms, slot.kind, g_pulse.pass->Light(done[k]), slot.cadence))
        {
            PublishPulse(true, false);
            if (g_pulse.logGate.Due(nowMs))
                LOG_INFO("{}", g_pulse.tracker.Latest().LogLine());
        }
    }

    const PulseSession::Shape shape {
        width, height, format, cadenceRequested, cadenceRequested > 1 && cadenceSmoothing, residualLimit, minRatio
    };
    if (!g_pulse.shape || !(*g_pulse.shape == shape))
    {
        g_pulse.shape = shape;
        g_pulse.tracker.Reset();
        g_pulse.logGate.Reset();
        for (auto& slot : g_pulse.slots)
            slot.stale = slot.pending;
        PublishPulse(true, false);
        ResetEffect();
    }

    // One measurement per present: a title that runs the pass twice in one shows two views, and a step between them
    // is not a step in time. Where presents are not counted (the counter stays 0) every call is measured.
    if (present != 0 && present == g_pulse.lastPresent)
        return;
    g_pulse.lastPresent = present;
    const uint64_t seq = g_pulse.entered;

    auto& slot = g_pulse.slots[g_pulse.next];
    if (wrote && target != nullptr && input != nullptr && !slot.pending)
    {
        if (!DlssNr::Submission::Track(cmdList, slot.usage))
        {
            if (!g_pulse.saidFailure)
                LOG_INFO("DLSS-NR pulse: this command list cannot be tracked ({}); frames on it are not measured",
                         DlssNr::Submission::LastRefusal());
            g_pulse.saidFailure = true;
        }
        else
        {
            // The target rests in UNORDERED_ACCESS between the pass's writes; the untouched copy is readable already.
            Barrier(cmdList, target, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            const bool recorded = g_pulse.pass->Record(cmdList, target, input, width, height, g_pulse.next);
            Barrier(cmdList, target, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

            if (recorded)
            {
                slot.pending = true;
                slot.stale = false;
                slot.seq = seq;
                slot.ms = nowMs;
                slot.kind = DlssNr::Pulse::KindOf(cadenceInEffect, carried);
                slot.cadence = cadenceRequested;
                slot.preExposure = g_nr.gamePreExposure;
                slot.effect = effect;
                slot.linearLight = linearLight;
                g_pulse.next = (g_pulse.next + 1) % DLSSNR_PULSE_SLOTS;
            }
        }
    }
}

// Zero-motion detection (docs/dlssnr/design/zero-motion-detection.md). File-local: nothing outside this unit reads
// the probe's state but the verdict, through MotionProbeDead. Under g_nrMutex, like everything Dispatch touches.
namespace
{
struct MotionProbeSession
{
    struct Slot
    {
        bool pending = false;
        uint64_t seq = 0;
        DlssNr::MotionProbe::Shape shape {};
        DlssNr::Submission::Usage usage {};
    };

    DlssNr_MotionProbe_Dx12* pass = nullptr;
    Slot slots[DLSSNR_MOTION_PROBE_SLOTS] {};
    uint32_t next = 0;
    // Evaluates with the game's guides that reached the probe: its sequence, and what Due() counts.
    uint64_t evaluates = 0;
    bool saidUnavailable = false;
    bool saidUntracked = false;
    DlssNr::MotionProbe::Detector detector;
    DlssNr::MotionProbe::Probe probe; // the one being read out; 8 KB, kept off the render thread's stack
};

MotionProbeSession s_motionProbe;
} // namespace

bool MotionProbeDead() { return s_motionProbe.detector.Dead(); }

// A probe's slots belong to the pass they were recorded with: parked together, the verdict kept (a device change is
// not a reason to forget what the game's vectors were), the readings started over by the next shape.
static void StopMotionProbeLocked()
{
    ParkNrMotionProbe(s_motionProbe.pass);
    for (auto& slot : s_motionProbe.slots)
        slot = {};
    s_motionProbe.next = 0;
}

// Once per Dispatch with the game's guides, after they were made readable and before anything resamples them. Feeds
// the readbacks that completed to the detector, oldest first, then records this evaluate's probe if it is due and its
// slot is free. Never waits: a slot still in flight skips the probe.
void UpdateMotionProbe(ID3D12GraphicsCommandList* cmdList, ID3D12Device* device, ID3D12Resource* depth,
                       ID3D12Resource* motion, const DlssNr::MotionProbe::Shape& shape, bool zeroGuideReset)
{
    using namespace DlssNr::MotionProbe;

    if (!DlssNr_MotionProbe_Dx12::Available())
    {
        if (!s_motionProbe.saidUnavailable)
            LOG_INFO("DLSS-NR motion probe: this build carries no probe shader; game motion vectors are not checked");
        s_motionProbe.saidUnavailable = true;
        return;
    }

    if (s_motionProbe.pass != nullptr && !s_motionProbe.pass->BuiltFor(device))
        StopMotionProbeLocked();

    if (s_motionProbe.pass == nullptr)
    {
        // A failed pass is kept, so it is not rebuilt, and logged again, every frame.
        s_motionProbe.pass = new DlssNr_MotionProbe_Dx12("DLSS-NR motion probe", device);
        if (!s_motionProbe.pass->IsInit())
            LOG_ERROR("DLSS-NR motion probe: the probe could not be built; game motion vectors are not checked on "
                      "this device");
    }

    if (!s_motionProbe.pass->IsInit())
        return;

    // A slot whose list was dropped unexecuted (a present list the pass gave up on) never completes; it is settled
    // without completing, and freed unread: its buffer holds whatever an earlier probe left there.
    uint32_t done[DLSSNR_MOTION_PROBE_SLOTS];
    uint32_t doneCount = 0;
    for (uint32_t i = 0; i < DLSSNR_MOTION_PROBE_SLOTS; ++i)
    {
        auto& slot = s_motionProbe.slots[i];
        if (!slot.pending)
            continue;
        if (DlssNr::Submission::Completed(slot.usage))
            done[doneCount++] = i;
        else if (DlssNr::Submission::Settled(slot.usage))
            slot.pending = false;
    }
    std::sort(done, done + doneCount,
              [](uint32_t a, uint32_t b) { return s_motionProbe.slots[a].seq < s_motionProbe.slots[b].seq; });

    for (uint32_t k = 0; k < doneCount; ++k)
    {
        auto& slot = s_motionProbe.slots[done[k]];
        slot.pending = false;
        FromGrid(s_motionProbe.pass->Grid(done[k]), slot.seq, s_motionProbe.probe);
        const Event event = s_motionProbe.detector.Add(slot.shape, s_motionProbe.probe);
        if (event != Event::None)
            LOG_INFO("{}", EventLine(event, s_motionProbe.detector.LastReading(), zeroGuideReset));
    }

    const uint64_t seq = s_motionProbe.evaluates++;
    if (!Due(seq))
        return;

    auto& slot = s_motionProbe.slots[s_motionProbe.next];
    if (slot.pending)
        return;

    if (!DlssNr::Submission::Track(cmdList, slot.usage))
    {
        if (!s_motionProbe.saidUntracked)
            LOG_INFO("DLSS-NR motion probe: this command list cannot be tracked ({}); motion vectors on it are not "
                     "checked",
                     DlssNr::Submission::LastRefusal());
        s_motionProbe.saidUntracked = true;
        return;
    }

    if (s_motionProbe.pass->Record(cmdList, depth, motion, shape, s_motionProbe.next))
    {
        slot.pending = true;
        slot.seq = seq;
        slot.shape = shape;
        s_motionProbe.next = (s_motionProbe.next + 1) % DLSSNR_MOTION_PROBE_SLOTS;
    }
}

// Shutdown, once Shutdown() has found the pass's own recordings settled. A probe slot whose recording is not proven
// past keeps the probe alive: it is left to the process's end rather than freed under the GPU.
void ShutdownMotionProbe()
{
    for (const auto& slot : s_motionProbe.slots)
    {
        if (slot.pending && !DlssNr::Submission::Ready(slot.usage))
        {
            LOG_INFO("DLSS-NR shutdown: the motion probe has a readback in flight; it is retained, not released");
            return;
        }
    }

    delete s_motionProbe.pass;
    s_motionProbe.pass = nullptr;
    for (auto& slot : s_motionProbe.slots)
        slot = {};
    s_motionProbe.next = 0;
    s_motionProbe.detector.Reset();
}

// Records the copy of this frame's grid into whichever readback buffer is furthest from being read.
// Same shape as the meter's copy, against the calibration surface and its own ring.
void CopyCalibrationToReadback(ID3D12GraphicsCommandList* cmdList)
{
    const unsigned int slot = (unsigned int) (g_nr.calibFrames % 4);

    if (g_nr.calibReadback[slot] == nullptr || g_nr.calib == nullptr)
        return;

    D3D12_TEXTURE_COPY_LOCATION srcLoc {};
    srcLoc.pResource = g_nr.calib;
    srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    srcLoc.SubresourceIndex = 0;

    D3D12_TEXTURE_COPY_LOCATION dst {};
    dst.pResource = g_nr.calibReadback[slot];
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint.Offset = 0;
    dst.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R32_FLOAT;
    dst.PlacedFootprint.Footprint.Width = kDlssNrMeterGrid;
    dst.PlacedFootprint.Footprint.Height = kDlssNrMeterGrid;
    dst.PlacedFootprint.Footprint.Depth = 1;
    dst.PlacedFootprint.Footprint.RowPitch = kMeterRowBytes;

    Barrier(cmdList, g_nr.calib, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
    cmdList->CopyTextureRegion(&dst, 0, 0, 0, &srcLoc, nullptr);
    Barrier(cmdList, g_nr.calib, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

    g_nr.calibFrames++;
}

namespace
{
constexpr uint32_t kMeterReadbackSlots = 4;

struct MeterReadbackSession
{
    struct Slot
    {
        bool pending = false;
        bool consumed = false;
        bool usable = false;
        uint64_t seq = 0;
        float preExposure = 1.0f;
        DlssNr::Submission::Usage captureUsage {};
        DlssNr::Submission::Usage lifetimeUsage {};
    };

    Slot slots[kMeterReadbackSlots] {};
    uint32_t next = 0;
    uint64_t recordedSeq = 0;
    uint64_t publishedSeq = 0;
    bool saidUntracked = false;
};

MeterReadbackSession s_meterReadback;
} // namespace

bool BeginMeterDispatch(ID3D12GraphicsCommandList* cmdList)
{
    if (cmdList == nullptr || g_nr.meter == nullptr)
        return false;

    ConsumeMeterReadback();

    uint32_t chosen = kMeterReadbackSlots;
    for (uint32_t step = 0; step < kMeterReadbackSlots; ++step)
    {
        const uint32_t candidate = (s_meterReadback.next + step) % kMeterReadbackSlots;
        if (!s_meterReadback.slots[candidate].pending && g_nr.meterReadback[candidate] != nullptr)
        {
            chosen = candidate;
            break;
        }
    }

    if (chosen == kMeterReadbackSlots)
        return false;

    auto& slot = s_meterReadback.slots[chosen];
    DlssNr::Submission::PruneFinished(slot.lifetimeUsage);
    if (!DlssNr::Submission::Track(cmdList, slot.lifetimeUsage))
    {
        if (!s_meterReadback.saidUntracked)
        {
            LOG_INFO("DLSS-NR exposure: this command list cannot be tracked ({}); meter readback is skipped on it",
                     DlssNr::Submission::LastRefusal());
            s_meterReadback.saidUntracked = true;
        }
        return false;
    }

    return true;
}

void CopyMeterToReadback(ID3D12GraphicsCommandList* cmdList, ID3D12Device* device, bool exposureBound)
{
    (void) device;
    if (cmdList == nullptr || g_nr.meter == nullptr)
        return;

    // Drain any completed or cancelled recordings first so their slots are reusable immediately on this frame.
    ConsumeMeterReadback();

    uint32_t chosen = kMeterReadbackSlots;
    for (uint32_t step = 0; step < kMeterReadbackSlots; ++step)
    {
        const uint32_t candidate = (s_meterReadback.next + step) % kMeterReadbackSlots;
        if (!s_meterReadback.slots[candidate].pending && g_nr.meterReadback[candidate] != nullptr)
        {
            chosen = candidate;
            break;
        }
    }

    if (chosen == kMeterReadbackSlots)
        return;

    auto& slot = s_meterReadback.slots[chosen];
    DlssNr::Submission::Usage captureUsage {};
    DlssNr::Submission::PruneFinished(slot.lifetimeUsage);

    if (!DlssNr::Submission::Track(cmdList, captureUsage) || !DlssNr::Submission::Track(cmdList, slot.lifetimeUsage))
    {
        if (!s_meterReadback.saidUntracked)
        {
            LOG_INFO("DLSS-NR exposure: this command list cannot be tracked ({}); meter readback is skipped on it",
                     DlssNr::Submission::LastRefusal());
            s_meterReadback.saidUntracked = true;
        }
        return;
    }

    slot.captureUsage = std::move(captureUsage);
    slot.pending = true;
    slot.consumed = false;
    slot.usable = exposureBound;
    slot.seq = ++s_meterReadback.recordedSeq;
    slot.preExposure = DlssNr::Exposure::PreExposure(g_nr.gamePreExposure);
    g_nr.meterExposureValid[chosen] = exposureBound;
    s_meterReadback.next = (chosen + 1) % kMeterReadbackSlots;

    D3D12_TEXTURE_COPY_LOCATION src {};
    src.pResource = g_nr.meter;
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    src.SubresourceIndex = 0;

    D3D12_TEXTURE_COPY_LOCATION dst {};
    dst.pResource = g_nr.meterReadback[chosen];
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint.Offset = 0;
    dst.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R32_FLOAT;
    dst.PlacedFootprint.Footprint.Width = kDlssNrMeterGrid;
    dst.PlacedFootprint.Footprint.Height = kDlssNrMeterGrid;
    dst.PlacedFootprint.Footprint.Depth = 1;
    dst.PlacedFootprint.Footprint.RowPitch = kMeterRowBytes;

    Barrier(cmdList, g_nr.meter, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
    cmdList->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    Barrier(cmdList, g_nr.meter, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

    g_nr.meterFrames++;
}

// Takes the game's exposure out of tile 0 of the grid recorded three frames ago.
//
// Only tile 0 is written now. The frame-statistics meter this served was removed: a divisor measured
// off a frame this pass writes is a feedback loop rather than a measurement. What is left is a
// courier -- the game's exposure is a 1x1 texture in a resource state this pass did not set and must
// not transition, so the shader reads it as an SRV and it rides home on a readback that exists.
// Reads the calibration grid written four frames ago and turns it into one number.
//
// A high percentile of tile peaks, not the maximum: the maximum is a sun or a specular hit and would
// normalise the whole picture into the dark. The 90th percentile is high enough to sit at the top of
// the real range and common enough that no single highlight decides it.
void ConsumeCalibrationReadback()
{
    if (g_nr.calibFrames < 4)
        return;

    const unsigned int slot = (unsigned int) (g_nr.calibFrames % 4);
    ID3D12Resource* buffer = g_nr.calibReadback[slot];

    if (buffer == nullptr)
        return;

    void* mapped = nullptr;
    D3D12_RANGE range { 0, kMeterBytes };

    if (FAILED(buffer->Map(0, &range, &mapped)) || mapped == nullptr)
        return;

    const float* src = (const float*) mapped;

    std::vector<float> tiles;
    tiles.reserve(kDlssNrMeterGrid * kDlssNrMeterGrid);

    for (unsigned int i = 0; i < kDlssNrMeterGrid * kDlssNrMeterGrid; ++i)
    {
        if (std::isfinite(src[i]) && src[i] > 1e-6f)
            tiles.push_back(src[i]);
    }

    D3D12_RANGE nothingWritten { 0, 0 };
    buffer->Unmap(0, &nothingWritten);

    if (tiles.size() < 16)
        return;

    const size_t nth = (size_t) ((float) (tiles.size() - 1) * 0.90f);
    std::nth_element(tiles.begin(), tiles.begin() + nth, tiles.end());

    // How much of the frame carries light, measured against its own brightest tile rather than an
    // absolute threshold -- the units here are the game's and there is no absolute scale.
    //
    // This is what separates "the buffer is scaled by 240" from "I am standing in a dark cave". A
    // percentile of tile peaks is a statement about scene content; it only describes the buffer when
    // enough of the picture is lit for the top of the range to actually appear in it.
    float brightest = 0.0f;

    for (float v : tiles)
        brightest = std::max(brightest, v);

    unsigned int lit = 0;

    for (float v : tiles)
    {
        if (v > brightest * 0.10f)
            ++lit;
    }

    const float litFraction = tiles.empty() ? 0.0f : (float) lit / (float) tiles.size();

    // A torn readback survives isfinite and would clamp to exactly the ceiling, which since the
    // ceiling became 2000 is a value the slider can hold -- so a garbage frame could be offered as a
    // real answer. Reject rather than clamp.
    if (!(tiles[nth] > 0.0f) || tiles[nth] >= 1999.0f)
        return;

    const float suggestion = std::clamp(tiles[nth], 0.25f, 1990.0f);

    g_nr.calibUsable = !g_nr.calibPassthrough && litFraction > 0.20f;
    g_nr.calibWhy = g_nr.calibPassthrough
                        ? "this game hands over a frame it already tone mapped, so there is nothing to normalise"
                    : litFraction <= 0.20f ? "too little of this scene is lit to say where the top of the range is"
                                           : "";

    g_nr.calibHistory[g_nr.calibCount % NrState::kCalibHistory] = suggestion;
    g_nr.calibCount++;
    g_nr.calibSuggestion = suggestion;

    // Confidence is the spread of recent answers, not their absolute size. A number that has held
    // still for a second is one worth taking; one that is swinging means the scene is changing under
    // the measurement, and no single value would serve anyway.
    const unsigned int have = std::min<unsigned int>(g_nr.calibCount, NrState::kCalibHistory);

    if (have >= 8)
    {
        float lo = g_nr.calibHistory[0];
        float hi = g_nr.calibHistory[0];

        for (unsigned int i = 0; i < have; ++i)
        {
            lo = std::min(lo, g_nr.calibHistory[i]);
            hi = std::max(hi, g_nr.calibHistory[i]);
        }

        // A spread of 1.0x is perfect agreement and 2x or worse is none.
        const float spread = hi / lo;
        g_nr.calibSteadiness = std::clamp(1.0f - (spread - 1.0f), 0.0f, 1.0f);
    }
}

void ConsumeMeterReadback()
{
    uint32_t done[kMeterReadbackSlots] {};
    uint32_t doneCount = 0;

    for (uint32_t i = 0; i < kMeterReadbackSlots; ++i)
    {
        const auto& slot = s_meterReadback.slots[i];
        if (slot.pending && !slot.consumed && DlssNr::Submission::Completed(slot.captureUsage))
            done[doneCount++] = i;
    }

    std::sort(done, done + doneCount,
              [](uint32_t a, uint32_t b) { return s_meterReadback.slots[a].seq < s_meterReadback.slots[b].seq; });

    for (uint32_t k = 0; k < doneCount; ++k)
    {
        const uint32_t index = done[k];
        auto& slot = s_meterReadback.slots[index];
        slot.consumed = true;

        ID3D12Resource* buffer = g_nr.meterReadback[index];

        // A substituted scene pixel is not exposure. Keep the last valid sample, or zero for the slider fallback.
        if (buffer != nullptr && slot.usable && g_nr.meterExposureValid[index])
        {
            void* mapped = nullptr;
            D3D12_RANGE range { 0, sizeof(float) };

            if (!FAILED(buffer->Map(0, &range, &mapped)))
            {
                const float sample = mapped != nullptr ? *static_cast<const float*>(mapped) : 0.0f;
                const bool haveSample = mapped != nullptr;

                D3D12_RANGE nothingWritten { 0, 0 };
                buffer->Unmap(0, &nothingWritten);

                if (haveSample && DlssNr::Exposure::ValidSample(sample))
                {
                    if (slot.seq > s_meterReadback.publishedSeq)
                    {
                        g_nr.gameExposure = sample;
                        s_meterReadback.publishedSeq = slot.seq;
                    }

                    // The game's own implied white on the frame that recorded this copy, without the user's trim:
                    // pairing a completed readback with the current frame's gamePreExposure invents false excursions
                    // across auto-exposure cuts.
                    const float implied = slot.preExposure / sample;
                    if (g_nr.exposureLatch.Observe(implied))
                    {
                        LOG_WARN("DLSS-NR: the game's exposure is not usable (implied white point as low as {:.4f} and "
                                 "as high as {:.1f}; {} readings below 0.02, {} above 512); using paper white for the "
                                 "rest of the session",
                                 g_nr.exposureLatch.Lowest(), g_nr.exposureLatch.Highest(),
                                 g_nr.exposureLatch.LowCount(), g_nr.exposureLatch.HighCount());
                    }
                }
            }
        }
    }

    const bool strict = DlssNr::Submission::Strict();
    for (uint32_t i = 0; i < kMeterReadbackSlots; ++i)
    {
        auto& slot = s_meterReadback.slots[i];
        if (!slot.pending)
            continue;

        const bool reusable = strict ? DlssNr::Submission::Settled(slot.captureUsage)
                                     : DlssNr::Submission::CaptureReusable(slot.captureUsage);
        if (reusable)
        {
            slot.pending = false;
            slot.consumed = false;
            slot.usable = false;
            slot.captureUsage = {};
            g_nr.meterExposureValid[i] = false;
        }
    }
}

// The meter stops while disabled. ResolveWhitePoint accepts held readings, so invalidate them
// before re-enabling in different light or the first frames can have a colour cast.
//
// In-flight readback slots keep their `pending` state until their GPU fences complete or cancel so a
// post-switch copy never overwrites a readback buffer the GPU is still writing; clearing `usable`
// ensures those pre-switch recordings cannot publish once they finish.
//
// Zero is not a fallback value here, it is the absence of one: ResolveWhitePoint's `> 1e-6f` guard
// fails and the manual slider is used, which is what a game supplying no exposure already gets.
void InvalidateExposureMeter()
{
    g_nr.gameExposure = 0.0f;

    for (bool& valid : g_nr.meterExposureValid)
        valid = false;

    for (auto& slot : s_meterReadback.slots)
        slot.usable = false;

    g_nr.meterFrames = 0;
    g_nr.exposureLatch.Reset();
}

void ShutdownExposureMeter()
{
    bool anyRetained = false;

    for (uint32_t i = 0; i < kMeterReadbackSlots; ++i)
    {
        auto& slot = s_meterReadback.slots[i];
        DlssNr::Submission::PruneFinished(slot.lifetimeUsage);
        const bool settled = DlssNr::Submission::Settled(slot.lifetimeUsage);

        if (g_nr.meterReadback[i] != nullptr)
        {
            if (settled)
                g_nr.meterReadback[i]->Release();
            else
                anyRetained = true;
            g_nr.meterReadback[i] = nullptr;
        }
        else if (!settled)
        {
            anyRetained = true;
        }
    }

    if (g_nr.meter != nullptr)
    {
        if (!anyRetained)
            g_nr.meter->Release();
        g_nr.meter = nullptr;
    }

    if (anyRetained)
    {
        LOG_INFO("DLSS-NR shutdown: exposure meter copy still in flight or unsettled; retaining meter resource(s)");
    }

    // The slots these flags describe have just been released or abandoned, so nothing may vouch for what the next
    // buffers happen to contain. gameExposure is deliberately NOT cleared here: a recreate is a transition within
    // the same scene, and dropping to the slider for a few frames would be the flicker the held value exists to
    // prevent. The user switching the option off is the case where the held value has to go, and that is handled at
    // the edge in Dispatch.
    for (bool& valid : g_nr.meterExposureValid)
        valid = false;

    g_nr.meterFrames = 0;
    g_nr.exposureLatch.Reset();
    s_meterReadback = {};
}

// Called under g_nrMutex before a tracking transition. The existing lock order is NR -> session/status.
void ParkTrackingDiagnostics()
{
    {
        std::lock_guard<std::mutex> lock(g_detailMeasure.mutex);
        ParkDetailMeasureLocked();
        g_detailMeasure.status.running = false;
        g_detailMeasure.status.endReason = "NR generation changed for submission tracking";
    }
    StopPulseLocked();
    StopMotionProbeLocked();
    s_meterReadback = {}; // The old buffers were detached; no slot may describe their replacements.
}

// Keep source selection testable without changing the established exposure law.
float ResolveWhitePoint(int whitePointSource, float whitePointScale, float whitePointTrim, bool isHdrBuffer,
                        bool scanInverted, float scanTrim)
{
    const float anchored =
        isHdrBuffer && whitePointSource == 2
            ? DlssNr::ExposureScan::AnchoredWhitePoint(DlssNr::ExposureScan::BestValue(), scanInverted, scanTrim)
            : 0.0f;
    return DlssNr::Exposure::WhitePoint(whitePointSource, isHdrBuffer, whitePointScale, whitePointTrim,
                                        g_nr.gameExposure, g_nr.gamePreExposure, anchored,
                                        g_nr.exposureLatch.Latched());
}

static int64_t BreaksNowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// One present's outcome, for the alternation the pass can make with the game's own frame (frame-breaks.md). The calls
// of one present are one outcome (a second view or a second call in the chain's present declines by design and is not a
// break): it ran if any of them did, and it is committed when the next present's first call arrives. Called with
// g_nrMutex held. The alternation is logged either way; with SkipStandDown it also starts a hold.
static void CommitFrameOutcome(bool ran, bool standDownOn, const char* why)
{
    namespace FB = DlssNr::FrameBreaks;
    const int64_t ms = BreaksNowMs();
    if (g_nr.skips.Note(ran, standDownOn, ms))
    {
        LOG_WARN("DLSS-NR: the pass alternated with the game's own frame (last skip: {}); holding it off for {} ms "
                 "(SkipStandDown). {} frames run, {} skipped so far",
                 why != nullptr ? why : "none", (long long) FB::kHoldMs, (unsigned long long) g_nr.skips.Ran(),
                 (unsigned long long) g_nr.skips.Skipped());
        return;
    }
    if (!standDownOn && !ran && g_nr.skips.Alternation() >= FB::kMinBreaks && ms - g_nr.skipLoggedMs > 10000)
    {
        g_nr.skipLoggedMs = ms;
        LOG_INFO(
            "DLSS-NR: frames between frames the pass ran on were shown as the game drew them ({} breaks in the last {} "
            "evaluations, last reason: {}); SkipStandDown would hold the pass off instead of alternating",
            g_nr.skips.Alternation(), FB::kWindow, why != nullptr ? why : "none");
        g_nr.skips.ClearWindow();
    }
}

void NoteFrameOutcome(bool ran, bool standDownOn, const char* why)
{
    const uint64_t present = State::Instance().frameCount;
    if (present != 0 && g_nr.skipPresentValid && present == g_nr.skipPresent)
    {
        g_nr.skipPresentRan = g_nr.skipPresentRan || ran;
        if (!ran && why != nullptr)
            g_nr.skipWhy = why;
        return;
    }
    if (g_nr.skipPresentValid)
        CommitFrameOutcome(g_nr.skipPresentRan, standDownOn, g_nr.skipWhy);
    g_nr.skipPresent = present;
    g_nr.skipPresentRan = ran;
    g_nr.skipWhy = ran ? nullptr : why;
    g_nr.skipPresentValid = true;
    if (present == 0)
    {
        CommitFrameOutcome(ran, standDownOn, g_nr.skipWhy);
        g_nr.skipPresentValid = false;
    }
}

// The model is sent a history reset on this evaluation. Said at most every ten seconds, with the cause.
void NoteResetSent(bool frameReset, bool isPolicy, bool isSceneCut)
{
    namespace FB = DlssNr::FrameBreaks;
    const int64_t ms = BreaksNowMs();
    const auto cause = !frameReset  ? FB::ResetCause::Internal
                       : isPolicy   ? FB::ResetCause::Policy
                       : isSceneCut ? FB::ResetCause::SceneCut
                                    : FB::ResetCause::Game;
    g_nr.resetRate.Note(cause, ms);
    if (!g_nr.resetRate.ShouldReport(ms))
        return;
    const auto s = g_nr.resetRate.Summarize(ms, FB::ResetRate::kReportMs);
    LOG_INFO("DLSS-NR resets: {} sent to the model in the last 10 s (game {}, zero-guide policy {}, scene cut {}, this "
             "fork's own {}); at most {} in one second; {} since the session began",
             s.total, s.byCause[static_cast<size_t>(FB::ResetCause::Game)],
             s.byCause[static_cast<size_t>(FB::ResetCause::Policy)],
             s.byCause[static_cast<size_t>(FB::ResetCause::SceneCut)],
             s.byCause[static_cast<size_t>(FB::ResetCause::Internal)], s.peakPerSecond,
             (unsigned long long) g_nr.resetRate.Total());
}

// Whether an alternation is being held off this frame (SkipStandDown). Not a skip: the pass was not asked.
bool FrameBreakHeld(bool enabled) { return g_nr.skips.StandDown(enabled, BreaksNowMs()); }

// Every way out of the pass before it does anything is silent on purpose -- an evaluate that carries
// no depth is normal and would otherwise print every frame forever. That silence is fine until the
// pass does nothing at all and the log has no opinion about why.
//
// So each distinct reason is reported once. Once, not once per frame.
void ReportSkipOnce(const char* reason)
{
    static std::vector<const char*> seen;

    if (reason == nullptr)
        reason = "(null reason)";
    DlssNr::Replay::NoteSkip(reason);

    for (const char* logged : seen)
    {
        if (std::strcmp(logged, reason) == 0)
            return;
    }

    seen.push_back(reason);
    LOG_INFO("DLSS-NR did not run: {}", reason);
}
} // namespace DlssNr::Dx12Internal

namespace DlssNr
{
// The NR panel's diagnostic export (docs/dlssnr/design/diagnostic-export.md): the one TimingContract over the current
// Config, on a click. The frame arguments are placeholders, not a frame's; the export strips their fields.
std::string SettingsContractText()
{
    const Config& cfg = *Config::Instance();
    return Dx12Internal::TimingContract(cfg, cfg.GetDlssNrPassSnapshot(), "none", 0, 0, 0, 0, 0, 0, 0.0f, false, 0, 1,
                                        0, nullptr);
}
} // namespace DlssNr
