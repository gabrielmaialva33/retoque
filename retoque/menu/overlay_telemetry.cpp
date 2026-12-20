#include "pch.h"

#include "overlay_telemetry.h"
#include "overlay_sensor_parsers.h"

#include <Logger.h>
#include <State.h>
#include <Util.h>
#include <misc/IdentifyGpu.h>
#include <nvapi/NvApiTypes.h>
#include <proxies/KernelBase_Proxy.h>
#include <proxies/Ntdll_Proxy.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// The FPS overlay's GPU and CPU rows (overlay_telemetry.h). Ported from janblade's OptiScaler-F5-DLSSNR-Multipass
// (GPL-3.0), commits d8bf9f97..54021f5a and the review fixes 5e5a3bab / 7ca98389 / 16e1d964; that work took the readers
// from dacampsss's PR #368 (Optiscaler-Venom telemetry). Everything here runs on one worker thread; the render thread
// only copies the last results.

namespace OverlayTelemetry
{
namespace detail
{
using GpuTarget = SensorTarget<GpuInformation>;

inline GpuTarget ActiveGpuInfo(State& state)
{
    static thread_local void* lastD3D12 = nullptr;
    static thread_local void* lastD3D11 = nullptr;
    static thread_local GpuTarget cachedInfo {};
    static thread_local bool hasCached = false;

    // State can retain D3D devices after an API switch. A Vulkan logical handle alone is not a LUID.
    auto* d3d12 = state.api == API::Vulkan ? nullptr : state.currentD3D12Device;
    auto* d3d11 = state.api == API::Vulkan ? nullptr : state.currentD3D11Device;
    if (hasCached && d3d12 == lastD3D12 && d3d11 == lastD3D11)
        return cachedInfo;

    lastD3D12 = d3d12;
    lastD3D11 = d3d11;

    LUID luid {};
    if (d3d12)
        luid = d3d12->GetAdapterLuid();
    else if (d3d11)
    {
        IDXGIDevice* dxgiDevice = nullptr;
        IDXGIAdapter* adapter = nullptr;
        DXGI_ADAPTER_DESC desc {};

        if (d3d11->QueryInterface(IID_PPV_ARGS(&dxgiDevice)) == S_OK && dxgiDevice->GetAdapter(&adapter) == S_OK &&
            adapter->GetDesc(&desc) == S_OK)
            luid = desc.AdapterLuid;

        if (adapter != nullptr)
            adapter->Release();

        if (dxgiDevice != nullptr)
            dxgiDevice->Release();
    }

    const auto gpus = IdentifyGpu::getAllGpus();
    cachedInfo = SelectSensorTarget(gpus, d3d12 || d3d11, [luid](const GpuInformation& gpu)
                                    { return !IsEqualLUID(luid, {}) && IsEqualLUID(gpu.luid, luid); });
    hasCached = !gpus.empty();
    if (hasCached && cachedInfo.gpu.vendorId == VendorId::Invalid)
        LOG_INFO("FPS overlay: no unambiguous render adapter; GPU sensors hidden");
    return cachedInfo;
}

// Logs the first time a source gives a value, so a log says where the overlay's numbers come from
inline void LogSource(const char* what, const char* source)
{
    static std::mutex mutex;
    static std::vector<std::string> logged;

    std::string entry = std::string(what) + " from " + source;
    std::lock_guard lock(mutex);

    if (std::find(logged.begin(), logged.end(), entry) != logged.end())
        return;

    logged.push_back(entry);
    LOG_INFO("FPS overlay: {}", entry);
}

// AMD Display Library (atiadlxx.dll in System32)
namespace Adl
{
constexpr int ADL_OK = 0;
constexpr int ADL_MAX_PATH = 256;
constexpr int ADL_PMLOG_MAX_SENSORS = 256;

// ADL PMLog sensor IDs
constexpr int SENSOR_TEMP_EDGE = 8;
constexpr int SENSOR_ASIC_POWER = 23;
constexpr int SENSOR_TEMP_HOTSPOT = 27;
constexpr int SENSOR_GFX_POWER = 30;
constexpr int SENSOR_TEMP_SOC = 29; // ADL_PMLOG_TEMPERATURE_SOC (31 is GFX_CURRENT)
constexpr int SENSOR_TEMP_CPU = 32;
constexpr int SENSOR_SSPAIRED_ASICPOWER = 46;
constexpr int SENSOR_BOARD_POWER = 73;

struct AdapterInfo
{
    int iSize;
    int iAdapterIndex;
    char strUDID[ADL_MAX_PATH];
    int iBusNumber;
    int iDeviceNumber;
    int iFunctionNumber;
    int iVendorID;
    char strAdapterName[ADL_MAX_PATH];
    char strDisplayName[ADL_MAX_PATH];
    int iPresent;
    int iExist;
    char strDriverPath[ADL_MAX_PATH];
    char strDriverPathExt[ADL_MAX_PATH];
    char strPNPString[ADL_MAX_PATH];
    int iOSDisplayIndex;
};

struct ADLPMLogSensor
{
    int supported;
    int value;
};

struct ADLPMLogDataOutput
{
    int size;
    ADLPMLogSensor sensors[ADL_PMLOG_MAX_SENSORS];
};

using MallocCallback = void*(__stdcall*) (int);
using PFN_ADL2_Main_Control_Create = int(__cdecl*)(MallocCallback, int, void**);
using PFN_ADL2_Main_Control_Destroy = int(__cdecl*)(void*);
using PFN_ADL2_Adapter_NumberOfAdapters_Get = int(__cdecl*)(void*, int*);
using PFN_ADL2_Adapter_AdapterInfo_Get = int(__cdecl*)(void*, AdapterInfo*, int);
using PFN_ADL2_New_QueryPMLogData_Get = int(__cdecl*)(void*, int, ADLPMLogDataOutput*);

inline void* __stdcall AdlMalloc(int size) { return std::malloc(static_cast<size_t>(size)); }

struct State
{
    bool initialized = false;
    HMODULE module = nullptr;
    void* context = nullptr;
    int adapterIndex = -1;
    uint32_t matchedDeviceId = 0;
    PFN_ADL2_Adapter_NumberOfAdapters_Get getNumAdapters = nullptr;
    PFN_ADL2_Adapter_AdapterInfo_Get getAdapterInfo = nullptr;
    PFN_ADL2_New_QueryPMLogData_Get getPmLog = nullptr;
    ADLPMLogDataOutput lastPmLog {};
    uint64_t lastQueryTick = 0;
};

inline State& Get()
{
    static State s;
    return s;
}

inline bool PollPmLog(uint32_t targetDeviceId, ADLPMLogDataOutput& outLog)
{
    if (!targetDeviceId)
        return false;
    auto& s = Get();
    const uint64_t nowTick = GetTickCount64();

    if (s.matchedDeviceId == targetDeviceId && nowTick - s.lastQueryTick < 250 && s.lastPmLog.size != 0)
    {
        outLog = s.lastPmLog;
        return true;
    }

    if (!s.initialized)
    {
        s.initialized = true;
        s.module = KernelBaseProxy::GetModuleHandleW_()(L"atiadlxx.dll");
        if (s.module == nullptr)
            s.module = NtdllProxy::LoadLibraryExW_Ldr(L"atiadlxx.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);

        if (s.module != nullptr)
        {
            auto create = reinterpret_cast<PFN_ADL2_Main_Control_Create>(
                KernelBaseProxy::GetProcAddress_()(s.module, "ADL2_Main_Control_Create"));
            s.getNumAdapters = reinterpret_cast<PFN_ADL2_Adapter_NumberOfAdapters_Get>(
                KernelBaseProxy::GetProcAddress_()(s.module, "ADL2_Adapter_NumberOfAdapters_Get"));
            s.getAdapterInfo = reinterpret_cast<PFN_ADL2_Adapter_AdapterInfo_Get>(
                KernelBaseProxy::GetProcAddress_()(s.module, "ADL2_Adapter_AdapterInfo_Get"));
            s.getPmLog = reinterpret_cast<PFN_ADL2_New_QueryPMLogData_Get>(
                KernelBaseProxy::GetProcAddress_()(s.module, "ADL2_New_QueryPMLogData_Get"));

            if (create == nullptr || s.getPmLog == nullptr || create(AdlMalloc, 1, &s.context) != ADL_OK)
                s.context = nullptr;
        }
    }

    if (s.context == nullptr || s.getPmLog == nullptr)
        return false;

    if (s.adapterIndex < 0 || s.matchedDeviceId != targetDeviceId)
    {
        s.adapterIndex = -1;
        s.matchedDeviceId = targetDeviceId;
        s.lastPmLog = {};

        int numAdapters = 0;
        if (s.getNumAdapters != nullptr && s.getAdapterInfo != nullptr &&
            s.getNumAdapters(s.context, &numAdapters) == ADL_OK && numAdapters > 0 && numAdapters <= 64)
        {
            std::vector<AdapterInfo> infos(static_cast<size_t>(numAdapters));
            if (s.getAdapterInfo(s.context, infos.data(), static_cast<int>(infos.size() * sizeof(AdapterInfo))) ==
                ADL_OK)
            {
                char devTag[16] {};
                std::snprintf(devTag, sizeof(devTag), "DEV_%04X", targetDeviceId & 0xFFFF);

                for (const auto& info : infos)
                {
                    if (!Parsers::Contains(info.strPNPString, devTag) && !Parsers::Contains(info.strUDID, devTag))
                        continue;
                    ADLPMLogDataOutput testLog {};
                    testLog.size = sizeof(testLog);
                    if (s.getPmLog(s.context, info.iAdapterIndex, &testLog) == ADL_OK)
                    {
                        s.adapterIndex = info.iAdapterIndex;
                        break;
                    }
                }
            }
        }
    }
    if (s.adapterIndex < 0)
        return false;

    ADLPMLogDataOutput pmLog {};
    pmLog.size = sizeof(pmLog);
    if (s.getPmLog(s.context, s.adapterIndex, &pmLog) != ADL_OK)
        return false;

    s.lastPmLog = pmLog;
    s.lastQueryTick = nowTick;
    outLog = pmLog;
    return true;
}

inline std::optional<int> ReadSensor(const ADLPMLogDataOutput& log, int id)
{
    if (id >= 0 && id < ADL_PMLOG_MAX_SENSORS && log.sensors[id].supported != 0)
        return log.sensors[id].value;

    return std::nullopt;
}
} // namespace Adl

// NVIDIA Management Library (nvml.dll in System32) + NVAPI (nvapi64.dll in System32)
namespace Nvidia
{
using nvmlDevice_t = void*;
using PFN_nvmlInit_v2 = int(__cdecl*)();
using PFN_nvmlDeviceGetCount_v2 = int(__cdecl*)(unsigned int*);
using PFN_nvmlDeviceGetHandleByIndex_v2 = int(__cdecl*)(unsigned int, nvmlDevice_t*);
using PFN_nvmlDeviceGetTemperature = int(__cdecl*)(nvmlDevice_t, int, unsigned int*);
using PFN_nvmlDeviceGetPowerUsage = int(__cdecl*)(nvmlDevice_t, unsigned int*);

struct nvmlUtilization_t
{
    unsigned int gpu; // Percent of the time a kernel ran
    unsigned int memory;
};

using PFN_nvmlDeviceGetUtilizationRates = int(__cdecl*)(nvmlDevice_t, nvmlUtilization_t*);

// NvAPI_GPU_GetDynamicPstatesInfoEx: the usage of the graphics, frame buffer, video and bus domains
struct NvDynamicPstatesInfo
{
    NvU32 version;
    NvU32 flags; // Bit 0: dynamic P-states on
    struct
    {
        NvU32 isPresent : 1;
        NvU32 percentage;
    } utilization[8];
};

using PFN_NvAPI_GPU_GetDynamicPstatesInfoEx = NvAPI_Status(__cdecl*)(NvPhysicalGpuHandle, NvDynamicPstatesInfo*);

// NvAPI_GPU_ThermalGetSensors, not in the public NVAPI: the GPU's sensors in 1/256 C, the hot spot is the second.
// On RTX 50 (Blackwell) channel 1 is the edge temperature, so the hot spot must be skipped.
struct NvThermalSensors
{
    NvU32 version;
    NvU32 mask; // The sensors asked for
    NvS32 reserved[8];
    NvS32 temperatures[32];
};

using PFN_NvAPI_GPU_ThermalGetSensors = NvAPI_Status(__cdecl*)(NvPhysicalGpuHandle, NvThermalSensors*);
constexpr NvU32 NvThermalSensorsVersion = sizeof(NvThermalSensors) | (2u << 16);
constexpr int NvHotspotSensor = 1;

struct State
{
    bool initialized = false;
    nvmlDevice_t nvmlDevice = nullptr;
    PFN_nvmlDeviceGetTemperature getTemp = nullptr;
    PFN_nvmlDeviceGetPowerUsage getPower = nullptr;
    PFN_nvmlDeviceGetUtilizationRates getUtilization = nullptr;

