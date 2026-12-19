#include "pch.h"
#include <dlssnr/DlssNr_PresentDepthDx12.h>
#include <dlssnr/DlssNr_PresentReset.h>
#include <dlssnr/DlssNr_SlPresentGuides.h>
#include <dlssnr/DlssNr_SlPresentPolicy.h>
#include <sl.h>
#include <new>

#include "DlssNr_Dx12_Internal.h"

#include <dlssnr/DlssNr.h>

#include <dlssnr/DlssNr_Capture.h>
#include <dlssnr/DlssNr_PairCaptureDx12.h>
#include <dlssnr/DlssNr_Proxy.h>
#include <dlssnr/DlssNr_ExposureScan.h>
#include <dlssnr/DlssNr_Replay.h>
#include <dlssnr/DlssNr_ReplayClock.h>
#include <dlssnr/DlssNr_ReplayRecorderDx12.h>
#include <dlssnr/DlssNr_Exposure.h>
#include <dlssnr/DlssNr_Chain.h>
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
#include <wrl/client.h>
#include "precompile/DlssNr_Shader.h"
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

using namespace DlssNr::Dx12Internal;

namespace DlssNr
{
// Creates a dedicated guide clone for the present snapshot ring matching the donor description
// (present_path.hpp:1018-1035): exact source format and flags preserved, Alignment = 0, MipLevels = 1, DepthOrArraySize
// = 1, SampleDesc.Count = 1.
namespace Dx12Internal
{
static D3D12_RESOURCE_DESC PresentGuideDesc(D3D12_RESOURCE_DESC desc)
{
    desc.Alignment = 0;
    desc.MipLevels = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    desc.Flags &= ~(D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE | D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS);
    desc.DepthOrArraySize = 1;
    desc.SampleDesc.Count = 1;
    return desc;
}
} // namespace Dx12Internal

namespace Dx12Internal
{
static ID3D12Resource* CreatePresentGuideClone(ID3D12Device* device, ID3D12Resource* source)
{
    if (!DeviceChildBelongsTo(device, source))
        return nullptr;

    const D3D12_RESOURCE_DESC src = source->GetDesc();
    if (src.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || src.DepthOrArraySize != 1 || src.SampleDesc.Count != 1)
        return nullptr;

    D3D12_HEAP_PROPERTIES heap {};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;

    // As present_path.hpp:1029: a plain layout, and no flag that would stop the copy being read (DENY_SHADER_RESOURCE)
    // or let it decay to COMMON between submissions (ALLOW_SIMULTANEOUS_ACCESS). The reuse check compares the
    // stored source flags, so this does not rebuild the clone every frame.
    const auto desc = PresentGuideDesc(src);

    if (!PresentGuideCopyCompatible(device, src, desc))
        return nullptr;

    ID3D12Resource* res = nullptr;
    const HRESULT hr =
        device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&res));

    if (SUCCEEDED(hr) && res != nullptr)
        return res;

    return nullptr;
}
} // namespace Dx12Internal

// What an evaluate says about the picture its guides belong to: the device their copies live on, and the output's
// extent and base. The extent is the caller's, read from the output resource of whichever API made it (a D3D12
// evaluate's D3D12OutputExtent, a native D3D11 one's own texture); the base is the evaluate's
// DLSS.Output.Subrect.Base, read the same way for both.
namespace Dx12Internal
{
static DlssNr::PresentGuideIdentity::Stamp EvaluateOutput(NVSDK_NGX_Parameter* params, const void* device,
                                                          uint32_t outputWidth, uint32_t outputHeight)
{
    DlssNr::PresentGuideIdentity::Stamp stamp;
    stamp.device = device;
    stamp.outputWidth = outputWidth;
    stamp.outputHeight = outputHeight;

    params->Get(NVSDK_NGX_Parameter_DLSS_Output_Subrect_Base_X, &stamp.outputBaseX);
    params->Get(NVSDK_NGX_Parameter_DLSS_Output_Subrect_Base_Y, &stamp.outputBaseY);
    return stamp;
}
} // namespace Dx12Internal

// A D3D12 evaluate's output extent: its Output resource, or zero when it named none.
namespace Dx12Internal
{
static void D3D12OutputExtent(NVSDK_NGX_Parameter* params, uint32_t* width, uint32_t* height)
{
    *width = 0;
    *height = 0;

    if (ID3D12Resource* output = GetResource(params, NVSDK_NGX_Parameter_Output, "DLSSD.Output"))
    {
        const auto desc = output->GetDesc();
        *width = static_cast<uint32_t>(desc.Width);
        *height = desc.Height;
    }
}
} // namespace Dx12Internal

// The stamp, at capture: the evaluate's output (EvaluateOutput), and how much of the guides is real.
namespace Dx12Internal
{
static void StampPresentGuide(size_t slot, DlssNr::PresentGuideIdentity::Stamp stamp, const DlssNrFrameInfo& frame,
                              uint32_t depthWidth, uint32_t depthHeight)
{
    const auto render = DlssNr::PresentGuideIdentity::RenderExtent(frame.RenderSubrectWidth, frame.RenderSubrectHeight,
                                                                   depthWidth, depthHeight);
    stamp.renderWidth = render.width;
    stamp.renderHeight = render.height;

    g_guideIdentity.tracker.StampCapture(slot, stamp, NowMs());
}
} // namespace Dx12Internal

namespace Dx12Internal
{
static void NoteGuideCapture(DlssNr::PresentGuideIdentity::ProducerReason reason,
                             const DlssNr::PresentGuides::AcquireReport& acquire, uint64_t residentBytes,
                             uint64_t parkedBytes)
{
    g_guideIdentity.producer.SetCapacity(g_presentGuideRing.ActiveLimit());
    if (reason == DlssNr::PresentGuideIdentity::ProducerReason::Recorded)
    {
        g_guideIdentity.producer.NoteRecorded(acquire.kind, residentBytes, parkedBytes);
        return;
    }

    g_guideIdentity.producer.NoteSkipped(reason, acquire, residentBytes, parkedBytes);
    g_guideIdentity.status.NoteProducer(reason);
}
} // namespace Dx12Internal

namespace Dx12Internal
{
static void NoteBridgePresentedExtent(unsigned int width, unsigned int height)
{
    if (width != 0 && height != 0)
        g_bridgePresentedExtent = static_cast<uint64_t>(width) << 32 | height;
}
} // namespace Dx12Internal

// Who presents, for rule 3: the swapchain's window, so that the game's Streamline proxy at the boundary and the
// swapchain beneath it (the wrapped entry) are one presenter, not two that would refuse each other's captures. The
// swapchain itself when it has no window. Called before the lock: a call into the swapchain under it is not needed.
namespace Dx12Internal
{
const void* PresentGuidePresenter(IDXGISwapChain3* swapchain)
{
    HWND window = nullptr;

    if (swapchain != nullptr && SUCCEEDED(swapchain->GetHwnd(&window)) && window != nullptr)
        return window;

    return swapchain;
}
} // namespace Dx12Internal

// GuideAsk is declared in DlssNr_Dx12_Internal.h.

// A separate gauge: the saturating count word uses all 64 bits. Never tear the limit from its reason.
static std::atomic<PresentGuideBudget::Snapshot> guideCapacity {};

