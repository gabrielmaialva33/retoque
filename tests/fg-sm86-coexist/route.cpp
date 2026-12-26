#include "pch.h"
#include <nvsdk_ngx_defs.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string_view>
#include <unordered_map>

using HMODULE = void*;
enum API
{
    DX12
};
enum class Upscaler
{
    DLSSD,
    FSR21
};
enum class FGInput
{
    NoFG,
    NvngxFG,
    Upscaler
};
struct Bool
{
    bool value = true;
    bool value_or_default() const { return value; }
};
struct Config
{
    Bool DLSSDSm86Passthrough, DLSSEnabled, DlssNrEnabled;
    std::optional<std::string> CustomRRUpscaler;
    bool BelowAdaUnlockAtStart() const { return false; }
    static Config* Instance()
    {
        static Config cfg;
        return &cfg;
    }
};
struct State
{
    API api = DX12;
    FGInput activeFgInput = FGInput::NoFG;
    int interpolationCount = 0;
    void SetDlssgDetectedInterpolationCount(int count) { interpolationCount = count; }
    struct Rate
    {
        void Present(int) const {}
    } gameFrameRate;
    static State& Instance()
    {
        static State state;
        return state;
    }
};
struct Nvngx_RR
{
    static inline Upscaler backend = Upscaler::DLSSD;
    static inline bool available = true;
    static Upscaler Backend(API) { return backend; }
    static bool NativeAvailable() { return available; }
};
struct KernelBaseProxy
{
    static inline bool loaded = false, hasRole = true;
    static inline int proxy;
    static auto GetModuleHandleW_()
    {
        return [](std::wstring_view name) -> HMODULE
        { return loaded && name == L"sm86_backend.dll" ? &loaded : nullptr; };
    }
    static auto GetProcAddress_()
    {
        return [](HMODULE module, std::string_view name) -> void*
        {
            if (module == &proxy && (name == "DlssgProxy_Name" || (name == "DlssgProxy_Role" && hasRole)))
                return &proxy;
            return nullptr;
        };
    }
};
// The QueryInterface branch only stores/returns pointer identities, never invokes the functions.
int NvAPI_GPU_GetArchInfo = 1, hkNvAPI_GPU_GetArchInfo;
int* o_NvAPI_GPU_GetArchInfo = nullptr;
#define GET_ID(name) name
struct Util
{
    // Production runs it on a bigger stack when the caller's is small
    template <typename F> static auto RunWithStackHeadroom(F&& fn) { return fn(); }
    static HMODULE GetCallerModule(void* provider) { return provider; }
    static int MillisecondsNow() { return 0; }
};