    NvPhysicalGpuHandle nvapiGpu = nullptr;
    decltype(&NvAPI_GPU_GetThermalSettings) getThermal = nullptr;
    decltype(&NvAPI_GPU_GetArchInfo) getArchInfo = nullptr;
    PFN_NvAPI_GPU_ThermalGetSensors getThermalSensors = nullptr;
    PFN_NvAPI_GPU_GetDynamicPstatesInfoEx getPstates = nullptr;
    NvU32 thermalSensorMask = 0; // The sensors the GPU has, found on the first query
    bool isBlackwell = false;    // Blackwell removed the hot spot from the private sensor channel
};

inline void Query(const GpuTarget& target, GpuMetrics& out)
{
    const auto& gpuInfo = target.gpu;
    static std::map<Util::Luid, State> devices;
    auto& s = devices[{ gpuInfo.luid.LowPart, gpuInfo.luid.HighPart }];

    if (!s.initialized)
    {
        s.initialized = true;

        // GB207 reports edge temperature on this channel even when NVAPI lacks an architecture ID.
        s.isBlackwell =
            gpuInfo.nvidiaArchInfo.architecture_id == NV_GPU_ARCHITECTURE_GB200 || gpuInfo.deviceId == 0x2D83;

        HMODULE nvml = KernelBaseProxy::GetModuleHandleW_()(L"nvml.dll");
        if (nvml == nullptr)
            nvml = NtdllProxy::LoadLibraryExW_Ldr(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);

        if (nvml != nullptr && target.onlyVendor)
        {
            auto init = reinterpret_cast<PFN_nvmlInit_v2>(KernelBaseProxy::GetProcAddress_()(nvml, "nvmlInit_v2"));
            auto getCount = reinterpret_cast<PFN_nvmlDeviceGetCount_v2>(
                KernelBaseProxy::GetProcAddress_()(nvml, "nvmlDeviceGetCount_v2"));
            auto getHandle = reinterpret_cast<PFN_nvmlDeviceGetHandleByIndex_v2>(
                KernelBaseProxy::GetProcAddress_()(nvml, "nvmlDeviceGetHandleByIndex_v2"));
            s.getTemp = reinterpret_cast<PFN_nvmlDeviceGetTemperature>(
                KernelBaseProxy::GetProcAddress_()(nvml, "nvmlDeviceGetTemperature"));
            s.getPower = reinterpret_cast<PFN_nvmlDeviceGetPowerUsage>(
                KernelBaseProxy::GetProcAddress_()(nvml, "nvmlDeviceGetPowerUsage"));
            s.getUtilization = reinterpret_cast<PFN_nvmlDeviceGetUtilizationRates>(
                KernelBaseProxy::GetProcAddress_()(nvml, "nvmlDeviceGetUtilizationRates"));

            // NVML indices do not identify DXGI adapters. Index zero is safe only for a single NVIDIA GPU.
            unsigned int count = 0;
            nvmlDevice_t handle = nullptr;
            if (init && getCount && getHandle && init() == 0 && getCount(&count) == 0 && count == 1 &&
                getHandle(0, &handle) == 0)
                s.nvmlDevice = handle;
        }

        ScopedSkipDxgiLoadChecksThisThread skipDxgiLoadChecks {};
        HMODULE nvapi = NtdllProxy::LoadLibraryExW_Ldr(L"nvapi64.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (nvapi != nullptr)
        {
            auto queryInterface = reinterpret_cast<PFN_NvApi_QueryInterface>(
                KernelBaseProxy::GetProcAddress_()(nvapi, "nvapi_QueryInterface"));

            // Skip fakenvapi
            if (queryInterface != nullptr && queryInterface(0x21382138) == nullptr)
            {
                auto* init = GET_INTERFACE(NvAPI_Initialize, queryInterface);
                if (init != nullptr && init() == NVAPI_OK)
                {
                    auto* getLogicalGpus = GET_INTERFACE(NvAPI_SYS_GetLogicalGPUs, queryInterface);
                    auto* getLogicalGpuInfo = GET_INTERFACE(NvAPI_GPU_GetLogicalGpuInfo, queryInterface);

                    NV_LOGICAL_GPUS logicalGpus {};
                    logicalGpus.version = NV_LOGICAL_GPUS_VER;
                    if (getLogicalGpus != nullptr && getLogicalGpuInfo != nullptr &&
                        getLogicalGpus(&logicalGpus) == NVAPI_OK && logicalGpus.gpuHandleCount)
                    {
                        for (uint32_t i = 0; i < logicalGpus.gpuHandleCount; i++)
                        {
                            LUID luid {};
                            NV_LOGICAL_GPU_DATA data {};
                            data.version = NV_LOGICAL_GPU_DATA_VER;
                            data.pOSAdapterId = &luid;
                            if (getLogicalGpuInfo(logicalGpus.gpuHandleData[i].hLogicalGpu, &data) == NVAPI_OK &&
                                data.physicalGpuCount == 1 && IsEqualLUID(luid, gpuInfo.luid))
                            {
                                s.nvapiGpu = data.physicalGpuHandles[0];
                                break;
                            }
                        }
                    }
                    else if (target.onlyVendor)
                    {
                        auto* enumGpus = GET_INTERFACE(NvAPI_EnumPhysicalGPUs, queryInterface);
                        NvPhysicalGpuHandle handles[NVAPI_MAX_PHYSICAL_GPUS] {};
                        NvU32 count = 0;
                        if (enumGpus != nullptr && enumGpus(handles, &count) == NVAPI_OK && count == 1)
                            s.nvapiGpu = handles[0];
                    }

                    s.getThermal = GET_INTERFACE(NvAPI_GPU_GetThermalSettings, queryInterface);
                    s.getArchInfo = GET_INTERFACE(NvAPI_GPU_GetArchInfo, queryInterface);

                    if (s.getArchInfo != nullptr && s.nvapiGpu != nullptr)
                    {
                        NV_GPU_ARCH_INFO arch {};
                        arch.version = NV_GPU_ARCH_INFO_VER;
                        if (s.getArchInfo(s.nvapiGpu, &arch) == NVAPI_OK &&
                            arch.architecture_id == NV_GPU_ARCHITECTURE_GB200)
                        {
                            s.isBlackwell = true;
                            LOG_DEBUG("FPS overlay: NVIDIA Blackwell, skipping NVAPI hot spot");
                        }
                    }

                    s.getThermalSensors =
                        reinterpret_cast<PFN_NvAPI_GPU_ThermalGetSensors>(queryInterface(0x65FE3AADu));
                    s.getPstates = reinterpret_cast<PFN_NvAPI_GPU_GetDynamicPstatesInfoEx>(queryInterface(0x60DED2EDu));

                    // A mask with a sensor the GPU doesn't have fails, so the sensors are asked one more at a time
                    if (!s.isBlackwell && s.getThermalSensors != nullptr && s.nvapiGpu != nullptr)
                    {
                        for (int bit = 0; bit < 32; bit++)
                        {
                            NvThermalSensors sensors {};
                            sensors.version = NvThermalSensorsVersion;
                            sensors.mask = s.thermalSensorMask | (1u << bit);

                            if (s.getThermalSensors(s.nvapiGpu, &sensors) != NVAPI_OK)
                                break;

                            s.thermalSensorMask = sensors.mask;
                        }

                        LOG_DEBUG("FPS overlay: NVAPI thermal sensor mask 0x{:X}", s.thermalSensorMask);
                    }
                }
            }
        }
    }

    if (s.nvmlDevice != nullptr)
    {
        unsigned int val = 0;
        if (s.getTemp != nullptr && s.getTemp(s.nvmlDevice, 0, &val) == 0 && val > 0 && val < 150)
            out.tempC = static_cast<double>(val);

        if (s.getPower != nullptr && s.getPower(s.nvmlDevice, &val) == 0 && val > 0)
            out.powerW = static_cast<double>(val) / 1000.0;

        nvmlUtilization_t utilization {};
        if (s.getUtilization != nullptr && s.getUtilization(s.nvmlDevice, &utilization) == 0 && utilization.gpu <= 100)
        {
            out.usagePercent = static_cast<double>(utilization.gpu);
        }
    }

    if (s.nvapiGpu != nullptr)
    {
        if (!out.tempC.has_value() && s.getThermal != nullptr)
        {
            NV_GPU_THERMAL_SETTINGS thermal {};
            thermal.version = NV_GPU_THERMAL_SETTINGS_VER;
            if (s.getThermal(s.nvapiGpu, NVAPI_THERMAL_TARGET_ALL, &thermal) == NVAPI_OK && thermal.count > 0 &&
                thermal.sensor[0].currentTemp > 0)
            {
                out.tempC = static_cast<double>(thermal.sensor[0].currentTemp);
            }
        }

        if (!s.isBlackwell && (s.thermalSensorMask & (1u << NvHotspotSensor)) != 0)
        {
            NvThermalSensors sensors {};
            sensors.version = NvThermalSensorsVersion;
            sensors.mask = s.thermalSensorMask;

            if (s.getThermalSensors(s.nvapiGpu, &sensors) == NVAPI_OK)
            {
                const double hotspot = sensors.temperatures[NvHotspotSensor] / 256.0;

                if (hotspot > 0.0 && hotspot < 150.0)
                {
                    out.hotspotC = hotspot;
                    LogSource("GPU hot spot", "NVAPI");
                }
            }
        }

        // The graphics domain, also what DXVK-NVAPI gives under Proton
        if (!out.usagePercent.has_value() && s.getPstates != nullptr)
        {
            NvDynamicPstatesInfo pstates {};
            pstates.version = sizeof(NvDynamicPstatesInfo) | (1u << 16);

            if (s.getPstates(s.nvapiGpu, &pstates) == NVAPI_OK && pstates.utilization[0].isPresent &&
                pstates.utilization[0].percentage <= 100)
            {
                out.usagePercent = static_cast<double>(pstates.utilization[0].percentage);
            }
        }
    }
}
} // namespace Nvidia

// Readers of the shared memory HWiNFO64, MSI Afterburner and Core Temp publish, read-only. (The original PR also read
// AMD Adrenalin's CPU metrics server: that needed write access to its block, an undocumented layout and starting a
// scheduled task from the game, so it was left out.)
namespace SharedSensors
{
#pragma pack(push, 1)
struct CoreTempData
{
    uint32_t load[256];
    uint32_t tjMax[128];
    uint32_t coreCount;
    uint32_t cpuCount;
    float temp[256];
    float vid;
    float cpuSpeed;
    float fsbSpeed;
    float multiplier;
    char cpuName[100];
    uint8_t fahrenheit;
    uint8_t deltaToTjMax;
    uint8_t tdpSupported;
    uint8_t powerSupported;
    uint32_t structVersion;
    uint32_t tdp[128];
    float power[128];
};
#pragma pack(pop)

// One look at another program's block, read-only, sized to what is really mapped (the size its header claims is not
// trusted: Parsers::View checks every read against this one). Retried 5 s after the block was missing.
struct SharedBlock
{
    HANDLE map = nullptr;
    const uint8_t* base = nullptr;
    size_t size = 0;

