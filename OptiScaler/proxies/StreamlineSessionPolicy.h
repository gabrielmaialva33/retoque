#pragma once

// Ownership and readiness rules for OptiScaler's hosted D3D12 Streamline session.
// From ShyVortex/OptiScaler-NR-PreSR-MFG 7bc8f89a (GPL-3.0).
namespace StreamlineSessionPolicy
{
constexpr bool ReleaseAfterInit(bool slInitSucceeded, bool sessionReady) { return slInitSucceeded && !sessionReady; }

constexpr bool MayShutdown(bool ownsSession, bool hasShutdownExport) { return ownsSession && hasShutdownExport; }

constexpr bool SwapchainMayUseStreamline(bool sessionReady, bool hasDevice, bool initSucceeded)
{
    return sessionReady || (hasDevice && initSucceeded);
}
} // namespace StreamlineSessionPolicy