struct ID3D12GraphicsCommandList
{
} gameList, ngxList;
struct NVSDK_NGX_Parameter
{
    unsigned allocation = 1;
    void Get(std::string_view name, unsigned* value)
    {
        if (name == "OptiScaler.ParamAllocType")
            *value = allocation;
    }
    void Get(std::string_view name, int* value)
    {
        if (name == "DLSSG.MultiFrameCount")
            *value = 3;
    }
    NVSDK_NGX_Result Get(std::string_view, float*) { return NVSDK_NGX_Result_Fail; }
} gameParams, fgParams, srParams;
NVSDK_NGX_Handle nativeHandle { 1 }, fgHandle { 1 }, wrappedHandle { 1000001 };
constexpr unsigned DLSS_MOD_ID_OFFSET = 1000000;
unsigned attempts = 0, wrapped = 0, remembered = 0, afterRR = 0, afterSR = 0;
int D3D12Device, callback;
struct MfgUnlock
{
    static bool BelowAdaHeld() { return false; }
    static void RefuseBelowAda(const char*, uint32_t) { Check(false, "unexpected MFG refusal"); }
    static void NoteBelowAdaEvaluate(uint32_t, bool) { Check(false, "unexpected MFG evaluation"); }
};
struct ReflexHooks
{
    static inline int count = 0;
    static void setDlssgFrameCount(int n) { count = n; }
};
struct NVNGXProxy
{
    static inline bool ready = true, missingHandle = false;
    static inline auto status = NVSDK_NGX_Result_Success;
    static bool InitDx12(int) { return ready; }
    static ID3D12GraphicsCommandList* NgxCommandList(ID3D12GraphicsCommandList* list)
    {
        return list == &gameList ? &ngxList : nullptr;
    }
    static NVSDK_NGX_Result Native(ID3D12GraphicsCommandList* list, NVSDK_NGX_Feature id, NVSDK_NGX_Parameter* params,
                                   NVSDK_NGX_Handle** out)
    {
        ++attempts;
        if (id == NVSDK_NGX_Feature_FrameGeneration)
        {
            Check(list == &ngxList && params == &fgParams, "FG keeps its own parameters");
            *out = &fgHandle;
            return status;
        }
        Check(list == &ngxList && params == &gameParams && id == NVSDK_NGX_Feature_RayReconstruction,
              "native NGX receives the session list and the game's original RR table");
        if (status == NVSDK_NGX_Result_Success && !missingHandle)
            *out = &nativeHandle;
        return status;
    }
    static auto D3D12_CreateFeature() { return ready ? &Native : nullptr; }
    static NVSDK_NGX_Result Evaluate(ID3D12GraphicsCommandList* list, const NVSDK_NGX_Handle* handle,
                                     NVSDK_NGX_Parameter* params, int* progress)
    {
        Check(list == &ngxList && progress == &callback &&
                  ((handle == &nativeHandle && params == &gameParams) || (handle == &fgHandle && params == &fgParams)),
              "native evaluate keeps each handle, parameters and callback together");
        return status;
    }
    static auto D3D12_EvaluateFeature() { return ready ? &Evaluate : nullptr; }
    static NVSDK_NGX_Result Release(NVSDK_NGX_Handle* handle)
    {
        Check(handle == &nativeHandle || handle == &fgHandle, "NGX receives its original handle on release");
        return status;
    }
    static auto D3D12_ReleaseFeature() { return ready ? &Release : nullptr; }
};
namespace DlssNr::RenderGeometry
{
enum class Api
{
    D3D12
};
struct Creation
{
    NVSDK_NGX_Parameter* params = nullptr;
};
Creation ReadCreation(NVSDK_NGX_Parameter* params) { return { params }; }
unsigned Key(Api, unsigned id) { return id; }
unsigned Remember(unsigned key, Creation creation, bool native)
{
    Check(native == (key == nativeHandle.Id), "only native RR requests independent geometry");
    remembered = creation.params ? key : 0;
    return remembered;
}
void Forget(unsigned key)
{
    if (key == remembered)
        remembered = 0;
}
} // namespace DlssNr::RenderGeometry

namespace DlssNr
{
struct SlBoundaryProbe
{
    static void NoteDlssgEvaluate(ID3D12GraphicsCommandList*, NVSDK_NGX_Parameter* params)
    {
        Check(params == &fgParams, "only FG enters the DLSS-G telemetry path");
    }
};
struct ScopedPreUpscale
{
    ScopedPreUpscale(ID3D12GraphicsCommandList*, NVSDK_NGX_Parameter* params, bool allow)
    {
        Check((params == &gameParams && !allow) || (params == &srParams && allow),
              "only RR gets a disabled pre-upscale scope");
    }
    bool Declined() const { return false; }
};
void EvaluateAfterUpscale(ID3D12GraphicsCommandList*, NVSDK_NGX_Parameter* params, void*, bool, bool rr)
{
    Check((params == &gameParams && rr) || (params == &srParams && !rr),
          "only RR and SR reach NR with the right feature tag");
    if (rr)
        ++afterRR;
    else
        ++afterSR;
}
} // namespace DlssNr

struct IFeature_Dx12
{
    static inline bool DeferMenuRender = false;
    static void RenderDeferredMenu(ID3D12GraphicsCommandList*) {}
};
NVSDK_NGX_Result TryEvaluateOptiFeature(ID3D12GraphicsCommandList*, const NVSDK_NGX_Handle* handle,
                                        NVSDK_NGX_Parameter* params, int* progress)
{
    Check(handle == &wrappedHandle && params == &srParams && progress == &callback, "SR uses the upscaler");
    return NVSDK_NGX_Result_Success;
}

NVSDK_NGX_Result Wrapped(ID3D12GraphicsCommandList*, NVSDK_NGX_Feature, NVSDK_NGX_Parameter*, NVSDK_NGX_Handle** out,
                         const Config&)
{
    ++wrapped;
    *out = &wrappedHandle;
    return NVSDK_NGX_Result_Success;
}
#define LOG_INFO(...) ((void) 0)
#define LOG_ERROR(...) ((void) 0)
#define LOG_WARN(...) ((void) 0)
#define LOG_DEBUG(...) ((void) 0)
#include "route.inc"