    SharedBlock(const char* const* names, size_t count, uint64_t& lastMissTick)
    {
        const uint64_t nowTick = GetTickCount64();
        if (lastMissTick != 0 && nowTick - lastMissTick < 5000)
            return;

        for (size_t i = 0; i < count && map == nullptr; ++i)
            map = OpenFileMappingA(FILE_MAP_READ, FALSE, names[i]);

        if (map == nullptr)
        {
            lastMissTick = nowTick;
            return;
        }

        lastMissTick = 0;
        base = static_cast<const uint8_t*>(MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0));

        MEMORY_BASIC_INFORMATION info {};
        if (base != nullptr && VirtualQuery(base, &info, sizeof(info)) == sizeof(info))
            size = info.RegionSize;
    }

    ~SharedBlock()
    {
        if (base != nullptr)
            UnmapViewOfFile(base);

        if (map != nullptr)
            CloseHandle(map);
    }

    Parsers::View View() const { return { base, size }; }
};

// HWiNFO64 with Shared Memory Support on in its settings (the free version turns it off after 12 hours)
inline void QueryHwInfo(GpuMetrics* gpu, CpuMetrics* cpu, const std::string& gpuName = {})
{
    static uint64_t lastMissTick = 0;
    static const char* const names[] = { "Global\\HWiNFO_SENS_SM2", "HWiNFO_SENS_SM2" };
    SharedBlock block(names, 2, lastMissTick);

    if (block.size == 0)
        return;

    const auto found = Parsers::ParseHwInfo(block.View(), gpu, cpu, gpuName.c_str());

    if (found.cpu)
        LogSource("CPU temperature", "HWiNFO");

    if (found.gpu)
        LogSource("GPU temperature", "HWiNFO");
}

// MSI Afterburner's hardware monitoring
inline void QueryAfterburner(GpuMetrics* gpu, CpuMetrics* cpu)
{
    static uint64_t lastMissTick = 0;
    static const char* const names[] = { "MAHMSharedMemory" };
    SharedBlock block(names, 1, lastMissTick);

    if (block.size == 0)
        return;

    const auto found = Parsers::ParseAfterburner(block.View(), gpu, cpu);

    if (found.cpu)
        LogSource("CPU temperature", "MSI Afterburner");

    if (found.gpu)
        LogSource("GPU temperature", "MSI Afterburner");
}

inline void QueryCoreTemp(CpuMetrics& cpu)
{
    static uint64_t lastMissTick = 0;
    const uint64_t nowTick = GetTickCount64();
    if (lastMissTick != 0 && nowTick - lastMissTick < 5000)
        return;

    HANDLE hMap = OpenFileMappingA(FILE_MAP_READ, FALSE, "CoreTempMappingObjectEx");
    if (hMap == nullptr)
    {
        lastMissTick = nowTick;
        return;
    }

    lastMissTick = 0;

    const auto* data = static_cast<const CoreTempData*>(MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, sizeof(CoreTempData)));
    if (data != nullptr)
    {
        // Core Temp has the cores only, the hottest is also the CPU's temperature
        if ((!cpu.tempC.has_value() || !cpu.hotspotC.has_value()) && data->coreCount > 0 && data->coreCount <= 256)
        {
            float maxTemp = 0.0f;
            for (uint32_t i = 0; i < data->coreCount; ++i)
            {
                float t = data->temp[i];
                if (data->deltaToTjMax != 0 && data->tjMax[0] > 0)
                    t = static_cast<float>(data->tjMax[0]) - t;
                if (data->fahrenheit != 0)
                    t = (t - 32.0f) * (5.0f / 9.0f);
                maxTemp = std::max(maxTemp, t);
            }
            if (maxTemp > 0.0f && maxTemp < 150.0f)
            {
                if (!cpu.tempC.has_value())
                    cpu.tempC = maxTemp;

                if (!cpu.hotspotC.has_value())
                    cpu.hotspotC = maxTemp;

                LogSource("CPU temperature", "Core Temp");
            }
        }

        UnmapViewOfFile(data);
    }

