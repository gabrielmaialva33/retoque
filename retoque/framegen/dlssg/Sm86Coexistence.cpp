#include "pch.h"
#include "Sm86Coexistence.h"

#include <Config.h>
#include <NVNGX_Parameter.h>
#include <proxies/KernelBase_Proxy.h>
#include <proxies/Nvngx_Proxy.h>
#include <upscalers/nvngx/Nvngx_RR.h>

namespace Retoque::Sm86
{
// The proxy can answer NVAPI before sm86_backend.dll loads, under several different proxy filenames.
bool IsProxy(HMODULE module)
{
    return module && KernelBaseProxy::GetProcAddress_()(module, "DlssgProxy_Name") != nullptr &&
           KernelBaseProxy::GetProcAddress_()(module, "DlssgProxy_Role") != nullptr;
}

bool BackendLoaded() { return KernelBaseProxy::GetModuleHandleW_()(L"sm86_backend.dll") != nullptr; }

std::optional<NVSDK_NGX_Result> TryCreateNativeRR(ID3D12GraphicsCommandList* cmdList, NVSDK_NGX_Parameter* params,
                                                  NVSDK_NGX_Handle** out)
{
    const auto& cfg = *Config::Instance();
    // The proxy may start long after our DLL search. An INI beside the exe does not mean the mod is running.
    if (!cfg.DLSSDSm86Passthrough.value_or_default() || !cfg.DLSSEnabled.value_or_default() || !BackendLoaded())
        return std::nullopt;

    // Keep the wrapper when a different provider was picked or FG needs its upscaler inputs.
    if (cfg.CustomRRUpscaler.has_value() || Nvngx_RR::Backend(API::DX12) != Upscaler::DLSSD ||
        State::Instance().activeFgInput == FGInput::Upscaler || !Nvngx_RR::NativeAvailable())
        return std::nullopt;

    // Only borrow the game's initialized NGX session. Its native handle already routes evaluate and release.
    const auto create = NVNGXProxy::D3D12_CreateFeature();
    if (!params || !create || !NVNGXProxy::D3D12_EvaluateFeature() || !NVNGXProxy::D3D12_ReleaseFeature())
        return std::nullopt;

    // A game can Reset a native table and lose the tag. OptiScaler tables preserve theirs across Reset.
    uint32_t allocation = NGX_AllocTypes::Unknown;
    params->Get(NGX_AllocTypes::AllocKey.data(), &allocation);
    if (allocation == NGX_AllocTypes::InternDynamic || allocation == NGX_AllocTypes::InternPersistent)
        return std::nullopt;

    // Leave the game's flags, resource callbacks and output alone. Out is output-only even on a failed create.
    *out = nullptr;
    const auto result = create(NVNGXProxy::NgxCommandList(cmdList), NVSDK_NGX_Feature_RayReconstruction, params, out);
    if (result != NVSDK_NGX_Result_Success || !*out)
    {
        *out = nullptr;
        LOG_ERROR("sm86: native RR CreateFeature returned 0x{:X} without a usable handle", (uint32_t) result);
        return result == NVSDK_NGX_Result_Success ? NVSDK_NGX_Result_Fail : result;
    }

    LOG_INFO("sm86: D3D12 Ray Reconstruction (feature 13) using native NGX passthrough, HandleId: {}", (*out)->Id);
    return result;
}
} // namespace Retoque::Sm86