// The rules over this present's pick (D2): the answer's slot is the pick or none. Marks a frame boundary and notes
// the presenter. A ring that never recorded -- a title with no upscaler -- is not asked: no boundary, no presenter.
namespace Dx12Internal
{
static GuideAsk AskGuideIdentity(const DlssNr::PresentGuideIdentity::Consumer& consumer, const void* device,
                                 const void* presenter, unsigned int width, unsigned int height, size_t picked,
                                 bool enforceLag)
{
    GuideAsk ask;

    if (g_presentGuideRing.NewestRecordedSequence() == 0)
        return ask;

    ask.asked = true;
    ask.present.device = device;
    ask.present.width = width;
    ask.present.height = height;
    ask.present.swapchain = presenter;
    ask.present.lastConsumed = consumer.LastConsumed();
    ask.present.nowMs = NowMs();
    ask.present.enforceLag = enforceLag;
    ask.decision = g_guideIdentity.tracker.AtPresent(picked, g_presentGuideRing, ask.present);
    return ask;
}
} // namespace Dx12Internal

// What the present did with the answer: in the consumer's window (a line when one is due) when `logged`, and in the
// status, published once a second. A use moves rule 5's record whether it is logged or not: a host that is not logged
// may still be running the pass (a bridge host built at HookMethod=2 keeps going after it changes).
namespace Dx12Internal
{
static void CountGuideIdentity(DlssNr::PresentGuideIdentity::Consumer& consumer, const GuideAsk& ask, size_t picked,
                               DlssNr::PresentGuideIdentity::Outcome outcome, bool logged)
{
    // The steady clock, through NowMs, which reads it, so the windows run on the clock the rest of the glue uses.
    const DlssNr::PresentGuideIdentity::Clock::time_point now { std::chrono::milliseconds(NowMs()) };

    std::string line;
    if ((ask.asked || g_guideIdentity.producer.Open().attempts != 0) && logged &&
        consumer.Note(ask.decision, picked, g_presentGuideRing, g_guideIdentity.tracker.Stamped(), ask.present, outcome,
                      now, &line, &g_guideIdentity.producer))
    {
        LOG_INFO("{}", line);
    }
    else if (ask.asked && !logged && outcome == DlssNr::PresentGuideIdentity::Outcome::Used)
    {
        consumer.MarkUsed(g_presentGuideRing.GetSlot(picked).sequence);
    }

    DlssNr::PresentGuideIdentity::Status second;
    if (g_guideIdentity.status.Add(outcome, ask.decision.reason, now, &second))
    {
        g_guideStatus = DlssNr::PresentGuideIdentity::Pack(second);
        guideCapacity.store(g_guideIdentity.producer.Open().capacity);
        g_guideStatusAtMs = NowMs();
    }
}
} // namespace Dx12Internal

// A change of guide source that has held for kSourceStable presents drops the model's history once (D3), through the
// same request a route switch makes. Said the first three times and then every hundredth. Every present whose pass
// runs is noted, a ring that never recorded included: its frames are the zero or synthesized side, so the change to
// the game's guides when captures start is a change like any other, and a title that never captures never changes.
// The answer: whether the game's guides still hold the history after this present, which a single miss does not
// change (the ZeroGuideReset policy waits for that too).
namespace Dx12Internal
{
static bool NoteGuideSource(DlssNr::PresentGuideIdentity::SourceHistory& history, bool game, const char* consumer)
{
    if (!history.Note(game))
        return history.Established() == 1;

    g_resetOnReturn = true;

    static unsigned long long resets = 0;
    if (++resets <= 3 || resets % 100 == 0)
    {
        LOG_INFO("{}", std::string("DLSS-NR present guides, ") + consumer + ": the model's history restarts on " +
                           (game ? "the game's depth and motion" : "zero or synthesized guides") + ", held for " +
                           std::to_string(DlssNr::PresentGuideIdentity::kSourceStable) + " frames (" +
                           std::to_string(resets) + " so far)");
    }

    return history.Established() == 1;
}
} // namespace Dx12Internal

// The D3D12 present pass, right after its pick. Rule 6 is enforced at the game's own Present only (`boundary`).
namespace Dx12Internal
{
GuideAsk AskPresentPassGuides(ID3D12Device* device, const void* presenter, unsigned int width, unsigned int height,
                              size_t picked, bool boundary)
{
    return AskGuideIdentity(g_guideIdentity.present, device, presenter, width, height, picked, boundary);
}
} // namespace Dx12Internal

namespace Dx12Internal
{
void CountPresentPassGuides(const GuideAsk& ask, size_t picked, DlssNr::PresentGuideIdentity::Outcome outcome)
{
    CountGuideIdentity(g_guideIdentity.present, ask, picked, outcome, true);
}
} // namespace Dx12Internal

// For a present whose pass runs. `routeStarts`: the first present on this route since the upscaled one ran, which
// resets the model on its own; the source is counted from there. True while the game's guides hold the history.
namespace Dx12Internal
{
bool NotePresentPassGuideSource(bool game, bool routeStarts)
{
    if (routeStarts)
        g_guideIdentity.presentSource.Reset();

    return NoteGuideSource(g_guideIdentity.presentSource, game, "D3D12 present");
}
} // namespace Dx12Internal

// The D3D12 pass under RequireDlss, on a frame with no guides the rules accept: shown as the game drew it.
namespace Dx12Internal
{
void NotePresentGuideWaiting()
{
    g_guideFallback = static_cast<uint8_t>(DlssNr::PresentGuideIdentity::Fallback::Waiting);
}
} // namespace Dx12Internal

// The D3D11 bridge's present host, right after its pick in CapturedPresentGuides. A host once built keeps asking after
// the pass is switched off or HookMethod leaves 2, the only value the bridge is built for; the answer still holds
// then, but the present is not logged. Rule 6 is not enforced here: nothing has measured this route.
namespace Dx12Internal
{
static GuideAsk AskBridgeGuides(ID3D12GraphicsCommandList* cmdList, const void* presenter, unsigned int width,
                                unsigned int height, size_t picked)
{
    // A ring that never recorded (Divinity, any bridge title with no upscaler): nothing to ask, so not even the list.
    if (g_presentGuideRing.NewestRecordedSequence() == 0)
        return {};

    // The device the bridge's list reads the copies on. Compared as an identity only; the list keeps it alive. A
    // list with no device is asked with none, which rule 1 refuses.
    ID3D12Device* device = nullptr;
    if (cmdList != nullptr && SUCCEEDED(cmdList->GetDevice(IID_PPV_ARGS(&device))) && device != nullptr)
        device->Release();
    else
        device = nullptr;

    return AskGuideIdentity(g_guideIdentity.bridge, device, presenter, width, height, picked, false);
}
} // namespace Dx12Internal

// True while the game's guides hold the bridge's history.
namespace Dx12Internal
{
static bool CountBridgeGuides(const GuideAsk& ask, size_t picked, DlssNr::PresentGuideIdentity::Outcome outcome,
                              const void* presenter)
{
    const Config& cfg = *Config::Instance();
    const bool logged =
        presenter != nullptr && cfg.DlssNrEnabled.value_or_default() && cfg.DlssNrHookMethod.value_or_default() == 2;

    CountGuideIdentity(g_guideIdentity.bridge, ask, picked, outcome, logged);
    return NoteGuideSource(g_guideIdentity.bridgeSource, outcome == DlssNr::PresentGuideIdentity::Outcome::Used,
                           "D3D11 bridge");
}
} // namespace Dx12Internal

void NotePresentGuideFallback(bool synthesized)
{
    using DlssNr::PresentGuideIdentity::Fallback;
    g_guideFallback = static_cast<uint8_t>(synthesized ? Fallback::Synthesized : Fallback::Zero);
}

// The last second of guide outcomes, when a present host published one lately: the present route is running.
namespace Dx12Internal
{
bool RecentGuideStatus(DlssNr::PresentGuideIdentity::Status* status)
{
    const long long at = g_guideStatusAtMs.load();

    if (at == 0 || NowMs() - at > 2000)
        return false;

    *status = DlssNr::PresentGuideIdentity::Unpack(g_guideStatus.load());
    status->capacity = guideCapacity.load();
    return true;
}
} // namespace Dx12Internal