    CloseHandle(hMap);
}
} // namespace SharedSensors

// Linux sensors (hwmon in /sys) read through Wine's path to the host's files, under Proton there's no Windows driver
// that gives temperatures. k10temp and zenpower (AMD CPUs), coretemp (Intel CPUs), amdgpu.
namespace Hwmon
{
using PFN_wine_get_dos_file_name = LPWSTR(CDECL*)(LPCSTR);

// A host path as a Windows one, empty outside Wine
inline std::wstring DosPath(const std::string& unixPath)
{
    static auto toDos = []() -> PFN_wine_get_dos_file_name
    {
        if (!State::Instance().isRunningOnLinux)
            return nullptr;

        HMODULE kernel32 = KernelBaseProxy::GetModuleHandleW_()(L"kernel32.dll");
        return kernel32 != nullptr ? reinterpret_cast<PFN_wine_get_dos_file_name>(
                                         KernelBaseProxy::GetProcAddress_()(kernel32, "wine_get_dos_file_name"))
                                   : nullptr;
    }();

    if (toDos == nullptr)
        return {};

    LPWSTR dos = toDos(unixPath.c_str());
    if (dos == nullptr)
        return {};

    std::wstring path(dos);
    HeapFree(GetProcessHeap(), 0, dos);
    return path;
}

// A sysfs file's first line, sysfs files say they're 4096 bytes long so it reads what there is
inline std::optional<std::string> ReadLine(const std::wstring& path)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return std::nullopt;

