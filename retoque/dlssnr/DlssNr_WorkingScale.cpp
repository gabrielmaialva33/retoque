#include "pch.h"

#include "DlssNr_DriverGate.h"
#include "DlssNr_WorkingScale.h"

#include <Config.h>
#include <Logger.h>
#include <State.h>
#include <misc/IdentifyGpu.h>
#include "../gpu/NrHardware.h"
#include "../gpu/NvidiaArchitectureGpu.h"

#include <atomic>
#include <mutex>
#include <optional>

static_assert(DlssNr::kArchTuring == NV_GPU_ARCHITECTURE_TU100);
static_assert(Retoque::NrHardware::kNvidia == VendorId::Nvidia);
static_assert(Retoque::NrHardware::kTuring == NV_GPU_ARCHITECTURE_TU100);
static_assert(Retoque::NrHardware::kTu116 == NV_GPU_ARCH_IMPLEMENTATION_TU116);
static_assert(Retoque::NrHardware::kTu117 == NV_GPU_ARCH_IMPLEMENTATION_TU117);
static_assert(DlssNr::kArchAmpere == NV_GPU_ARCHITECTURE_GA100);
static_assert(DlssNr::AutoWorkingScaleFor(NV_GPU_ARCHITECTURE_TU100) == 0.5f);
static_assert(DlssNr::AutoWorkingScaleFor(NV_GPU_ARCHITECTURE_GA100) == 0.5f);
static_assert(DlssNr::AutoWorkingScaleFor(0x180) == 1.0f); // GH100, not in this NVAPI header
static_assert(DlssNr::AutoWorkingScaleFor(NV_GPU_ARCHITECTURE_AD100) == 1.0f);
static_assert(DlssNr::AutoWorkingScaleFor(NV_GPU_ARCHITECTURE_GB200) == 1.0f);
static_assert(DlssNr::AutoWorkingScaleFor(0) == 1.0f);

