#pragma once

#include "DlssNr_DriverGate.h"
#include "DlssNr_WorkingScale.h"
#include "../gpu/NrHardware.h"
#include "../gpu/NvidiaArchitecture.h"

#include <atomic>
#include <cassert>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>

struct _LUID
{
    uint32_t LowPart;
    int32_t HighPart;
};
using LUID = _LUID;
constexpr bool IsEqualLUID(LUID a, LUID b) { return a.LowPart == b.LowPart && a.HighPart == b.HighPart; }

namespace VendorId
{
constexpr unsigned Nvidia = 0x10de;
}
struct GpuInformation
{
    LUID luid;
    unsigned vendorId, deviceId;
    std::string name;
    struct
    {
        unsigned architecture_id, implementation_id;
    } nvidiaArchInfo;
    unsigned nvidiaDriverVersion = 61664;
    bool softwareAdapter = false;
};
namespace IdentifyGpu
{
inline std::vector<GpuInformation> gpus;
inline std::atomic<int> reads { 0 };
inline auto getAllGpus()
{
    ++reads;
    return gpus;
}
} // namespace IdentifyGpu

struct State
{
    bool isRunningOnLinux = false;
    static State& Instance()
    {
        static State state;
        return state;
    }
};
struct Config
{
    std::optional<float> DlssNrWorkingScale, DlssNrRRWorkingScale;
    static Config* Instance()
    {
        static Config config;
        return &config;
    }
};
template <typename... Args> void Log(Args&&...) {}
#define LOG_INFO(...) Log(__VA_ARGS__)
#define LOG_WARN(...) Log(__VA_ARGS__)

using VkDevice = unsigned;
using VkPhysicalDevice = unsigned;
constexpr unsigned VK_NULL_HANDLE = 0;
struct VkPhysicalDeviceProperties
{
    unsigned vendorID, deviceID;
    const char* deviceName;
};
inline bool skipSpoofing = false;
struct ScopedSkipSpoofingThread
{
    ScopedSkipSpoofingThread() { skipSpoofing = true; }
    ~ScopedSkipSpoofingThread() { skipSpoofing = false; }
};
inline int propertyReads = 0;
inline void vkGetPhysicalDeviceProperties(VkPhysicalDevice pd, VkPhysicalDeviceProperties* out)
{
    ++propertyReads;
    if (pd == 1 && skipSpoofing)
        *out = { 0x1002, 0x163f, "Steam Deck" };
    else if (pd == 3)
        *out = { 0x10de, 0x2184, "NVIDIA GeForce GTX 1660" };
    else if (pd == 4)
        *out = { 0x10de, 0x2b00, "NVIDIA GeForce RTX 5080" };
    else
        *out = { 0x10de, 0x2504, "NVIDIA GeForce RTX 3060" };
}
struct
{
    const int* lastCreate = nullptr;
} g_fwd;