    char buffer[128] {};
    DWORD read = 0;
    const BOOL ok = ReadFile(file, buffer, sizeof(buffer) - 1, &read, nullptr);
    CloseHandle(file);

    if (!ok || read == 0)
        return std::nullopt;

    std::string line(buffer, read);
    if (auto end = line.find_first_of("\r\n"); end != std::string::npos)
        line.resize(end);

    return line;
}

inline std::optional<double> ReadNumber(const std::wstring& path)
{
    auto line = ReadLine(path);
    if (!line.has_value() || line->empty())
        return std::nullopt;

    char* end = nullptr;
    const double value = std::strtod(line->c_str(), &end);
    if (end == line->c_str() || !std::isfinite(value))
        return std::nullopt;

    return value;
}

struct Device
{
    std::string name;  // The driver: k10temp, coretemp, amdgpu...
    std::wstring path; // Its folder, ending in a separator
    uint32_t vendorId = 0;
    uint32_t deviceId = 0;
};

// The hwmon devices, listed once
inline const std::vector<Device>& Devices()
{
    static const std::vector<Device> devices = []()
    {
        std::vector<Device> found;
        std::wstring root = DosPath("/sys/class/hwmon");
        if (root.empty())
            return found;

        if (root.back() != L'\\')
            root += L'\\';

        WIN32_FIND_DATAW data {};
        HANDLE find = FindFirstFileW((root + L"hwmon*").c_str(), &data);
        if (find == INVALID_HANDLE_VALUE)
            return found;

        do
        {
            Device device;
            device.path = root + data.cFileName + L"\\";

            if (auto name = ReadLine(device.path + L"name"); name.has_value())
                device.name = name.value();

            // PCI devices, the GPUs
            if (auto vendor = ReadLine(device.path + L"device\\vendor"); vendor.has_value())
                device.vendorId = static_cast<uint32_t>(std::strtoul(vendor->c_str(), nullptr, 16));

            if (auto id = ReadLine(device.path + L"device\\device"); id.has_value())
                device.deviceId = static_cast<uint32_t>(std::strtoul(id->c_str(), nullptr, 16));

            LOG_DEBUG("FPS overlay: hwmon {} {:04X}:{:04X}", device.name, device.vendorId, device.deviceId);
            found.push_back(std::move(device));
        } while (FindNextFileW(find, &data));

        FindClose(find);
        return found;
    }();

    return devices;
}

// A device's temperatures in C by their label, "tempN" when they have none
inline std::vector<std::pair<std::string, double>> Temperatures(const Device& device)
{
    std::vector<std::pair<std::string, double>> temps;

    for (int i = 1; i <= 32; i++)
    {
        const std::wstring prefix = device.path + L"temp" + std::to_wstring(i);
        auto milli = ReadNumber(prefix + L"_input");
        if (!milli.has_value())
            continue;

        const double celsius = milli.value() / 1000.0;
        if (celsius <= 0.0 || celsius >= 150.0)
            continue;

        temps.emplace_back(ReadLine(prefix + L"_label").value_or("temp" + std::to_string(i)), celsius);
    }

    return temps;
}

inline void QueryCpu(CpuMetrics& out)
{
    for (const auto& device : Devices())
    {
        const bool amd = device.name == "k10temp" || device.name == "zenpower";
        if (!amd && device.name != "coretemp")
            continue;

        for (const auto& [label, celsius] : Temperatures(device))
        {
            // AMD: Tctl (or zenpower's Tdie) and the CCDs, Intel: the package and the cores
            const bool package = amd ? (label == "Tctl" || label == "Tdie") : label.starts_with("Package");
            const bool core = amd ? label.starts_with("Tccd") || label == "Tctl" : label.starts_with("Core");

            if (package && (!out.tempC.has_value() || label == "Tctl"))
                out.tempC = celsius;

            if (core || package)
                Parsers::KeepHottest(out.hotspotC, celsius);
        }

        if (out.tempC.has_value())
        {
            LogSource("CPU temperature", ("hwmon " + device.name).c_str());
            return;
        }
    }
}

// amdgpu's readings for the GPU with that PCI id
inline void QueryGpu(const GpuInformation& gpuInfo, GpuMetrics& out)
{
    for (const auto& device : Devices())
    {
        if (device.name != "amdgpu" || device.vendorId != 0x1002 ||
            (gpuInfo.deviceId != 0 && device.deviceId != gpuInfo.deviceId))
        {
            continue;
        }

        for (const auto& [label, celsius] : Temperatures(device))
        {
            if (label == "edge" && !out.tempC.has_value())
                out.tempC = celsius;
            else if (label == "junction" && !out.hotspotC.has_value())
                out.hotspotC = celsius;
        }

        // Only the hot spot on some APUs
        if (!out.tempC.has_value() && out.hotspotC.has_value())
            out.tempC = out.hotspotC;

        // Micro watts, the average on older kernels
        if (!out.powerW.has_value())
        {
            auto power = ReadNumber(device.path + L"power1_average");
            if (!power.has_value() || power.value() <= 0.0)
                power = ReadNumber(device.path + L"power1_input");

            if (power.has_value() && power.value() > 0.0)
                out.powerW = power.value() / 1'000'000.0;
        }

        // Percent, in the PCI device's folder
        if (auto busy = ReadNumber(device.path + L"device\\gpu_busy_percent"); busy && *busy >= 0.0 && *busy <= 100.0)
            out.usagePercent = *busy;

        if (out.tempC.has_value())
            LogSource("GPU temperature", "hwmon amdgpu");

        return;
    }
}
} // namespace Hwmon
// Windows PDH effective CPU frequency (universal fallback for CPU clock MHz)
namespace PdhCpu
{
struct PdhCounterValue
{
    DWORD CStatus;
    LONG padding;
    double doubleValue;
};

using PFN_PdhOpenQueryW = LONG(__stdcall*)(LPCWSTR, DWORD_PTR, HANDLE*);
using PFN_PdhAddEnglishCounterW = LONG(__stdcall*)(HANDLE, LPCWSTR, DWORD_PTR, HANDLE*);
using PFN_PdhCollectQueryData = LONG(__stdcall*)(HANDLE);
using PFN_PdhGetFormattedCounterValue = LONG(__stdcall*)(HANDLE, DWORD, LPDWORD, PdhCounterValue*);
// All the CPU's time not spent idle since the last call, the first call has nothing to compare to
inline std::optional<double> QueryUsagePercent()
{
    static uint64_t lastIdle = 0;
    static uint64_t lastTotal = 0;

    FILETIME idleTime {};
    FILETIME kernelTime {};
    FILETIME userTime {};
    if (!GetSystemTimes(&idleTime, &kernelTime, &userTime))
        return std::nullopt;

    auto toU64 = [](const FILETIME& time)
    { return (static_cast<uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime; };

    // Kernel time includes the idle time
    const uint64_t idle = toU64(idleTime);
    const uint64_t total = toU64(kernelTime) + toU64(userTime);

    std::optional<double> usage;
    if (lastTotal != 0 && total > lastTotal && idle >= lastIdle)
    {
        const double busy = 1.0 - static_cast<double>(idle - lastIdle) / static_cast<double>(total - lastTotal);
        usage = std::clamp(busy * 100.0, 0.0, 100.0);
    }

    lastIdle = idle;
    lastTotal = total;
    return usage;
}
} // namespace PdhCpu

// The GPU's usage as Task Manager shows it: the "GPU Engine" counters of the adapter's engines summed over the
// processes, the busiest engine is the usage. Any vendor.
namespace PdhGpu
{
struct PdhCounterItem
{
    LPWSTR name;
    PdhCpu::PdhCounterValue value;
};

using PFN_PdhGetFormattedCounterArrayW = LONG(__stdcall*)(HANDLE, DWORD, LPDWORD, LPDWORD, PdhCounterItem*);

inline std::optional<double> QueryUsagePercent(LUID luid)
{
    static bool initialized = false;
    static HANDLE query = nullptr;
    static HANDLE counter = nullptr;
    static PdhCpu::PFN_PdhCollectQueryData collect = nullptr;
    static PFN_PdhGetFormattedCounterArrayW getArray = nullptr;
    static std::vector<uint8_t> buffer;

    if (!initialized)
    {
        initialized = true;

        // The counters' provider loads its own modules on the first collect
        ScopedSkipDxgiLoadChecksThisThread skipDxgiLoadChecks {};
        HMODULE pdh = KernelBaseProxy::GetModuleHandleW_()(L"pdh.dll");
        if (pdh == nullptr)
            pdh = NtdllProxy::LoadLibraryExW_Ldr(L"pdh.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);

        if (pdh != nullptr)
        {
            auto openQuery =
                reinterpret_cast<PdhCpu::PFN_PdhOpenQueryW>(KernelBaseProxy::GetProcAddress_()(pdh, "PdhOpenQueryW"));
            auto addCounter = reinterpret_cast<PdhCpu::PFN_PdhAddEnglishCounterW>(
                KernelBaseProxy::GetProcAddress_()(pdh, "PdhAddEnglishCounterW"));
            collect = reinterpret_cast<PdhCpu::PFN_PdhCollectQueryData>(
                KernelBaseProxy::GetProcAddress_()(pdh, "PdhCollectQueryData"));
            getArray = reinterpret_cast<PFN_PdhGetFormattedCounterArrayW>(
                KernelBaseProxy::GetProcAddress_()(pdh, "PdhGetFormattedCounterArrayW"));

            if (openQuery != nullptr && addCounter != nullptr && collect != nullptr && getArray != nullptr &&
                openQuery(nullptr, 0, &query) == 0)
            {
                if (addCounter(query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &counter) == 0)
                    collect(query);
                else
                    counter = nullptr;
            }
        }
    }

    if (query == nullptr || counter == nullptr || collect(query) != 0)
        return std::nullopt;

    constexpr DWORD format = 0x00000200 /*PDH_FMT_DOUBLE*/ | 0x00008000 /*PDH_FMT_NOCAP100*/;
    constexpr LONG moreData = static_cast<LONG>(0x800007D2) /*PDH_MORE_DATA*/;

    DWORD size = static_cast<DWORD>(buffer.size());
    DWORD count = 0;
    LONG result = getArray(counter, format, &size, &count,
                           buffer.empty() ? nullptr : reinterpret_cast<PdhCounterItem*>(buffer.data()));

    if (result == moreData)
    {
        buffer.resize(size);
        result = getArray(counter, format, &size, &count, reinterpret_cast<PdhCounterItem*>(buffer.data()));
    }

    if (result != 0 || count == 0)
        return std::nullopt;

    // Instances are pid_<pid>_luid_0x<high>_0x<low>_phys_<n>_eng_<n>_engtype_<type>
    wchar_t luidTag[40] {};
    swprintf_s(luidTag, L"luid_0x%08X_0x%08X_", static_cast<uint32_t>(luid.HighPart), luid.LowPart);

    std::vector<std::pair<std::wstring_view, double>> engines;
    const auto* items = reinterpret_cast<const PdhCounterItem*>(buffer.data());

    for (DWORD i = 0; i < count; i++)
    {
        if (items[i].name == nullptr || items[i].value.CStatus > 1 /*PDH_CSTATUS_VALID_DATA, NEW_DATA*/)
            continue;

        const std::wstring_view name = items[i].name;
        const auto luidAt = name.find(luidTag);
        if (luidAt == std::wstring_view::npos)
            continue;

        const auto engine = name.substr(luidAt);
        auto it = std::find_if(engines.begin(), engines.end(), [&](const auto& e) { return e.first == engine; });

        if (it == engines.end())
            engines.emplace_back(engine, items[i].value.doubleValue);
        else
            it->second += items[i].value.doubleValue;
    }

    if (engines.empty())
        return std::nullopt;

    double busiest = 0.0;
    for (const auto& engine : engines)
        busiest = std::max(busiest, engine.second);

    return std::clamp(busiest, 0.0, 100.0);
}
} // namespace PdhGpu

inline GpuMetrics PollGpu(const GpuTarget& target)
{
    GpuMetrics out {};
    const auto& gpuInfo = target.gpu;
    if (gpuInfo.vendorId == VendorId::Invalid)
        return out;

    if (gpuInfo.vendorId == VendorId::AMD && target.uniqueModel)
    {
        Adl::ADLPMLogDataOutput pmLog {};
        if (Adl::PollPmLog(gpuInfo.deviceId, pmLog))
        {
            if (auto hs = Adl::ReadSensor(pmLog, Adl::SENSOR_TEMP_HOTSPOT); hs && *hs > 0)
                out.hotspotC = static_cast<double>(*hs);

            if (auto temp = Adl::ReadSensor(pmLog, Adl::SENSOR_TEMP_EDGE); temp && *temp > 0)
                out.tempC = static_cast<double>(*temp);
            else if (out.hotspotC.has_value())
                out.tempC = out.hotspotC;
            else if (auto soc = Adl::ReadSensor(pmLog, Adl::SENSOR_TEMP_SOC); soc && *soc > 0)
                out.tempC = static_cast<double>(*soc);

            if (out.tempC.has_value())
                LogSource("GPU temperature", "ADL");

            // RDNA4 reports total board power in SENSOR_BOARD_POWER (73), RDNA2/3 in SENSOR_ASIC_POWER (23) / GFX (30)
            if (auto pwr = Adl::ReadSensor(pmLog, Adl::SENSOR_BOARD_POWER); pwr && *pwr > 0)
                out.powerW = static_cast<double>(*pwr);
            else if (auto asic = Adl::ReadSensor(pmLog, Adl::SENSOR_ASIC_POWER); asic && *asic > 0)
                out.powerW = static_cast<double>(*asic);
            else if (auto gfx = Adl::ReadSensor(pmLog, Adl::SENSOR_GFX_POWER); gfx && *gfx > 0)
                out.powerW = static_cast<double>(*gfx);
            else if (auto apu = Adl::ReadSensor(pmLog, Adl::SENSOR_SSPAIRED_ASICPOWER); apu && *apu > 0)
                out.powerW = static_cast<double>(*apu);
        }
    }
    else if (gpuInfo.vendorId == VendorId::Nvidia)
    {
        Nvidia::Query(target, out);

        if (out.tempC.has_value())
            LogSource("GPU temperature", "NVML / NVAPI");
    }

    // Under Proton there's no ADL, the kernel has amdgpu's sensors
    if (State::Instance().isRunningOnLinux && gpuInfo.vendorId == VendorId::AMD && target.uniqueModel)
        Hwmon::QueryGpu(gpuInfo, out);

    if (!out.tempC.has_value() || !out.hotspotC.has_value() || !out.powerW.has_value())
    {
        if (target.uniqueModel)
            SharedSensors::QueryHwInfo(&out, nullptr, gpuInfo.name);
        if (target.onlyGpu)
            SharedSensors::QueryAfterburner(&out, nullptr);
    }

    // Task Manager's busiest engine, else the driver's (Wine has no GPU Engine counters)
    if (auto usage = PdhGpu::QueryUsagePercent(gpuInfo.luid); usage.has_value())
        out.usagePercent = usage;
    else if (out.usagePercent.has_value())
        LogSource("GPU usage", gpuInfo.vendorId == VendorId::Nvidia ? "NVML / NVAPI" : "hwmon amdgpu");

    return out;
}

inline CpuMetrics PollCpu(const GpuTarget& target)
{
    CpuMetrics out {};

    // 1. Under Proton the kernel's sensors
    if (State::Instance().isRunningOnLinux)
        Hwmon::QueryCpu(out);

    // 2. An AMD APU's CPU temperature through ADL2
    if (!out.tempC.has_value() && target.gpu.vendorId == VendorId::AMD && target.uniqueModel)
    {
        Adl::ADLPMLogDataOutput pmLog {};
        if (Adl::PollPmLog(target.gpu.deviceId, pmLog))
        {
            if (auto t = Adl::ReadSensor(pmLog, Adl::SENSOR_TEMP_CPU); t && *t > 0)
                out.tempC = static_cast<double>(*t);
        }
    }

    // 3. HWiNFO64 / MSI Afterburner / CoreTemp shared memory fallback (Intel & AMD)
    if (!out.tempC.has_value() || !out.hotspotC.has_value())
    {
        SharedSensors::QueryHwInfo(nullptr, &out);
        SharedSensors::QueryAfterburner(nullptr, &out);
        SharedSensors::QueryCoreTemp(out);
    }

    // Once, so a log of a missing temperature says why
    static bool missingLogged = false;
    if (!out.tempC.has_value() && !missingLogged)
    {
        missingLogged = true;
        if (State::Instance().isRunningOnLinux)
            LOG_INFO("FPS overlay: no CPU temperature, no k10temp, zenpower or coretemp sensor in /sys/class/hwmon");
        else
            LOG_INFO("FPS overlay: no CPU temperature, Windows has no CPU sensors without a driver: it needs HWiNFO "
                     "with Shared Memory Support, MSI Afterburner with the CPU sensors monitored or Core Temp running");
    }

    out.usagePercent = PdhCpu::QueryUsagePercent();

    return out;
}

// Background worker so driver/PDH/shared-memory queries never run on the game's render/present thread
namespace AsyncWorker
{
constexpr uint64_t kIdleMs = 2000;
constexpr uint64_t kPollIntervalMs = 500;

struct Context
{
    std::mutex mutex;
    std::condition_variable cv;
    bool running = false;
    bool wakeNow = false;
    bool cpuPolled = false; // A CPU poll finished at least once

