#include "pch.h"
#include <nvsdk_ngx_defs.h>
#include <cstdint>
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
    static HMODULE GetCallerModule(void* provider) { return provider; }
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
} gameParams;
NVSDK_NGX_Handle nativeHandle { 7 }, wrappedHandle { 1000001 };
constexpr unsigned DLSS_MOD_ID_OFFSET = 1000000;
std::unordered_map<unsigned, NVSDK_NGX_Feature> HandleToFeature;
unsigned attempts = 0, wrapped = 0, remembered = 0;
struct NVNGXProxy
{
    static inline bool ready = true, missingHandle = false;
    static inline auto status = NVSDK_NGX_Result_Success;
    static ID3D12GraphicsCommandList* NgxCommandList(ID3D12GraphicsCommandList* list)
    {
        return list == &gameList ? &ngxList : nullptr;
    }
    static NVSDK_NGX_Result Native(ID3D12GraphicsCommandList* list, NVSDK_NGX_Feature id, NVSDK_NGX_Parameter* params,
                                   NVSDK_NGX_Handle** out)
    {
        ++attempts;
        Check(list == &ngxList && params == &gameParams && id == NVSDK_NGX_Feature_RayReconstruction,
              "native NGX receives the session list and the game's original RR table");
        if (status == NVSDK_NGX_Result_Success && !missingHandle)
            *out = &nativeHandle;
        return status;
    }
    static auto D3D12_CreateFeature() { return ready ? &Native : nullptr; }
    static auto D3D12_EvaluateFeature() { return ready ? &Native : nullptr; }
    static NVSDK_NGX_Result Release(NVSDK_NGX_Handle* handle)
    {
        Check(handle == &nativeHandle, "NGX receives its original handle on release");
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
void Remember(unsigned key, Creation creation) { remembered = creation.params == &gameParams ? key : 0; }
} // namespace DlssNr::RenderGeometry

NVSDK_NGX_Result Wrapped(ID3D12GraphicsCommandList*, NVSDK_NGX_Feature, NVSDK_NGX_Parameter*, NVSDK_NGX_Handle** out,
                         const Config&)
{
    ++wrapped;
    *out = &wrappedHandle;
    return NVSDK_NGX_Result_Success;
}
#define LOG_INFO(...) ((void) 0)
#define LOG_ERROR(...) ((void) 0)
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
              HandleToFeature[nativeHandle.Id] == rr && remembered == nativeHandle.Id && previous == wrapped,
          "active sm86 uses the native RR handle with geometry and feature tag intact");
    KernelBaseProxy::loaded = false;
    Check(Release(&nativeHandle) == NVSDK_NGX_Result_Success && HandleToFeature.empty(),
          "release uses the handle, not a second loader probe");
    KernelBaseProxy::loaded = true;
    Check(oldRoute(NVSDK_NGX_Feature_SuperSampling), "back to SR after RR");
    gameParams.allocation = NGX_AllocTypes::Unknown;
    cfg.DlssNrEnabled.value = false;
    Check(Create(&gameList, rr, &gameParams, &out) == NVSDK_NGX_Result_Success && out == &nativeHandle &&
              remembered == 0,
          "RR still passes through after a native table Reset with NR off");
    return failures != 0;
}
