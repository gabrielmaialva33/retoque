#pragma once

// One Vulkan overlay owner across DXVK and vkd3d-proton devices. The caller holds the overlay's existing locks;
// this policy makes no resource-lifetime decisions. From ShyVortex/OptiScaler-NR-PreSR-MFG 77c556b9 (GPL-3.0).
#include <cstdint>

namespace MenuOverlayVkPolicy
{
inline constexpr uint64_t kOwnerStaleMs = 1000;

constexpr bool OwnerStale(uint64_t lastPresentMs, uint64_t nowMs)
{
    return nowMs >= lastPresentMs && nowMs - lastPresentMs >= kOwnerStaleMs;
}

constexpr bool ShouldTakeOver(bool hasObjects, bool sameDevice, uint64_t candidateArea, uint64_t overlayArea,
                              bool ownerStale)
{
    if (!hasObjects || sameDevice)
        return true;
    // DXVK's hidden 1x1 swapchain shows nothing, not even while the owner stalls in a loading screen (65d3af7a)
    if (candidateArea <= 1)
        return false;
    if (candidateArea >= overlayArea)
        return true;
    return ownerStale;
}
} // namespace MenuOverlayVkPolicy