    GpuTarget target {};
    std::atomic<uint64_t> gpuReqTick { 0 };
    std::atomic<uint64_t> cpuReqTick { 0 };

    GpuMetrics gpu {};
    CpuMetrics cpu {};

    void Select(const GpuTarget& next)
    {
        if (!IsEqualLUID(target.gpu.luid, next.gpu.luid))
            gpu = {};
        target = next;
    }
};

inline Context& Get()
{
    static Context ctx;
    return ctx;
}

inline void Poll()
{
    auto& ctx = Get();
    std::unique_lock lock(ctx.mutex);

    while (true)
    {
        const uint64_t nowTick = GetTickCount64();
        const bool wantGpu = ctx.gpuReqTick.load() != 0 && nowTick - ctx.gpuReqTick.load() <= kIdleMs;
        const bool wantCpu = ctx.cpuReqTick.load() != 0 && nowTick - ctx.cpuReqTick.load() <= kIdleMs;

        if (!wantGpu && !wantCpu)
            break;

        const auto target = ctx.target;
        ctx.wakeNow = false;
        lock.unlock();

        GpuMetrics gpuVal {};
        CpuMetrics cpuVal {};

        if (wantGpu)
            gpuVal = PollGpu(target);
        if (wantCpu)
            cpuVal = PollCpu(target);

        lock.lock();
        // A device switch while the driver was being queried invalidates this sample.
        if (wantGpu && IsEqualLUID(ctx.target.gpu.luid, target.gpu.luid))
            ctx.gpu = gpuVal;
        if (wantCpu)
        {
            ctx.cpu = cpuVal;
            ctx.cpuPolled = true;
        }

        ctx.cv.wait_for(lock, std::chrono::milliseconds(kPollIntervalMs), [&] { return ctx.wakeNow; });
    }

    // Nothing asked for a while: the next start begins without the old values (no stale numbers for a moment)
    ctx.gpu = {};
    ctx.cpu = {};
    ctx.cpuPolled = false;
    ctx.running = false;
}

// The worker holds a reference on this module from start to its last instruction (FreeLibraryAndExitThread), so a
// FreeLibrary of OptiScaler cannot unmap the code under it; at process exit Windows ends it as any other thread.
inline DWORD WINAPI ThreadMain(LPVOID module)
{
    Poll();
    FreeLibraryAndExitThread(static_cast<HMODULE>(module), 0);
}

// Under ctx.mutex
inline void EnsureRunning(Context& ctx, bool firstRequest)
{
    if (!ctx.running)
    {
        HMODULE self = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&ThreadMain), &self))
            return;