namespace DlssNr
{

namespace
{

std::atomic<float> g_auto { 1.0f };
std::atomic<const char*> g_refusal { nullptr };

RenderAdapter Resolve(uint32_t vendor, uint32_t device, std::string_view name, const GpuInformation* gpu,
                      uint32_t driver)
{
    // Implementation IDs are scoped to the reported architecture, not the corrected cost tier.
    const uint32_t reported = gpu ? gpu->nvidiaArchInfo.architecture_id : 0;
    const uint32_t implementation = gpu ? gpu->nvidiaArchInfo.implementation_id : 0;
    const char* why = Retoque::NrHardware::Refusal(vendor, name, reported, implementation);
    if (gpu && gpu->softwareAdapter)
        why = "a software adapter cannot run Neural Rendering";
    // The first evaluate can race startup publication. Never compare Linux driver numbers to Windows'.
    if (!why && DriverGate::Blocks(DriverGate::Resolve(true, State::Instance().isRunningOnLinux, driver)))
        why = DriverGate::kTooOldReason;
    if (why)
    {
        LOG_WARN("DLSS-NR: render adapter {} ({:04X}:{:04X}) declined: {}", name, vendor, device, why);
        return { 1.0f, why };
    }

    // A bounded name/PCI hint can reduce cost when NVAPI is missing. It cannot grant a capability.
    const uint32_t arch = gpu ? Retoque::NvidiaArchitecture::ForGpu(*gpu) : 0;
    const uint32_t hint = Retoque::NvidiaArchitecture::AdapterHint(device, name);
    const float scale = AutoWorkingScaleFor(hint ? hint : arch);
    const auto& cfg = *Config::Instance();
    LOG_INFO("DLSS-NR: WorkingScale=auto is {:.2f} on {} ({:04X}:{:04X}, architecture {:#x}{}); WorkingScale={}, "
             "RRWorkingScale={}",
             scale, name, vendor, device, arch, hint && hint != arch ? ", cost hint only" : "",
             cfg.DlssNrWorkingScale.has_value() ? "explicit" : "auto",
             cfg.DlssNrRRWorkingScale.has_value() ? "explicit" : "auto");
    return { scale, nullptr };
}

} // namespace

RenderAdapter ResolveAdapter(const LUID& luid)
{
    static std::mutex mutex;
    static std::optional<LUID> last;
    static RenderAdapter adapter;
    {
        std::lock_guard lock(mutex);
        if (last && IsEqualLUID(*last, luid))
            return adapter;
    }

    // Enumeration can call into a graphics hook. Do not hold our cache lock across it.
    const auto gpus = IdentifyGpu::getAllGpus();
    if (gpus.empty())
        return { 1.0f, "waiting for render adapter detection" };
    std::lock_guard lock(mutex);
    if (last && IsEqualLUID(*last, luid))
        return adapter;
    const bool haveLuid = !IsEqualLUID(luid, {});
    const GpuInformation* match = nullptr;
    for (const auto& gpu : gpus)
    {
        if (haveLuid && IsEqualLUID(gpu.luid, luid))
        {
            match = &gpu;
            break;
        }
    }

    // DXVK and vkd3d-proton may disagree on the LUID. One NVIDIA among several GPUs is still ambiguous.
    if (!match && haveLuid && State::Instance().isRunningOnLinux)
    {
        for (const auto& gpu : gpus)
        {
            if (gpu.softwareAdapter)
                continue;
            if (match || gpu.vendorId != VendorId::Nvidia)
            {
                match = nullptr;
                break;
            }
            match = &gpu;
        }
        if (match)
            LOG_INFO("DLSS-NR: Wine/Proton LUID {:X}:{:X} not found; checking the only hardware adapter: {}",
                     static_cast<uint32_t>(luid.HighPart), luid.LowPart, match->name);
    }
    if (match)
        adapter = Resolve(match->vendorId, match->deviceId, match->name, match,
                          DriverGate::NvidiaDriver(gpus, VendorId::Nvidia).value_or(0));
    else
    {
        adapter = { 1.0f, "the render adapter LUID was not found; cannot verify NVIDIA RTX hardware" };
        LOG_WARN("DLSS-NR: render adapter {:X}:{:X} declined: {}", static_cast<uint32_t>(luid.HighPart), luid.LowPart,
                 adapter.refusal);
    }
    last = luid;
    return adapter;
}

RenderAdapter ResolveAdapter(uint32_t vendorId, uint32_t deviceId, std::string_view name)
{
    if (vendorId != VendorId::Nvidia)
        return Resolve(vendorId, deviceId, name, nullptr, 0);

    const auto gpus = IdentifyGpu::getAllGpus();
    const GpuInformation* match = nullptr;
    for (const auto& gpu : gpus)
    {
        if (gpu.vendorId != vendorId || gpu.deviceId != deviceId || !deviceId)
            continue;
        if (match)
        {
            // Two identical models share a PCI ID. Only the Vulkan properties are unambiguous.
            match = nullptr;
            break;
        }
        match = &gpu;
    }
    return Resolve(vendorId, deviceId, name, match, DriverGate::NvidiaDriver(gpus, VendorId::Nvidia).value_or(0));
}

const char* RenderAdapter::Activate() const
{
    g_auto = automatic;
    g_refusal = refusal;
    return DriverGate::Refuses() ? DriverGate::Reason() : refusal;
}

const char* AdapterRefusal() { return g_refusal; }

float AutoWorkingScale() { return g_auto; }

float WorkingScale(float automatic)
{
    const auto& configured = Config::Instance()->DlssNrWorkingScale;
    return configured.has_value() ? configured.value() : automatic;
}

float RRWorkingScale(float automatic)
{
    const auto& configured = Config::Instance()->DlssNrRRWorkingScale;
    return configured.has_value() ? configured.value() : automatic;
}

} // namespace DlssNr
