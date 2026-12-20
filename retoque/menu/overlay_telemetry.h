#pragma once

// The FPS overlay's GPU and CPU hardware rows: temperature, hot spot, GPU power and usage, from the GPU driver
// (AMD ADL, NVIDIA NVML / NVAPI), Windows' performance counters, the sensor apps' shared memory (HWiNFO64, MSI
// Afterburner, Core Temp) or, under Proton, the kernel's hwmon sensors. Implemented in overlay_telemetry.cpp: one
// worker thread polls while the overlay asks and stops 2 s after it stops asking, so the render thread only copies the
// last results. Every row is off by default.
//
// Ported from janblade's OptiScaler-F5-DLSSNR-Multipass (GPL-3.0), commits d8bf9f97..54021f5a and the review fixes
// 5e5a3bab / 7ca98389 / 16e1d964; that work took the readers from dacampsss's PR #368 (Optiscaler-Venom telemetry).
// No NVIDIA/Intel/AMD binaries, cubins or model weights are involved.

#include <cstdint>
#include <optional>

class State;

namespace OverlayTelemetry
{
namespace detail
{
// Sensor sources vary in precision: a system index, a vendor index, a PCI model or an adapter LUID.
template <class Gpu> struct SensorTarget
{
    Gpu gpu {};
    bool onlyGpu = false;
    bool onlyVendor = false;
    bool uniqueModel = false;
};

template <class Inventory, class Matches>
auto SelectSensorTarget(const Inventory& gpus, bool haveDevice, Matches matches)
{
    using Gpu = typename Inventory::value_type;
    SensorTarget<Gpu> target;
    const Gpu* selected = nullptr;
    for (const auto& gpu : gpus)
    {
        if (gpu.softwareAdapter || !gpu.vendorId || (haveDevice && !matches(gpu)))
            continue;
        if (selected)
            return target;
        selected = &gpu;
    }
    if (!selected)
        return target;

    target.gpu = *selected;
    target.onlyGpu = target.onlyVendor = true;
    target.uniqueModel = selected->deviceId != 0;
    for (const auto& gpu : gpus)
    {
        if (&gpu == selected || gpu.softwareAdapter || !gpu.vendorId)
            continue;
        target.onlyGpu = false;
        if (gpu.vendorId == selected->vendorId)
        {
            target.onlyVendor = false;
            if (gpu.deviceId == selected->deviceId)
                target.uniqueModel = false;
        }
    }
    return target;
}
} // namespace detail

struct GpuMetrics
{
    std::optional<double> tempC;
    std::optional<double> hotspotC; // The hottest sensor: AMD junction, NVIDIA hot spot
    std::optional<double> powerW;
    std::optional<double> usagePercent; // The busiest engine, as Task Manager shows it

    bool hasAny() const
    {
        return tempC.has_value() || hotspotC.has_value() || powerW.has_value() || usagePercent.has_value();
    }
};

struct CpuMetrics
{
    std::optional<double> tempC;    // Package, or AMD's Tctl
    std::optional<double> hotspotC; // The hottest core or CCD
    std::optional<double> usagePercent;

    bool hasAny() const { return tempC.has_value() || hotspotC.has_value() || usagePercent.has_value(); }
};

// The last results, and a request to keep polling (the worker starts on the first request)
GpuMetrics QueryGpu(State& state);
CpuMetrics QueryCpu(State& state);

struct CpuSensorAvailability
{
    bool temp = false;
    bool hotspot = false;
    bool known = false; // The CPU was polled at least once (a CPU row on); before that the menu leaves the options open
};

// What the last CPU poll found, for the menu. Never starts polling itself: opening the menu runs nothing.
CpuSensorAvailability PeekCpuSensorAvailability();
} // namespace OverlayTelemetry