int main()
{
    auto& cfg = *Config::Instance();
    auto* proxy = &KernelBaseProxy::proxy;
    Check(ResolveArch(&NvAPI_GPU_GetArchInfo) == &hkNvAPI_GPU_GetArchInfo, "ordinary NVAPI retains its wrapper");
    KernelBaseProxy::hasRole = false;
    Check(ResolveArch(proxy) == &hkNvAPI_GPU_GetArchInfo, "a single export is not a proxy");
    KernelBaseProxy::hasRole = true;
    cfg.DLSSDSm86Passthrough.value = false;
    Check(ResolveArch(proxy) == &hkNvAPI_GPU_GetArchInfo, "opt-out retains the architecture wrapper");
    cfg.DLSSDSm86Passthrough.value = true;
    Check(ResolveArch(proxy) == proxy, "the proxy sees the original architecture caller");

    constexpr auto rr = NVSDK_NGX_Feature_RayReconstruction;
    auto oldRoute = [](NVSDK_NGX_Feature feature)
    {
        NVSDK_NGX_Handle* out = nullptr;
        const auto before = attempts;
        return Create(&gameList, feature, &gameParams, &out) == NVSDK_NGX_Result_Success && out == &wrappedHandle &&
               attempts == before;
    };
    Check(oldRoute(rr), "a leftover INI alone is not a running mod");
    KernelBaseProxy::loaded = true;
    Check(oldRoute(NVSDK_NGX_Feature_SuperSampling), "SR still goes through the upscaler");
    cfg.DLSSDSm86Passthrough.value = false;
    Check(oldRoute(rr), "explicit false restores the wrapper");
    cfg.DLSSDSm86Passthrough.value = true;
    cfg.CustomRRUpscaler = "custom";
    Check(oldRoute(rr), "custom RR selection");
    cfg.CustomRRUpscaler.reset();
    Nvngx_RR::backend = Upscaler::FSR21;
    Check(oldRoute(rr), "regular upscaler or fallback");
    Nvngx_RR::backend = Upscaler::DLSSD;
    Nvngx_RR::available = false;
    Check(oldRoute(rr), "no native provider");
    Nvngx_RR::available = true;
    cfg.DLSSEnabled.value = false;
    Check(oldRoute(rr), "DLSS disabled");
    cfg.DLSSEnabled.value = true;
    NVNGXProxy::ready = false;
    Check(oldRoute(rr), "no initialized NGX session");
    NVNGXProxy::ready = true;
    State::Instance().activeFgInput = FGInput::Upscaler;
    Check(oldRoute(rr), "OptiFG still gets its requested upscaler inputs");
    State::Instance().activeFgInput = FGInput::NoFG;
    gameParams.allocation = NGX_AllocTypes::InternDynamic;
    Check(oldRoute(rr), "internal parameter table");
    gameParams.allocation = NGX_AllocTypes::InternPersistent;
    Check(oldRoute(rr), "persistent internal parameter table");

    gameParams.allocation = NGX_AllocTypes::NVDynamic;
    constexpr auto fgFeature = NVSDK_NGX_Feature_FrameGeneration;
    NVSDK_NGX_Handle* fg = nullptr;
    NVSDK_NGX_Handle* sr = nullptr;
    Check(Create(&gameList, NVSDK_NGX_Feature_SuperSampling, &srParams, &sr) == NVSDK_NGX_Result_Success &&
              sr == &wrappedHandle && Evaluate(sr, &srParams) == NVSDK_NGX_Result_Success && afterSR == 1,
          "plain SR reaches NR before FG");
    Check(Create(&gameList, fgFeature, &fgParams, &fg) == NVSDK_NGX_Result_Success && fg == &fgHandle &&
              Evaluate(fg, &fgParams) == NVSDK_NGX_Result_Success && afterSR == 1 && afterRR == 0 &&
              Evaluate(sr, &srParams) == NVSDK_NGX_Result_Success && afterSR == 2,
          "plain SR keeps reaching NR while sm86 FG is on");
    Check(Release(fg) == NVSDK_NGX_Result_Success && remembered == sr->Id &&
              Evaluate(sr, &srParams) == NVSDK_NGX_Result_Success && afterSR == 3,
          "plain SR keeps its geometry and NR after FG release");

    NVSDK_NGX_Handle* out = &wrappedHandle;
    HandleToFeature.clear();
    const auto previous = wrapped;
    NVNGXProxy::status = NVSDK_NGX_Result_FAIL_PlatformError;
    Check(Create(&gameList, rr, &gameParams, &out) == NVSDK_NGX_Result_FAIL_PlatformError && !out &&
              HandleToFeature.empty() && previous == wrapped,
          "no stale handle or second create on failure");
    NVNGXProxy::status = NVSDK_NGX_Result_Success;
    NVNGXProxy::missingHandle = true;
    out = &wrappedHandle;
    Check(Create(&gameList, rr, &gameParams, &out) != NVSDK_NGX_Result_Success && !out && HandleToFeature.empty(),
          "success without a handle is not published");
    NVNGXProxy::missingHandle = false;
    Check(Create(&gameList, rr, &gameParams, &out) == NVSDK_NGX_Result_Success && out == &nativeHandle &&
              remembered == nativeHandle.Id && previous == wrapped &&
              Evaluate(out, &gameParams) == NVSDK_NGX_Result_Success && afterRR == 1,
          "active sm86 uses the native RR handle with geometry and feature tag intact");

    Check(Create(&gameList, fgFeature, &fgParams, &fg) == NVSDK_NGX_Result_Success && fg == &fgHandle &&
              fg->Id == out->Id,
          "the FG snippet can issue the same numeric ID as RR");
    Check(Evaluate(fg, &fgParams) == NVSDK_NGX_Result_Success && afterRR == 1, "FG never invokes NR");
    Check(Evaluate(out, &gameParams) == NVSDK_NGX_Result_Success && afterRR == 2,
          "FG creation cannot silence NR on a live RR handle with the same ID");
    Check(Release(fg) == NVSDK_NGX_Result_Success && remembered == nativeHandle.Id, "FG release preserves RR geometry");
    for (int frame = 2; frame <= 6; ++frame)
    {
        Check(Evaluate(out, &gameParams) == NVSDK_NGX_Result_Success && afterRR == unsigned(frame + 1),
              "NR continues after FG release");
        const int expected = frame < 6 ? 3 : 0;
        Check(State::Instance().interpolationCount == expected && ReflexHooks::count == expected,
              "the FG count expires six base frames after the last FG evaluate");
    }
    KernelBaseProxy::loaded = false;
    NVNGXProxy::status = NVSDK_NGX_Result_FAIL_PlatformError;
    Check(Release(out) == NVSDK_NGX_Result_FAIL_PlatformError && remembered == nativeHandle.Id,
          "failed release retains the live RR geometry");
    NVNGXProxy::status = NVSDK_NGX_Result_Success;
    Check(Evaluate(out, &gameParams) == NVSDK_NGX_Result_Success && afterRR == 8, "failed release retains the RR tag");
    Check(Release(out) == NVSDK_NGX_Result_Success && !remembered && HandleToFeature.empty(),
          "release uses the handle, not a second loader probe");
    KernelBaseProxy::loaded = true;
    afterRR = afterSR = 0;
    Check(Create(&gameList, fgFeature, &fgParams, &fg) == NVSDK_NGX_Result_Success &&
              Create(&gameList, rr, &gameParams, &out) == NVSDK_NGX_Result_Success &&
              Evaluate(fg, &fgParams) == NVSDK_NGX_Result_Success && afterRR == 0 && afterSR == 0 &&
              Evaluate(out, &gameParams) == NVSDK_NGX_Result_Success && afterRR == 1,
          "creating RR second does not send FG through NR");
    Check(Release(out) == NVSDK_NGX_Result_Success && !remembered &&
              Evaluate(fg, &fgParams) == NVSDK_NGX_Result_Success && afterRR == 1 && afterSR == 0 &&
              Release(fg) == NVSDK_NGX_Result_Success && HandleToFeature.empty(),
          "RR release does not drop a live FG tag");
    Check(oldRoute(NVSDK_NGX_Feature_SuperSampling), "back to SR after RR");
    gameParams.allocation = NGX_AllocTypes::Unknown;
    cfg.DlssNrEnabled.value = false;
    Check(Create(&gameList, rr, &gameParams, &out) == NVSDK_NGX_Result_Success && out == &nativeHandle &&
              remembered == 0,
          "RR still passes through after a native table Reset with NR off");
    return failures != 0;
}
