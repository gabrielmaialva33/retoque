#pragma once
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <limits>
#include "retoque/dlssnr/DlssNr_Exposure.h"
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include "retoque/dlssnr/DlssNr_PreUpscale.h"
#include "retoque/dlssnr/DlssNr_Coverage.h"
#include "retoque/dlssnr/DlssNr_Chain.h"
#include "retoque/dlssnr/DlssNr_PresentBoundary.h"
#include "retoque/dlssnr/DlssNr_PresentReset.h"
#include "retoque/dlssnr/DlssNr_DeviceMatch.h"
#include "retoque/dlssnr/DlssNr_MultiView.h"
#define FMT_HEADER_ONLY
#include "external/spdlog/include/spdlog/fmt/bundled/format.h"

// Strict host simulation of the boundary around the real ScopedPreUpscale implementation.
// Vulkan/D3D12/NGX execution is intentionally not simulated as a performance or GPU-safety claim.
inline std::vector<std::string> infoLogs;
#define LOG_INFO(...) infoLogs.push_back(fmt::format(__VA_ARGS__))
inline std::vector<std::string> warnLogs;
#define LOG_WARN(...) warnLogs.push_back(fmt::format(__VA_ARGS__))
#define LOG_DEBUG(...) ((void) 0)
#define FAILED(x) ((x) < 0)
#define SUCCEEDED(x) ((x) >= 0)
#define IID_PPV_ARGS(x) (x)
using HRESULT = int;
using D3D12_RESOURCE_STATES = int;
using DXGI_FORMAT = int;
constexpr int NVSDK_NGX_Result_Success = 1;
constexpr int D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE = 1;
constexpr int D3D12_RESOURCE_STATE_UNORDERED_ACCESS = 2;
constexpr int D3D12_RESOURCE_STATE_RENDER_TARGET = 4;
constexpr int D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE = 8;
constexpr int D3D12_RESOURCE_STATE_COPY_SOURCE = 16;
constexpr int D3D12_RESOURCE_STATE_COPY_DEST = 32;
constexpr int D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS = 1;
constexpr int D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET = 2;
constexpr int D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE = 4;
constexpr int D3D12_RESOURCE_DIMENSION_TEXTURE2D = 2;
constexpr int D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION = 16384;
constexpr int D3D12_HEAP_TYPE_DEFAULT = 0, D3D12_HEAP_FLAG_NONE = 0, D3D12_TEXTURE_LAYOUT_UNKNOWN = 0;
constexpr int D3D12_FEATURE_FORMAT_SUPPORT = 0;
constexpr int D3D12_FORMAT_SUPPORT1_SHADER_LOAD = 1, D3D12_FORMAT_SUPPORT1_RENDER_TARGET = 2;
constexpr int D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE = 1;
constexpr int DXGI_FORMAT_R8G8B8A8_UNORM_SRGB = 10, DXGI_FORMAT_B8G8R8A8_UNORM_SRGB = 11;
constexpr int DXGI_FORMAT_B8G8R8X8_UNORM_SRGB = 12;
constexpr int DXGI_FORMAT_R32_TYPELESS = 200;
constexpr int DXGI_FORMAT_R32_FLOAT = 201;
constexpr int DXGI_FORMAT_R32G32_TYPELESS = 202;
constexpr int DXGI_FORMAT_R32G32_FLOAT = 203;
constexpr int DXGI_FORMAT_R16G16_TYPELESS = 204;
constexpr int DXGI_FORMAT_R16G16_FLOAT = 205;
constexpr int DXGI_FORMAT_R32G32B32A32_TYPELESS = 206;
constexpr int DXGI_FORMAT_R32G32B32A32_FLOAT = 207;
constexpr int DXGI_FORMAT_R16G16B16A16_TYPELESS = 208;
constexpr int DXGI_FORMAT_R16G16B16A16_FLOAT = 209;
constexpr int DXGI_FORMAT_R16_FLOAT = 210;
constexpr int DXGI_FORMAT_R8_UNORM = 211;
constexpr int DXGI_FORMAT_R16_UNORM = 212;
constexpr int DXGI_FORMAT_R8G8_UNORM = 213;
constexpr int DXGI_FORMAT_R16G16_UNORM = 214;
constexpr int DXGI_FORMAT_R8G8B8A8_UNORM = 215;
constexpr int DXGI_FORMAT_R16G16B16A16_UNORM = 216;
constexpr auto NVSDK_NGX_Parameter_Color = "Color";
constexpr auto NVSDK_NGX_Parameter_Depth = "Depth";
constexpr auto NVSDK_NGX_Parameter_MotionVectors = "Motion";
constexpr auto NVSDK_NGX_Parameter_Output = "Output";
constexpr auto NVSDK_NGX_Parameter_DLSS_Render_Subrect_Dimensions_Width = "Width";
constexpr auto NVSDK_NGX_Parameter_DLSS_Render_Subrect_Dimensions_Height = "Height";
constexpr auto NVSDK_NGX_Parameter_DLSS_Input_Color_Subrect_Base_X = "X";
constexpr auto NVSDK_NGX_Parameter_DLSS_Input_Color_Subrect_Base_Y = "Y";
constexpr auto NVSDK_NGX_Parameter_Width = "NVSDK_Width";
constexpr auto NVSDK_NGX_Parameter_Height = "NVSDK_Height";
constexpr auto NVSDK_NGX_Parameter_Reset = "Reset";
constexpr auto NVSDK_NGX_Parameter_OutWidth = "OutWidth";
constexpr auto NVSDK_NGX_Parameter_OutHeight = "OutHeight";
constexpr auto NVSDK_NGX_Parameter_DLSS_Feature_Create_Flags = "Flags";
constexpr unsigned NVSDK_NGX_DLSS_Feature_Flags_MVLowRes = 1;
struct D3D12_RESOURCE_DESC
{
    int Dimension = 2;
    uint64_t Width = 1280;
    unsigned Height = 720, DepthOrArraySize = 1, MipLevels = 1;
    DXGI_FORMAT Format = 1;
    struct
    {
        unsigned Count = 1, Quality = 0;
    } SampleDesc;
    int Layout = 0, Flags = 0;
};
struct D3D12_HEAP_PROPERTIES
{
    int Type;
};
struct D3D12_FEATURE_DATA_FORMAT_SUPPORT
{
    int Format;
    int Support1 = 0, Support2 = 0;
};
struct ID3D12Device;
struct ID3D12DeviceChild
{
    virtual int GetDevice(ID3D12Device**) = 0;
    virtual ~ID3D12DeviceChild() = default;
};
struct ID3D12Resource : ID3D12DeviceChild
{
    D3D12_RESOURCE_DESC desc;
    ID3D12Device* device;
    int state = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    ID3D12Resource(D3D12_RESOURCE_DESC d = {}, ID3D12Device* owner = nullptr,
                   int initialState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)
        : desc(d), device(owner), state(initialState)
    {
    }
    D3D12_RESOURCE_DESC GetDesc() { return desc; }
    int GetDevice(ID3D12Device** out) override
    {
        *out = device;
        return device ? 0 : -1;
    }
};
struct LUID
{
    unsigned long LowPart = 0;
    long HighPart = 0;
};
inline unsigned long nextFakeAdapter = 0x1000;
// Every fake device is on an adapter of its own unless a test says otherwise. A wrapper (ReShade's proxy) shares the
// adapter of the device it wraps, and what it creates reports that device, as ReShade's unwrapped resources do.
struct ID3D12Device
{
    LUID luid { ++nextFakeAdapter, 0 };
    ID3D12Device* wraps = nullptr;
    LUID GetAdapterLuid() { return luid; }
    bool allocationFails = false, formatSupported = true;
    unsigned allocations = 0;
    // Of those, the ones asked for outside ScopedInternalResourceCreation (the production class; run.py puts it ahead
    // of this file): the creation hooks hand such a surface to the exposure scan as if the game had made it.
    unsigned unscopedAllocations = 0;
    std::vector<std::unique_ptr<ID3D12Resource>> owned;
    void AddRef() {}
    void Release() {}
    int CheckFeatureSupport(int, D3D12_FEATURE_DATA_FORMAT_SUPPORT* s, size_t)
    {
        s->Support1 = formatSupported ? 3 : 0;
        s->Support2 = formatSupported ? 1 : 0;
        return 0;
    }
    int CreateCommittedResource(D3D12_HEAP_PROPERTIES*, int, D3D12_RESOURCE_DESC* desc, int state, void*,
                                ID3D12Resource** out)
    {
        ++allocations;
        unscopedAllocations += !ScopedInternalResourceCreation::Active();
        if (allocationFails)
        {
            *out = nullptr;
            return -1;
        }
        owned.push_back(std::make_unique<ID3D12Resource>(ID3D12Resource { *desc, wraps ? wraps : this, state }));
        *out = owned.back().get();
        return 0;
    }
};
struct ID3D12GraphicsCommandList : ID3D12DeviceChild
{
    ID3D12Device* device = nullptr;
    int GetDevice(ID3D12Device** out) override
    {
        *out = device;
        return device ? 0 : -1;
    }
    unsigned barriers = 0;
    void CopyResource(ID3D12Resource* dst, ID3D12Resource* src)
    {
        assert(dst->state == 32 && src->state == 16);
        assert(dst->desc.Width == src->desc.Width && dst->desc.Height == src->desc.Height);
    }
};
// Format/plane policy is extracted and tested with CreateGuideClone in nr-guide-copy-contract.
// This boundary harness supplies its existing small format vocabulary and checks state restoration.
bool GuideCopyCompatible(ID3D12Device*, const D3D12_RESOURCE_DESC& a, const D3D12_RESOURCE_DESC& b)
{
    return a.Dimension == b.Dimension && a.Width == b.Width && a.Height == b.Height &&
           a.DepthOrArraySize == b.DepthOrArraySize && a.MipLevels == b.MipLevels &&
           a.SampleDesc.Count == b.SampleDesc.Count && a.SampleDesc.Quality == b.SampleDesc.Quality;
}
struct ID3D12CommandQueue
{
};
void Barrier(ID3D12GraphicsCommandList* cmd, ID3D12Resource* r, int from, int to)
{
    if (from == to)
        return;
    assert(r->state == from && "barrier did not match tracked resource state");
    if (to == D3D12_RESOURCE_STATE_RENDER_TARGET)
        assert(r->desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
    r->state = to;
    ++cmd->barriers;
}
bool IsTypeless(int format) { return format == 99; }
int TypedGuideFormat(int) { return 1; }
// The real DlssNr_Dx12_LeanBarriers.h under the default config (LeanBarriers off) records each
// transition through Barrier(); the batching logic itself is tests/nr-lean-barriers' subject.
namespace DlssNr::Dx12Internal
{
struct BarrierBatch
{
    ID3D12GraphicsCommandList* cmd;
    explicit BarrierBatch(ID3D12GraphicsCommandList* cmdList, bool) : cmd(cmdList) {}
    void Transition(ID3D12Resource* res, int from, int to) { Barrier(cmd, res, from, to); }
    void Flush() {}
};
} // namespace DlssNr::Dx12Internal
ID3D12Resource* CreateGuideClone(ID3D12Device* device, ID3D12Resource* source)
{
    if (device->allocationFails)
        return nullptr;
    auto desc = source->desc;
    desc.Format = 1;
    device->owned.push_back(std::make_unique<ID3D12Resource>(ID3D12Resource { desc, device, 32 }));
    return device->owned.back().get();
}

struct NVSDK_NGX_Parameter
{
    std::unordered_map<std::string, ID3D12Resource*> typed;
    std::unordered_map<std::string, void*> untyped;
    std::unordered_map<std::string, unsigned> numbers;
    unsigned sets = 0, gets = 0;
    int Get(const char* k, ID3D12Resource** out)
    {
        ++gets;
        if (!typed.count(k))
            return 0;
        *out = typed[k];
        return 1;
    }
    int Get(const char* k, void** out)
    {
        ++gets;
        if (!untyped.count(k))
            return 0;
        *out = untyped[k];
        return 1;
    }
    int Get(const char* k, unsigned* out)
    {
        ++gets;
        if (!numbers.count(k))
            return 0;
        *out = numbers[k];
        return 1;
    }
    void Set(const char* k, ID3D12Resource* r)
    {
        ++sets;
        typed[k] = r;
    }
    void Set(const char* k, void* r)
    {
        ++sets;
        untyped[k] = r;
    }
};
#include "retoque/dlssnr/DlssNr_RenderSize.h"
#include "retoque/dlssnr/DlssNr_RenderGeometry.h"
#include "retoque/dlssnr/DlssNr_PictureGate.h"
template <typename T> struct Option : std::optional<T>
{
    T value_or_default() const { return this->value_or(T {}); }
    Option& operator=(T v)
    {
        this->emplace(v);
        return *this;
    }
};
struct Config
{
    Option<float> DlssNrWorkingScale, DlssNrRRWorkingScale;
    Option<bool> DlssNrEnabled, DlssNrHoldFrame, DlssNrUseProxy, DlssNrApplyAfterRR, DlssNrLeanBarriers;
    Option<unsigned> DlssNrStage, DlssNrRRPasses;
    Option<uint32_t> DlssNrHookMethod;
    Option<int> ColorResourceBarrier, DepthResourceBarrier, MVResourceBarrier, ExposureResourceBarrier;
    DlssNrPassSnapshot GetDlssNrPassSnapshot() const { return {}; }
    static Config* Instance()
    {
        static Config cfg;
        return &cfg;
    }
};
struct DlssNrFrameInfo
{
    int OutputState = -1;
    void* ExposureTexture = nullptr;
    bool AfterRayReconstruction = false;
    unsigned DisplayWidth = 0, DisplayHeight = 0;
    bool MotionVectorsLowResolution = false;
    bool AfterUpscaleRecording = false;
};
// The log-only present depth observer's scope (DlssNr_PresentDepthDx12.h): an entry point holds it so the observer
// does not take what the pass records on the game's list for the game's own work. The observer never runs in a host
// test, so the fake only counts the scopes open on this thread, which is what the production class counts while the
// observer is installed.
namespace DlssNr::PresentDepthDx12
{
struct InternalScope
{
    static inline unsigned open = 0;
    InternalScope() { ++open; }
    ~InternalScope() { --open; }
    InternalScope(const InternalScope&) = delete;
    InternalScope& operator=(const InternalScope&) = delete;
};
} // namespace DlssNr::PresentDepthDx12
struct DlssNr_Dx12
{
    static inline bool writes = true;
    static inline bool modelCalled = true;
    static inline int modelResult = 1;
    static inline unsigned calls = 0;
    static inline unsigned observerScopes = 0; // the observer's scopes open when the pass was last asked to record
    static inline DlssNrFrameInfo lastFrame;
    static inline ID3D12Device* createdOn = nullptr;
    DlssNr_Dx12(const char*, ID3D12Device* device) { createdOn = device; }
    bool Dispatch(ID3D12GraphicsCommandList*, ID3D12Resource* color, ID3D12Resource* depth, ID3D12Resource* motion,
                  ID3D12Resource* output, const DlssNrFrameInfo& frame, ID3D12CommandQueue*,
                  DlssNr::Detail::CoverageSample* coverage = nullptr, DlssNr::Chain::RecordingLease* = nullptr)
    {
        ++calls;
        observerScopes = DlssNr::PresentDepthDx12::InternalScope::open;
        lastFrame = frame;
        if (coverage && modelCalled)
            coverage->ModelResult(modelResult, 1280, 720);
        if (color != output)
        {
            assert(color->state == 1 && depth->state == 1 && motion->state == 1 && output->state == 2);
            if (frame.ExposureTexture)
                assert(static_cast<ID3D12Resource*>(frame.ExposureTexture)->state == 1);
        }
        return writes;
    }
};
struct PreUpscaleState
{
    ID3D12Resource* scratch = nullptr;
    unsigned width = 0, height = 0;
    int format = 0;
} g_pre;
std::mutex g_preMutex, g_nrMutex;
DlssNr::Detail::StableExtent g_preExtent;
ID3D12Device* g_preDevice = nullptr;
bool g_preAllocationFailed = false;
bool trackingAccepted = true;
unsigned trackingCalls = 0;
std::atomic<const char*> g_chainStatus { "test submission tracking refused" };
DlssNr::Chain::RecordingGate g_recordings;
bool trackingOptIn = false;
unsigned clockAdvances = 0; // chain-in-flight.md: every NR entry moves the renderer's clock
void AdvanceNrClock() { ++clockAdvances; }
bool WantsTrackedRecording(const DlssNrPassSnapshot&) { return trackingOptIn; }
bool TrackNrRecording(ID3D12GraphicsCommandList*, const DlssNrPassSnapshot&, DlssNr::Chain::RecordingLease*)
{
    ++trackingCalls;
    return trackingAccepted;
}
std::atomic<const char*> g_preStatus { "" };
std::shared_ptr<DlssNr_Dx12> g_compose;
void ParkNrResource(ID3D12Resource*& r) { r = nullptr; } // Device fixture owns retired resources.
void ReportSkipOnce(const char*) {}
// The game's own Streamline NR (DlssNr_SlNativeNr.h): never running here; tests/nr-sl-native-nr covers it.
static const char* GameNrStandDown() { return nullptr; }
ID3D12Resource* GetResource(NVSDK_NGX_Parameter* p, const char* name, const char*)
{
    ID3D12Resource* r = nullptr;
    p->Get(name, &r);
    return r;
}
using ApiUpscalerInput = int;
const char* ApiUpscalerInputName(int) { return "test"; }
struct State
{
    int currentInputApiName = 0;
    uint64_t frameCount = 100;
    static State& Instance()
    {
        static State s;
        return s;
    }
};
namespace DlssNr
{
inline const char* adapterRefusal = nullptr;
struct FakeAdapter
{
    const char* Activate() const { return adapterRefusal; }
};
inline FakeAdapter ResolveAdapter(LUID) { return {}; }

void EvaluateAfterUpscale(ID3D12GraphicsCommandList* cmdList, NVSDK_NGX_Parameter* params,
                          ID3D12CommandQueue* timingQueue = nullptr, bool preUpscaleDeclined = false,
                          bool isRayReconstruction = false);

DlssNrFrameInfo GatherFrame(NVSDK_NGX_Parameter* p)
{
    DlssNrFrameInfo f;
    p->Get("Exposure", &f.ExposureTexture);
    const auto display = DlssNr::GetDisplaySize(p);
    f.DisplayWidth = display.width;
    f.DisplayHeight = display.height;
    unsigned flags = 0;
    p->Get("Flags", &flags);
    f.MotionVectorsLowResolution = (flags & NVSDK_NGX_DLSS_Feature_Flags_MVLowRes) != 0;
    return f;
}

struct TemporalFakeState
{
    bool valid = false;
};
inline TemporalFakeState g_temporal;
inline std::atomic<bool> g_temporalValid { false };
inline bool presentHookLive = false;
inline bool PresentHookLive() { return presentHookLive; }
inline void CaptureTemporal(ID3D12GraphicsCommandList*, NVSDK_NGX_Parameter*, const DlssNrFrameInfo&) {}
// The production BoundaryInputs also reads State for the game's own DLSS-G. This harness has no frame generation, so
// the route sees only the hook method, and the real decision header (DlssNr_PresentBoundary.h) decides.
inline ::DlssNr::PresentBoundary::Inputs BoundaryInputs(uint32_t hookMethod, bool fgHook)
{
    ::DlssNr::PresentBoundary::Inputs in;
    in.hookMethod = hookMethod;
    in.fgHook = fgHook;
    return in;
}
inline std::atomic<bool> g_sourceIsPresent { false };
// The upscaled route's own render count and last outcome (DlssNr_Dx12.cpp keeps them beside
// g_presentFlip); the status line reads them, this harness only needs them to exist.
inline unsigned long long g_upscaleRenders = 0;
inline std::atomic<bool> g_upscaleApplied { false };
inline std::atomic<const char*> g_upscaleReason { nullptr };
// Every recorded pass counts here, and the status window reads the delta rather than the last flag.
inline std::atomic<unsigned long long> g_passesRecorded { 0 };
// Set by every entry point that finds NR switched off; the next Dispatch turns it into a model reset.
inline std::atomic<bool> g_resetOnReturn { false };
struct NrFakeState
{
    bool reset = false;
};
inline NrFakeState g_nr;
// DlssNr_WorkingScale.cpp resolves auto for the GPU the pass runs on. There is no GPU here, so auto is
// 1.0, which is what it resolves to on Ada and on anything unidentified.
inline float WorkingScale()
{
    const auto& scale = Config::Instance()->DlssNrWorkingScale;
    return scale.has_value() ? *scale : 1.0f;
}
inline float RRWorkingScale()
{
    const auto& scale = Config::Instance()->DlssNrRRWorkingScale;
    return scale.has_value() ? *scale : 1.0f;
}
} // namespace DlssNr

namespace DlssNr::GpuTiming
{
inline void SetEnabled(bool) {}
} // namespace DlssNr::GpuTiming
// The session guard's Windows layer (DlssNr_Session.cpp) is not part of this harness.
namespace DlssNr
{
inline void SessionGuardOff() {}
inline void SessionGuardEvaluated() {}
// [DlssNr] ReleaseWhenOff's off-frame tick (Dx12Internal in production); a no-op here — the rule runs pure in
// tests/nr-memory-release, and its call sites' placement is source-guarded there.
inline void TickNrReleaseWhenOff() {}
} // namespace DlssNr
// The replay recorder is never asked for here: Poll is the idle relaxed load and the frame is never described.
namespace DlssNr::ReplayRecorder
{
inline int polls = 0;
inline void Poll() { ++polls; }
inline bool Wanted() { return false; }
} // namespace DlssNr::ReplayRecorder
template <class... Args> inline void RecordReplayFrame(Args&&...) { std::abort(); }