namespace Dx12Internal
{
static DlssNr::PresentGuideIdentity::Fallback RecentGuideFallback()
{
    return static_cast<DlssNr::PresentGuideIdentity::Fallback>(g_guideFallback.load());
}
} // namespace Dx12Internal

namespace Dx12Internal
{
DlssNr::PresentGuideIdentity::Source RecentGuideSource(const DlssNr::PresentGuideIdentity::Status& status)
{
    return DlssNr::PresentGuideIdentity::SourceOf(status, RecentGuideFallback());
}
} // namespace Dx12Internal

std::string PresentGuidesLine()
{
    DlssNr::PresentGuideIdentity::Status status;

    if (!Config::Instance()->DlssNrEnabled.value_or_default() || !RecentGuideStatus(&status))
        return {};

    return DlssNr::PresentGuideIdentity::GuidesLine(status, RecentGuideFallback()) + "; " +
           PresentGuideBudget::Describe(status.capacity);
}

// The guides one capture copies into the present guide ring, wherever they came from: a D3D12 evaluate's own
// resources (CaptureTemporal), or the bridge's D3D12 side of a native D3D11 evaluate's (CaptureBridgedGuides). The
// states are where each source rests on the list, before and after the copy. `output` is EvaluateOutput's, without
// its device, which is the depth's.
namespace Dx12Internal
{
struct GuideCapture
{
    ID3D12Resource* depth = nullptr;
    ID3D12Resource* motion = nullptr;
    D3D12_RESOURCE_STATES depthState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    D3D12_RESOURCE_STATES motionState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    DlssNr::PresentGuideIdentity::Stamp output {};
};
} // namespace Dx12Internal

namespace
{
struct SlGuideState
{
    SlPresent::Frames frames;
    std::array<DlssNrFrameInfo, SlPresent::Frames::Capacity> constants {};
    const void* device = nullptr;
    const void* presenter = nullptr;
    const void* chain = nullptr;
    uint32_t width = 0, height = 0;
    uint64_t boundaryEpoch = 0;
    uint32_t presentToken = 0;
    bool ambiguous = false, tokenMatched = false;
};
// Guarded by g_nrMutex; no game resource/list reference is retained.
SlGuideState slGuides;
thread_local SlPresent::Marker slMarker;

// eOnlyValidNow permits the caller to release its resource after this call. Keep our source references
// through the same exact recording proof used by the cloned guides; never through a timer or a bare fence.
bool SlSourceRetirementCapacity(size_t reservations)
{
    size_t stuck = 0;
    for (const auto& retired : g_nrRetired)
        stuck += retired.stuck;
    const size_t counted = g_nrRetired.size() - std::min<size_t>(stuck, 64);
    if (!reservations || !Chain::RetirementAllowed(counted + reservations - 1))
        return false;
    try
    {
        g_nrRetired.reserve(g_nrRetired.size() + reservations);
        return true;
    }
    catch (const std::bad_alloc&)
    {
        return false;
    }
}

bool SlUpscalerCaptured(uint64_t epoch)
{
    for (size_t i = 0; i < g_presentGuideRing.ActiveLimit(); ++i)
    {
        const auto& stamp = g_guideIdentity.tracker.Stamped()[i];
        if (g_presentGuideRing.GetSlot(i).recorded && !stamp.streamline && stamp.presentEpoch == epoch)
            return true;
    }
    return false;
}
} // namespace

namespace Dx12Internal
{
static uint64_t PresentGuideCloneBytes(ID3D12Device* device, ID3D12Resource* res)
{
    if (device == nullptr || res == nullptr)
        return 0;

    const D3D12_RESOURCE_DESC desc = res->GetDesc();
    const D3D12_RESOURCE_ALLOCATION_INFO info = device->GetResourceAllocationInfo(0, 1, &desc);
    if (info.SizeInBytes == 0 || info.SizeInBytes == UINT64_MAX)
        return 0;

    return info.SizeInBytes;
}
} // namespace Dx12Internal

namespace Dx12Internal
{
static bool PresentGuideRetirementCapacity()
{
    size_t stuck = 0;
    for (const auto& retired : g_nrRetired)
        stuck += retired.stuck;
    const size_t counted = g_nrRetired.size() - std::min<size_t>(stuck, 64);
    return DlssNr::Chain::RetirementAllowed(counted);
}
} // namespace Dx12Internal

namespace Dx12Internal
{
static uint64_t ResidentGuideBytes()
{
    uint64_t total = 0;
    for (const auto& clone : g_presentGuideClones)
    {
        if (clone.depth != nullptr)
            total = PresentGuideBudget::Add(total, clone.depthBytes);
        if (clone.motion != nullptr)
            total = PresentGuideBudget::Add(total, clone.motionBytes);
    }
    return total;
}
} // namespace Dx12Internal

namespace Dx12Internal
{
static uint64_t ParkedGuideBytes()
{
    uint64_t total = 0;
    for (const auto& entry : g_nrRetired)
    {
        if (entry.resource != nullptr)
            total = PresentGuideBudget::Add(total, entry.cloneBytes);
    }
    return total;
}
} // namespace Dx12Internal

namespace Dx12Internal
{
// Only touched under g_nrMutex. Charge intervening guide allocations against the cached usage;
// never credit a release until DXGI observes it.
struct GuideMemory
{
    Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter;
    LUID luid {};
    int64_t sampled = -1;
    DXGI_QUERY_VIDEO_MEMORY_INFO memory {};
    bool valid = false;

    void Read(ID3D12Device* device, int64_t now, PresentGuideBudget::Observation& o)
    {
        const auto id = device->GetAdapterLuid();
        if (id.LowPart != luid.LowPart || id.HighPart != luid.HighPart)
        {
            *this = {};
            luid = id;
        }
        if (sampled < 0 || now < sampled || now - sampled >= PresentGuideBudget::kMemoryCacheTtlMs)
        {
            sampled = now;
            if (!adapter)
                adapter.Attach(OpenVideoMemoryAdapter(device));
            memory = {};
            valid = adapter && SUCCEEDED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &memory));
            if (!valid)
                adapter.Reset();
        }
        o.dxgiFresh = valid;
        o.dxgiBudgetBytes = valid ? memory.Budget : 0;
        o.dxgiUsageBytes = valid ? memory.CurrentUsage : 0;
    }
};
static GuideMemory guideMemory;

void ResetGuideMemory()
{
    guideMemory = {};
    g_guideStatusAtMs = 0;
}
} // namespace Dx12Internal

namespace Dx12Internal
{
static bool AdmitGuideAllocation(ID3D12Device* device, size_t slot, const D3D12_RESOURCE_DESC* depth,
                                 const D3D12_RESOURCE_DESC* motion, int64_t now, uint64_t& depthBytes,
                                 uint64_t& motionBytes)
{
    using namespace PresentGuideBudget;
    const auto bytes = [device](const D3D12_RESOURCE_DESC* source) -> uint64_t
    {
        if (!source)
            return 0;
        const auto desc = PresentGuideDesc(*source);
        const auto size = device->GetResourceAllocationInfo(0, 1, &desc).SizeInBytes;
        return size ? size : UINT64_MAX;
    };
    depthBytes = bytes(depth);
    motionBytes = bytes(motion);
    Observation o;
    o.isGrowth = slot >= PresentGuides::kMinRingSize;
    o.requestedPairBytes = Add(depthBytes, motionBytes);
    o.residentBytes = ResidentGuideBytes();
    o.parkedBytes = ParkedGuideBytes();
    // A hot opt-in can inherit unknown sizes from the unbudgeted path.
    for (const auto& c : g_presentGuideClones)
        if ((c.depth && !c.depthBytes) || (c.motion && !c.motionBytes))
            o.requestedPairBytes = 0;
    for (const auto& retired : g_nrRetired)
        if (retired.unknownCloneBytes)
            o.requestedPairBytes = 0;
    guideMemory.Read(device, now, o);
    auto& producer = g_guideIdentity.producer;
    producer.NoteBudget(o);
    const auto decision = Evaluate(o);
    if (decision.allowed)
        return true;
    producer.growth.BudgetRefused(decision.refusal, now);
    return false;
}
} // namespace Dx12Internal