        HANDLE thread = CreateThread(nullptr, 0, ThreadMain, self, 0, nullptr);
        if (thread == nullptr)
        {
            FreeLibrary(self);
            return;
        }

        CloseHandle(thread);
        ctx.running = true;
        ctx.wakeNow = true;
    }
    else if (firstRequest)
    {
        ctx.wakeNow = true;
        ctx.cv.notify_one();
    }
}
} // namespace AsyncWorker
} // namespace detail

GpuMetrics QueryGpu(State& state)
{
    auto& ctx = detail::AsyncWorker::Get();
    const uint64_t nowTick = GetTickCount64();
    const uint64_t prevTick = ctx.gpuReqTick.exchange(nowTick);
    const auto target = detail::ActiveGpuInfo(state);

    std::lock_guard lock(ctx.mutex);
    ctx.Select(target);
    detail::AsyncWorker::EnsureRunning(ctx, prevTick == 0 || nowTick - prevTick > detail::AsyncWorker::kIdleMs);
    return ctx.gpu;
}

CpuMetrics QueryCpu(State& state)
{
    auto& ctx = detail::AsyncWorker::Get();
    const uint64_t nowTick = GetTickCount64();
    const uint64_t prevTick = ctx.cpuReqTick.exchange(nowTick);
    const auto target = detail::ActiveGpuInfo(state);

    std::lock_guard lock(ctx.mutex);
    ctx.Select(target);
    detail::AsyncWorker::EnsureRunning(ctx, prevTick == 0 || nowTick - prevTick > detail::AsyncWorker::kIdleMs);
    return ctx.cpu;
}

CpuSensorAvailability PeekCpuSensorAvailability()
{
    auto& ctx = detail::AsyncWorker::Get();
    std::lock_guard lock(ctx.mutex);

    CpuSensorAvailability available;
    // Only while a CPU row is asking: once every CPU row is off, the options open again, so a sensor app started later
    // can be tried (a stale "no source" would otherwise grey them out for the session)
    const uint64_t asked = ctx.cpuReqTick.load();
    available.known = ctx.cpuPolled && asked != 0 && GetTickCount64() - asked <= detail::AsyncWorker::kIdleMs;
    available.temp = ctx.cpu.tempC.has_value();
    available.hotspot = available.temp || ctx.cpu.hotspotC.has_value();
    return available;
}
} // namespace OverlayTelemetry