namespace Dx12Internal
{
static void NoteCaptureSkipUnlocked(DlssNr::PresentGuideIdentity::ProducerReason reason)
{
    std::lock_guard<std::mutex> nrLock(g_nrMutex);
    NoteGuideCapture(reason, {}, ResidentGuideBytes(), ParkedGuideBytes());
}
} // namespace Dx12Internal

namespace Dx12Internal
{
static bool ParkGuideTail(size_t slot)
{
    auto& clone = g_presentGuideClones[slot];
    if (!PresentGuideRetirementCapacity() || !Submission::Settled(clone.readUsage))
        return false;
    ParkNrClone(clone.depth, clone.writeUsage, clone.tracked);
    ParkNrClone(clone.motion, clone.writeUsage, clone.tracked);
    clone = {};
    g_guideIdentity.tracker.Forget(slot);
    return true;
}
} // namespace Dx12Internal

// The capture: a ring slot, its clones (rebuilt for another device, format, size or flags, the old ones parked, never
// freed under the GPU), the copies recorded on cmdList and tracked before anything is recorded, the stamp, the commit.
// True when committed. Takes g_nrMutex.
namespace Dx12Internal
{
static bool CaptureGuides(ID3D12GraphicsCommandList* cmdList, const GuideCapture& source, const DlssNrFrameInfo& frame)
{
    DlssNr::PresentDepthDx12::InternalScope depthInternal;
    if (g_nr.failed)
        return false;

    if (cmdList == nullptr || source.depth == nullptr || source.motion == nullptr)
    {
        NoteCaptureSkipUnlocked(DlssNr::PresentGuideIdentity::ProducerReason::MissingInput);
        return false;
    }

    ID3D12Resource* depth = source.depth;
    ID3D12Resource* motion = source.motion;

    ID3D12Device* device = nullptr;
    if (FAILED(depth->GetDevice(IID_PPV_ARGS(&device))) || device == nullptr)
    {
        NoteCaptureSkipUnlocked(DlssNr::PresentGuideIdentity::ProducerReason::Device);
        return false;
    }

    if (!DeviceChildBelongsTo(device, cmdList) || !DeviceChildBelongsTo(device, motion))
    {
        device->Release();
        NoteCaptureSkipUnlocked(DlssNr::PresentGuideIdentity::ProducerReason::Device);
        return false;
    }

    const auto depthDesc = depth->GetDesc();
    const auto motionDesc = motion->GetDesc();

    if (depthDesc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || depthDesc.DepthOrArraySize != 1 ||
        depthDesc.SampleDesc.Count != 1 || motionDesc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
        motionDesc.DepthOrArraySize != 1 || motionDesc.SampleDesc.Count != 1)
    {
        device->Release();
        NoteCaptureSkipUnlocked(DlssNr::PresentGuideIdentity::ProducerReason::Incompatible);
        return false;
    }

    auto depthCopyDesc = depthDesc;
    auto motionCopyDesc = motionDesc;
    depthCopyDesc.MipLevels = motionCopyDesc.MipLevels = 1;
    if (!PresentGuideCopyCompatible(device, depthDesc, depthCopyDesc) ||
        !PresentGuideCopyCompatible(device, motionDesc, motionCopyDesc))
    {
        device->Release();
        NoteCaptureSkipUnlocked(DlssNr::PresentGuideIdentity::ProducerReason::Incompatible);
        return false;
    }

    struct AllocFailKey
    {
        const void* device;
        DXGI_FORMAT format;
        uint64_t width;
        uint32_t height;
        auto operator<=>(const AllocFailKey&) const = default;
    };
    static std::set<AllocFailKey> s_failedAllocs;

    const void* const devId = static_cast<const void*>(device);

    std::lock_guard<std::mutex> nrLock(g_nrMutex);

    // All tag metadata is rechecked under the same lock as the ring, before allocation or GPU recording.
    if (source.output.streamline &&
        (!SlPresent::Enabled() || slGuides.ambiguous || slGuides.device != device ||
         slGuides.width != source.output.outputWidth || slGuides.height != source.output.outputHeight ||
         SlUpscalerCaptured(g_guideIdentity.tracker.Epoch()) ||
         !slGuides.frames.Capture(source.output.slToken, source.output.slRevision, g_guideIdentity.tracker.Epoch())))
    {
        device->Release();
        return false;
    }
    TickNrRetired();
    g_guideIdentity.producer.SetBytes(ResidentGuideBytes(), ParkedGuideBytes());

    if (s_failedAllocs.contains({ devId, depthDesc.Format, depthDesc.Width, depthDesc.Height }) ||
        s_failedAllocs.contains({ devId, motionDesc.Format, motionDesc.Width, motionDesc.Height }))
    {
        device->Release();
        NoteGuideCapture(DlssNr::PresentGuideIdentity::ProducerReason::AllocFailed, {}, ResidentGuideBytes(),
                         ParkedGuideBytes());
        return false;
    }

    const auto isReadInFlight = [](void* token) -> bool
    {
        if (token == nullptr)
            return false;
        auto* c = static_cast<PresentGuideClone*>(token);
        if (!c->readTracked)
            return false;
        if (DlssNr::Submission::Completed(c->presentReadUsage))
        {
            c->readTracked = false;
            return false;
        }
        return true;
    };

    const auto isWriteInFlight = [](void* token) -> bool
    {
        if (token == nullptr)
            return false;
        auto& writeUsage = *static_cast<DlssNr::Submission::Usage*>(token);
        return !DlssNr::Submission::CaptureReusable(writeUsage);
    };

    const auto isShapeMatch = [&](size_t i) -> bool
    {
        const auto& c = g_presentGuideClones[i];
        return c.depth != nullptr && c.motion != nullptr && c.deviceIdentity == devId &&
               c.sourceDepthFormat == depthDesc.Format && c.sourceDepthWidth == depthDesc.Width &&
               c.sourceDepthHeight == depthDesc.Height && c.sourceDepthFlags == depthDesc.Flags &&
               c.sourceMotionFormat == motionDesc.Format && c.sourceMotionWidth == motionDesc.Width &&
               c.sourceMotionHeight == motionDesc.Height && c.sourceMotionFlags == motionDesc.Flags;
    };

    DlssNr::PresentGuides::AcquireReport acquire {};
    const bool enabled = Config::Instance()->DlssNrPresentGuideGrowth.value_or_default();
    const auto active = g_presentGuideRing.ActiveLimit();
    auto& producer = g_guideIdentity.producer;
    auto& growth = producer.growth;
    const auto now = enabled || active > PresentGuides::kMinRingSize ? NowMs() : 0;
    bool trim = growth.Begin(enabled, active, now);
    // During a trim, first try leaving the tail idle so accumulated present reads can settle.
    size_t slot = PresentGuides::kNoSlot;
    if (trim)
        slot = g_presentGuideRing.AcquireForRecord(isReadInFlight, isWriteInFlight, isShapeMatch, &acquire,
                                                   enabled ? active - 1 : PresentGuides::kMinRingSize);
    if (!trim || (enabled && slot == PresentGuides::kNoSlot))
    {
        trim = false;
        slot = g_presentGuideRing.AcquireForRecord(isReadInFlight, isWriteInFlight, isShapeMatch, &acquire);
        if (enabled && acquire.busyLastRead + acquire.busyReadInFlight + acquire.busyWriteInFlight + 1 >= active)
            growth.AtCapacity(now);
    }
    const bool growing = slot == PresentGuides::kNoSlot && enabled && producer.MayGrow(active, now);
    if (growing)
    {
        slot = active;
        acquire.slot = slot;
        acquire.kind = PresentGuides::AcquireKind::ReusedEmpty;
    }
    if (slot >= DlssNr::PresentGuides::kRingSize)
    {
        device->Release();
        NoteGuideCapture(DlssNr::PresentGuideIdentity::ProducerReason::SlotsBusy, acquire, ResidentGuideBytes(),
                         ParkedGuideBytes());
        return false;
    }

    auto& clone = g_presentGuideClones[slot];

    const bool replaceDepth =
        clone.depth != nullptr &&
        (clone.deviceIdentity != devId || clone.sourceDepthFormat != depthDesc.Format ||
         clone.sourceDepthWidth != depthDesc.Width || clone.sourceDepthHeight != depthDesc.Height ||
         clone.sourceDepthFlags != depthDesc.Flags);
    const bool replaceMotion =
        clone.motion != nullptr &&
        (clone.deviceIdentity != devId || clone.sourceMotionFormat != motionDesc.Format ||
         clone.sourceMotionWidth != motionDesc.Width || clone.sourceMotionHeight != motionDesc.Height ||
         clone.sourceMotionFlags != motionDesc.Flags);
    const bool needDepth = clone.depth == nullptr || replaceDepth;
    const bool needMotion = clone.motion == nullptr || replaceMotion;

    if ((replaceDepth || replaceMotion || growing) && !PresentGuideRetirementCapacity())
    {
        device->Release();
        NoteGuideCapture(DlssNr::PresentGuideIdentity::ProducerReason::RetiredCap, acquire, ResidentGuideBytes(),
                         ParkedGuideBytes());
        return false;
    }

    if (source.output.streamline && !SlSourceRetirementCapacity(2 + size_t(replaceDepth) + size_t(replaceMotion)))
    {
        device->Release();
        NoteGuideCapture(DlssNr::PresentGuideIdentity::ProducerReason::RetiredCap, acquire, ResidentGuideBytes(),
                         ParkedGuideBytes());
        return false;
    }

    uint64_t depthBytes = 0, motionBytes = 0;
    if (enabled && (needDepth || needMotion) &&
        !AdmitGuideAllocation(device, slot, needDepth ? &depthDesc : nullptr, needMotion ? &motionDesc : nullptr, now,
                              depthBytes, motionBytes))
    {
        device->Release();
        NoteGuideCapture(DlssNr::PresentGuideIdentity::ProducerReason::Budget, acquire, ResidentGuideBytes(),
                         ParkedGuideBytes());
        return false;
    }

    Microsoft::WRL::ComPtr<ID3D12Resource> newDepth;
    Microsoft::WRL::ComPtr<ID3D12Resource> newMotion;
    if (needDepth)
        newDepth.Attach(CreatePresentGuideClone(device, depth));
    if (needMotion)
        newMotion.Attach(CreatePresentGuideClone(device, motion));

    ID3D12Resource* const candDepth = needDepth ? newDepth.Get() : clone.depth;
    ID3D12Resource* const candMotion = needMotion ? newMotion.Get() : clone.motion;

    const bool copyCompatible = candDepth != nullptr && candMotion != nullptr &&
                                DeviceChildBelongsTo(device, candDepth) && DeviceChildBelongsTo(device, candMotion) &&
                                PresentGuideCopyCompatible(device, depthDesc, candDepth->GetDesc()) &&
                                PresentGuideCopyCompatible(device, motionDesc, candMotion->GetDesc());
    if (candDepth != nullptr && candMotion != nullptr && !copyCompatible)
    {
        device->Release();
        if (!replaceDepth && !replaceMotion)
            g_presentGuideRing.InvalidateSlot(slot);
        NoteGuideCapture(DlssNr::PresentGuideIdentity::ProducerReason::Incompatible, acquire, ResidentGuideBytes(),
                         ParkedGuideBytes());
        return false;
    }

    if (candDepth == nullptr || candMotion == nullptr)
    {
        device->Release();
        // An optional extra allocation failing must not blacklist working baseline clones.
        if (candDepth == nullptr && slot < PresentGuides::kMinRingSize)
            s_failedAllocs.insert({ devId, depthDesc.Format, depthDesc.Width, depthDesc.Height });
        if (candMotion == nullptr && slot < PresentGuides::kMinRingSize)
            s_failedAllocs.insert({ devId, motionDesc.Format, motionDesc.Width, motionDesc.Height });

        LOG_ERROR("DLSS-NR present guides: clone allocation failed on device {:p}; present route will use neutral "
                  "guides",
                  devId);
        NoteGuideCapture(DlssNr::PresentGuideIdentity::ProducerReason::AllocFailed, acquire, ResidentGuideBytes(),
                         ParkedGuideBytes());
        return false;
    }

    // Submission tracking before ANY barrier, recording, or old-clone retirement on this list (Correction 4)
    const auto savedWriteUsage = clone.writeUsage;
    const auto savedCaptureWriteUsage = clone.captureWriteUsage;
    clone.captureWriteUsage = {}; // reset single capture write usage for eligibility (Correction 2)
    const bool trackedNow = DlssNr::Submission::Track(cmdList, clone.writeUsage) &&
                            DlssNr::Submission::Track(cmdList, clone.captureWriteUsage);
    if (!trackedNow)
    {
        clone.writeUsage = savedWriteUsage;
        clone.captureWriteUsage = savedCaptureWriteUsage;
        device->Release();
        static bool s_loggedTrackFail = false;
        if (!s_loggedTrackFail)
        {
            LOG_WARN("DLSS-NR present guides: evaluate command list refused submission tracking (type != DIRECT or "
                     "sealed); skipping guide snapshot");
            s_loggedTrackFail = true;
        }
        NoteGuideCapture(DlssNr::PresentGuideIdentity::ProducerReason::TrackRefused, acquire, ResidentGuideBytes(),
                         ParkedGuideBytes());
        return false;
    }

    if (source.output.streamline)
    {
        // Track succeeded and retirement capacity was reserved before any AddRef/copy. ParkNrClone consumes
        // these references; release requires Settled on captureWriteUsage, including reset/replay/device loss.
        ID3D12Resource* retainedDepth = depth;
        ID3D12Resource* retainedMotion = motion;
        retainedDepth->AddRef();
        retainedMotion->AddRef();
        ParkNrClone(retainedDepth, clone.captureWriteUsage, true);
        ParkNrClone(retainedMotion, clone.captureWriteUsage, true);
    }

    if (enabled && (needDepth || needMotion))
        guideMemory.memory.CurrentUsage =
            PresentGuideBudget::Add(guideMemory.memory.CurrentUsage, depthBytes + motionBytes);
    else if (!enabled)
    {
        if (needDepth || needMotion)
            guideMemory.sampled = -1; // never carry a sample across unbudgeted allocations
        if (needDepth)
            depthBytes = PresentGuideCloneBytes(device, newDepth.Get());
        if (needMotion)
            motionBytes = PresentGuideCloneBytes(device, newMotion.Get());
    }
    device->Release();

    if (replaceDepth)
        ParkNrClone(clone.depth, savedWriteUsage, clone.tracked);
    if (replaceMotion)
        ParkNrClone(clone.motion, savedWriteUsage, clone.tracked);
    if (needDepth)
    {
        clone.depth = newDepth.Detach();
        clone.depthBytes = depthBytes;
    }
    if (needMotion)
    {
        clone.motion = newMotion.Detach();
        clone.motionBytes = motionBytes;
    }

    clone.deviceIdentity = devId;
    // Never set back to false: earlier captures' writes may still be pending on the GPU.
    clone.tracked = true;

    clone.sourceDepthFormat = depthDesc.Format;
    clone.sourceDepthWidth = depthDesc.Width;
    clone.sourceDepthHeight = depthDesc.Height;
    clone.sourceDepthFlags = depthDesc.Flags;

    clone.sourceMotionFormat = motionDesc.Format;
    clone.sourceMotionWidth = motionDesc.Width;
    clone.sourceMotionHeight = motionDesc.Height;
    clone.sourceMotionFlags = motionDesc.Flags;

    // With GpuTiming off nothing below reads the timing settings (a mutex) or fills metadata.
    std::optional<DlssNr::GpuTiming::Region> captureTiming;
    DlssNr::GpuTiming::RegionMetadata captureMetadata;
    if (Config::Instance()->DlssNrGpuTimingRequested())
    {
        const auto& cfg = *Config::Instance();
        const auto timingSettings = cfg.GetDlssNrGpuTimingSettings();
        if (timingSettings.Enabled && !cfg.DlssNrUseProxy.value_or_default())
        {
            captureMetadata.guides = DlssNr::GpuTiming::GuideSource::Game;
            captureMetadata.guideWidth = static_cast<uint32_t>(depthDesc.Width);
            captureMetadata.guideHeight = depthDesc.Height;
            captureMetadata.outputWidth = source.output.outputWidth;
            captureMetadata.outputHeight = source.output.outputHeight;
            captureTiming.emplace(cmdList, DlssNr::GpuTiming::RegionKind::GuideCapture, captureMetadata, true,
                                  timingSettings.Interval);
        }
    }

    // Transitions around copy: game guide to COPY_SOURCE, clone to COPY_DEST, copy mip 0, restore states
    const auto depthArrival = source.depthState;
    const auto motionArrival = source.motionState;

    if (depthArrival != D3D12_RESOURCE_STATE_COPY_SOURCE)
        Barrier(cmdList, depth, depthArrival, D3D12_RESOURCE_STATE_COPY_SOURCE);
    Barrier(cmdList, clone.depth, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);

    const CD3DX12_TEXTURE_COPY_LOCATION dstDepth(clone.depth, 0);
    const CD3DX12_TEXTURE_COPY_LOCATION srcDepth(depth, 0);
    cmdList->CopyTextureRegion(&dstDepth, 0, 0, 0, &srcDepth, nullptr);

    Barrier(cmdList, clone.depth, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    if (depthArrival != D3D12_RESOURCE_STATE_COPY_SOURCE)
        Barrier(cmdList, depth, D3D12_RESOURCE_STATE_COPY_SOURCE, depthArrival);

    if (motionArrival != D3D12_RESOURCE_STATE_COPY_SOURCE)
        Barrier(cmdList, motion, motionArrival, D3D12_RESOURCE_STATE_COPY_SOURCE);
    Barrier(cmdList, clone.motion, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);

    const CD3DX12_TEXTURE_COPY_LOCATION dstMotion(clone.motion, 0);
    const CD3DX12_TEXTURE_COPY_LOCATION srcMotion(motion, 0);
    cmdList->CopyTextureRegion(&dstMotion, 0, 0, 0, &srcMotion, nullptr);

    Barrier(cmdList, clone.motion, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    if (motionArrival != D3D12_RESOURCE_STATE_COPY_SOURCE)
        Barrier(cmdList, motion, D3D12_RESOURCE_STATE_COPY_SOURCE, motionArrival);

    clone.frame = frame;
    clone.frame.DepthState = (int) D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    clone.frame.MotionState = (int) D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    clone.width = static_cast<uint32_t>(depthDesc.Width);
    clone.height = depthDesc.Height;

    ++g_renderSeq; // Count render frame at successful CaptureTemporal (Correction 5b)

    DlssNr::PresentGuideIdentity::Stamp stamp = source.output;
    stamp.device = devId;
    if (growing)
    {
        g_presentGuideRing.ActivateNext();
        growth.Changed(true, now);
    }
    StampPresentGuide(slot, stamp, frame, clone.width, clone.height);
    g_presentGuideRing.CommitRecord(slot, clone.width, clone.height, frame.DepthInverted, NowMs(),
                                    &clone.captureWriteUsage, &clone);
    DlssNr::PresentDepthDx12::Captured(slot, source.depth, frame.DepthInverted,
                                       frame.DepthSubrectBaseX == 0 && frame.DepthSubrectBaseY == 0 &&
                                           frame.RenderSubrectWidth == depthDesc.Width &&
                                           frame.RenderSubrectHeight == depthDesc.Height);
    if (trim && g_presentGuideRing.TryRetireLast(isReadInFlight, isWriteInFlight, ParkGuideTail))
    {
        if (enabled)
            growth.Changed(false, now);
        else
            growth.Begin(false, g_presentGuideRing.ActiveLimit(), now);
    }
    NoteGuideCapture(DlssNr::PresentGuideIdentity::ProducerReason::Recorded, acquire, ResidentGuideBytes(),
                     ParkedGuideBytes());
    if (captureTiming)
    {
        captureMetadata.guideSequence = g_presentGuideRing.GetSlot(slot).sequence;
        captureTiming->SetMetadata(captureMetadata);
        captureTiming->Finish(true);
    }
    g_temporalValid = true;
    return true;
}
} // namespace Dx12Internal

// A D3D12 evaluate's capture: its own depth and motion, in the states [OptiScaler] DepthResourceBarrier and
// MVResourceBarrier say the game leaves them in, and its own output.
namespace Dx12Internal
{
void CaptureTemporal(ID3D12GraphicsCommandList* cmdList, NVSDK_NGX_Parameter* params, const DlssNrFrameInfo& frame)
{
    if (g_nr.failed)
        return;

    GuideCapture source;
    source.depth = GetResource(params, NVSDK_NGX_Parameter_Depth, "DLSSD.Depth");
    source.motion = GetResource(params, NVSDK_NGX_Parameter_MotionVectors, "DLSSD.MotionVectors");

    if (source.depth == nullptr || source.motion == nullptr || cmdList == nullptr)
    {
        NoteCaptureSkipUnlocked(DlssNr::PresentGuideIdentity::ProducerReason::MissingInput);
        return;
    }

    const auto& cfg = *Config::Instance();
    source.depthState = static_cast<D3D12_RESOURCE_STATES>(
        cfg.DepthResourceBarrier.value_or(D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE));
    source.motionState = static_cast<D3D12_RESOURCE_STATES>(
        cfg.MVResourceBarrier.value_or(D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE));

    uint32_t outputWidth = 0;
    uint32_t outputHeight = 0;
    D3D12OutputExtent(params, &outputWidth, &outputHeight);
    source.output = EvaluateOutput(params, nullptr, outputWidth, outputHeight);

    CaptureGuides(cmdList, source, frame);
}
} // namespace Dx12Internal

bool CaptureBridgedGuides(ID3D12GraphicsCommandList* cmdList, ID3D12Resource* depth, ID3D12Resource* motion,
                          D3D12_RESOURCE_STATES state, NVSDK_NGX_Parameter* params, uint32_t outputWidth,
                          uint32_t outputHeight)
{
    if (params == nullptr)
    {
        NoteCaptureSkipUnlocked(DlssNr::PresentGuideIdentity::ProducerReason::MissingInput);
        return false;
    }

    GuideCapture source;
    source.depth = depth;
    source.motion = motion;
    source.depthState = state;
    source.motionState = state;
    source.output = EvaluateOutput(params, nullptr, outputWidth, outputHeight);

    const auto frame = GatherGuideFrame(params);
    PresentReset::Instance().Observe(Config::Instance()->DlssNrEnabled.value_or_default(), frame.Reset);
    return CaptureGuides(cmdList, source, frame);
}

unsigned long long BridgePresentedExtent() { return g_bridgePresentedExtent.load(); }

// The bridge's read of one slot, under g_nrMutex: tracked before it is handed out, or not handed out at all.
namespace Dx12Internal
{
static bool ReadCapturedGuides(size_t slot, ID3D12GraphicsCommandList* cmdList, ID3D12Resource** depth,
                               ID3D12Resource** motion, DlssNrFrameInfo* frame)
{
    if (slot >= DlssNr::PresentGuides::kRingSize)
        return false;

    auto& clone = g_presentGuideClones[slot];
    if (clone.depth == nullptr || clone.motion == nullptr || cmdList == nullptr)
        return false;

    // The read is tracked before it is handed out, or the copy is not handed out: an untracked read could be
    // overwritten by the next capture while the bridge's list still reads it. What Track changed is kept so
    // AbandonCapturedGuides can undo it when the bridge drops its recording without executing it.
    // isReadInFlight decides on presentReadUsage, so the bridge's read goes there too, or every slot it read
    // would look in flight for good and the bridge would lose its guides after four frames.
    const auto savedUsage = clone.readUsage;
    const auto savedPresentUsage = clone.presentReadUsage;
    const bool savedTracked = clone.readTracked;
    clone.presentReadUsage = {};
    if (!DlssNr::Submission::Track(cmdList, clone.readUsage) ||
        !DlssNr::Submission::Track(cmdList, clone.presentReadUsage))
    {
        clone.readUsage = savedUsage;
        clone.presentReadUsage = savedPresentUsage;
        return false;
    }
    clone.readTracked = true;
    g_bridgeRead = { true, slot, cmdList, savedUsage, savedPresentUsage, savedTracked };

    *depth = clone.depth;
    *motion = clone.motion;
    *frame = clone.frame;
    // The owned copies rest in NON_PIXEL_SHADER_RESOURCE, whatever the game's barrier override says.
    frame->DepthState = (int) D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    frame->MotionState = (int) D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    return true;
}
} // namespace Dx12Internal

bool CapturedPresentGuides(ID3D12GraphicsCommandList* cmdList, ID3D12Resource** depth, ID3D12Resource** motion,
                           DlssNrFrameInfo* frame, ID3D12CommandQueue* queue, const void* presenter,
                           unsigned int presentWidth, unsigned int presentHeight, bool* gameGuidesHold)
{
    if (gameGuidesHold != nullptr)
        *gameGuidesHold = false;

    NoteBridgePresentedExtent(presentWidth, presentHeight);

    if (depth == nullptr || motion == nullptr || frame == nullptr)
        return false;

    // The D3D11 host calls from its own present thread; the pointers stay alive past this because a
    // replaced capture is parked, not released.
    std::lock_guard<std::mutex> nrLock(g_nrMutex);

    // One recording, one read: the previous one has executed or been abandoned by now.
    g_bridgeRead = {};

    const auto isEligible = [queue](void* token) -> bool
    {
        if (token == nullptr)
            return false;
        auto& writeUsage = *static_cast<DlssNr::Submission::Usage*>(token);
        if (queue != nullptr && DlssNr::Submission::SubmittedOnlyOn(writeUsage, queue))
            return true;
        return DlssNr::Submission::Completed(writeUsage);
    };

    const size_t pickedSlot = g_presentGuideRing.PickForPresent(isEligible, NowMs());

    // The identity rules over that pick (present-real-guides.md, step 1): the bridge reads the slot they return, the
    // pick or none. A refused slot is not touched, and the host falls back to its zeros or synthesized motion.
    const GuideAsk guides = AskBridgeGuides(cmdList, presenter, presentWidth, presentHeight, pickedSlot);
    const bool read = ReadCapturedGuides(guides.decision.slot, cmdList, depth, motion, frame);

    const bool hold = CountBridgeGuides(guides, pickedSlot,
                                        DlssNr::PresentGuideIdentity::OutcomeOf(guides.decision, read), presenter);
    if (gameGuidesHold != nullptr)
        *gameGuidesHold = hold;

    return read;
}

// The bridge abandoned the recording its captured guides were read in: the read never executes, so the slot's
// read usage goes back to what it was before that Track, or the slot would count as being read for good.
void AbandonCapturedGuides()
{
    std::lock_guard<std::mutex> nrLock(g_nrMutex);
    if (!g_bridgeRead.valid)
        return;
    auto& clone = g_presentGuideClones[g_bridgeRead.slot];
    clone.readUsage = g_bridgeRead.usage;
    clone.presentReadUsage = g_bridgeRead.presentUsage;
    clone.readTracked = g_bridgeRead.tracked;
    if (g_bridgeRead.list != nullptr)
        DlssNr::Submission::Abandon(g_bridgeRead.list);
    g_bridgeRead = {};
}

} // namespace DlssNr

namespace DlssNr::Dx12Internal
{
bool ObserveSlPresentBoundary(IDXGISwapChain3* chain, ID3D12CommandQueue* queue,
                              PresentGuideIdentity::Present& observed)
{
    if (!SlPresent::Enabled())
        return false;
    ID3D12Device* device = nullptr;
    DXGI_SWAP_CHAIN_DESC1 desc {};
    if (queue)
        queue->GetDevice(IID_PPV_ARGS(&device));
    if (chain)
        chain->GetDesc1(&desc);
    observed.device = device;
    observed.swapchain = chain ? PresentGuidePresenter(chain) : nullptr;
    observed.width = desc.Width;
    observed.height = desc.Height;
    observed.nowMs = NowMs();
    observed.enforceLag = true;
    observed.allowStreamline = true;
    {
        std::lock_guard<std::mutex> lock(g_nrMutex);
        g_guideIdentity.tracker.ObservePresent(observed);
        // Pin the exact boundary chain as well as its window; no timer can make a second owner eligible.
        if (slGuides.chain && (slGuides.chain != chain || slGuides.device != device ||
                               slGuides.presenter != observed.swapchain || slGuides.boundaryEpoch >= observed.epoch))
            slGuides.ambiguous = true;
        slGuides.chain = chain;
        slGuides.device = device;
        slGuides.presenter = observed.swapchain;
        slGuides.width = desc.Width;
        slGuides.height = desc.Height;
        slGuides.boundaryEpoch = observed.epoch;
        uint32_t token = 0;
        const bool explicitToken = slMarker.Take(token);
        slGuides.presentToken = token;
        slGuides.tokenMatched = slGuides.frames.Present(token, observed.epoch, explicitToken);
    }
    if (device)
        device->Release();
    return true;
}

bool SlPresentSlotEligible(void* writeToken, bool boundary)
{
    const auto& stamps = g_guideIdentity.tracker.Stamped();
    for (size_t i = 0; i < g_presentGuideRing.ActiveLimit(); ++i)
    {
        if (g_presentGuideRing.GetSlot(i).writeToken != writeToken)
            continue;
        const auto& stamp = stamps[i];
        if (!stamp.streamline)
            return true;
        return boundary && SlPresent::Enabled() && !slGuides.ambiguous && slGuides.tokenMatched &&
               stamp.device == slGuides.device && stamp.swapchain == slGuides.presenter &&
               stamp.slToken == slGuides.presentToken && stamp.presentEpoch + 1 == slGuides.boundaryEpoch &&
               slGuides.boundaryEpoch == g_guideIdentity.tracker.Epoch() &&
               slGuides.frames.Matches(stamp.slToken, stamp.slRevision) && !SlUpscalerCaptured(stamp.presentEpoch);
    }
    return false;
}

GuideAsk AskObservedPresentGuides(const PresentGuideIdentity::Present& observed, ID3D12Device* device,
                                  const void* presenter, unsigned int width, unsigned int height, size_t picked)
{
    GuideAsk ask;
    ask.asked = true;
    ask.present = observed;
    ask.present.lastConsumed = g_guideIdentity.present.LastConsumed();
    if (observed.device != device || observed.swapchain != presenter || observed.width != width ||
        observed.height != height)
    {
        ask.decision.reason = PresentGuideIdentity::Reason::Extent;
        return ask;
    }
    ask.decision = g_guideIdentity.tracker.AtObservedPresent(picked, g_presentGuideRing, ask.present);
    return ask;
}
} // namespace DlssNr::Dx12Internal

namespace DlssNr::SlPresent
{
bool Enabled()
{
    const auto& cfg = *Config::Instance();
    return cfg.DlssNrEnabled.value_or_default() && cfg.DlssNrPresentSlGuides.value_or_default() &&
           cfg.DlssNrHookMethod.value_or_default() == 2;
}
void MarkerStart(uint32_t token)
{
    if (Enabled())
        slMarker.Start(token);
}
void MarkerEnd() { slMarker.End(); }

void Constants(const sl::Constants& values, uint32_t token, uint32_t viewport)
{
    if (!Enabled())
        return;
    const auto boolean = [](sl::Boolean value) { return value == sl::Boolean::eTrue || value == sl::Boolean::eFalse; };
    const auto provided = [](float value) { return std::isfinite(value) && value != sl::INVALID_FLOAT; };
    const bool valid = boolean(values.depthInverted) && boolean(values.motionVectorsJittered) &&
                       values.cameraMotionIncluded == sl::Boolean::eTrue &&
                       values.motionVectors3D == sl::Boolean::eFalse &&
                       values.orthographicProjection == sl::Boolean::eFalse && provided(values.mvecScale.x) &&
                       provided(values.mvecScale.y) && values.mvecScale.x != 0 && values.mvecScale.y != 0 &&
                       provided(values.jitterOffset.x) && provided(values.jitterOffset.y);
    std::lock_guard<std::mutex> lock(g_nrMutex);
    if (!slGuides.frames.Constants(token, viewport, valid))
        return;
    DlssNrFrameInfo frame {};
    frame.GameGuides = true;
    frame.DepthInverted = values.depthInverted == sl::Boolean::eTrue;
    frame.MotionVectorsJittered = values.motionVectorsJittered == sl::Boolean::eTrue;
    frame.MvScaleX = values.mvecScale.x;
    frame.MvScaleY = values.mvecScale.y;
    frame.JitterOffsetX = values.jitterOffset.x;
    frame.JitterOffsetY = values.jitterOffset.y;
    slGuides.constants[token % Frames::Capacity] = frame;
}

void Tags(uint32_t token, uint32_t viewport, const sl::ResourceTag* tags, uint32_t count, void* commandList,
          bool hasToken, bool d3d12)
{
    if (!Enabled() || !d3d12 || !tags)
        return;
    const sl::ResourceTag* depth = nullptr;
    const sl::ResourceTag* motion = nullptr;
    bool duplicate = false;
    for (uint32_t i = 0; i < count; ++i)
    {
        if (tags[i].type == sl::kBufferTypeDepth)
        {
            duplicate |= depth != nullptr;
            depth = &tags[i];
        }
        if (tags[i].type == sl::kBufferTypeMotionVectors)
        {
            duplicate |= motion != nullptr;
            motion = &tags[i];
        }
        // HUD-less tags do not alter this pair. Unknown same-frame guard = no HUD-less use, including H3.
    }
    if (!depth && !motion)
        return;
    GuideCapture source;
    DlssNrFrameInfo frame {};
    {
        std::lock_guard<std::mutex> lock(g_nrMutex);
        if (!hasToken)
        {
            slGuides.frames.Tokenless();
            return;
        }
        const auto revision = slGuides.frames.Tags(token, viewport, depth && motion && !duplicate);
        if (!revision || !slGuides.chain || slGuides.ambiguous)
            return;
        source.output.streamline = true;
        source.output.slToken = token;
        source.output.slRevision = revision;
        source.output.outputWidth = slGuides.width;
        source.output.outputHeight = slGuides.height;
        frame = slGuides.constants[token % Frames::Capacity];
    }
    const auto validTag = [](const sl::ResourceTag* tag)
    {
        // OnlyValidNow states/resources describe this exact call. Future-lifetime declarations do not prove
        // the state is already usable here; no raw pointer or partial pair is retained until Evaluate/Present.
        if (!tag || tag->next || tag->lifecycle != sl::ResourceLifecycle::eOnlyValidNow || !tag->resource ||
            tag->resource->next || tag->resource->type != sl::ResourceType::eTex2d || !tag->resource->native ||
            tag->resource->state == UINT_MAX || tag->extent.left || tag->extent.top)
            return false;
        const uint32_t state = tag->resource->state;
        constexpr uint32_t read =
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        return state == D3D12_RESOURCE_STATE_COMMON || state == D3D12_RESOURCE_STATE_COPY_SOURCE ||
               state == D3D12_RESOURCE_STATE_DEPTH_WRITE || state == D3D12_RESOURCE_STATE_DEPTH_READ ||
               (state != 0 && (state & ~read) == 0);
    };
    auto* list = static_cast<ID3D12GraphicsCommandList*>(commandList);
    if (!validTag(depth) || !validTag(motion) || !CopyRecording(list))
        return;
    source.depth = static_cast<ID3D12Resource*>(depth->resource->native);
    source.motion = static_cast<ID3D12Resource*>(motion->resource->native);
    const auto dd = source.depth->GetDesc();
    const auto md = source.motion->GetDesc();
    const auto full = [](const sl::ResourceTag* tag, const D3D12_RESOURCE_DESC& desc)
    {
        return (tag->extent.width == 0 && tag->extent.height == 0) ||
               (tag->extent.width == desc.Width && tag->extent.height == desc.Height);
    };
    if (!full(depth, dd) || !full(motion, md) || dd.MipLevels != 1 || md.MipLevels != 1 ||
        (dd.Format != DXGI_FORMAT_R32_FLOAT && dd.Format != DXGI_FORMAT_R32_TYPELESS &&
         dd.Format != DXGI_FORMAT_D32_FLOAT) ||
        (md.Format != DXGI_FORMAT_R16G16_FLOAT && md.Format != DXGI_FORMAT_R32G32_FLOAT) ||
        !((md.Width == dd.Width && md.Height == dd.Height) ||
          (md.Width == source.output.outputWidth && md.Height == source.output.outputHeight)))
        return;
    source.depthState = static_cast<D3D12_RESOURCE_STATES>(depth->resource->state);
    source.motionState = static_cast<D3D12_RESOURCE_STATES>(motion->resource->state);
    frame.RenderSubrectWidth = static_cast<uint32_t>(dd.Width);
    frame.RenderSubrectHeight = dd.Height;
    frame.DisplayWidth = source.output.outputWidth;
    frame.DisplayHeight = source.output.outputHeight;
    frame.MotionVectorsLowResolution = md.Width == dd.Width && md.Height == dd.Height;
    frame.MvScaleX *= static_cast<float>(md.Width);
    frame.MvScaleY *= static_cast<float>(md.Height);
    if (!std::isfinite(frame.MvScaleX) || !std::isfinite(frame.MvScaleY))
        return;
    CaptureGuides(list, source, frame);
}
} // namespace DlssNr::SlPresent
