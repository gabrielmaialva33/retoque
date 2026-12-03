#pragma once

// Windows Hardware-Accelerated GPU Scheduling (HAGS) and Retoque's DLSS FG / MFG unlockers.
//
// Adapted from shyvortex/OptiScaler-NR-PreSR-MFG (GPL-3.0), PR #46, commits dd8eb5a4, 020c9bc0 and
// 1c055ef2, OptiScaler/misc/HagsPolicy.h. DLSS Frame Generation needs HAGS: with it off, a game can
// hide DLSS FG or crash when it is turned on (Resident Evil Requiem), and OptiScaler's SpoofHAGS only
// changes what the game reads -- it cannot turn HAGS on for the real DLSS-G runtime the unlockers use.
// So Retoque reads the real state at startup (through the D3DKMT trampoline, so the spoof never hides
// it), logs it, and warns when a DLSS-G MFG unlocker is driving the real runtime.
//
// Pure rules here; no Windows types, so host tests compile it directly.

#include <cstdint>

namespace HagsPolicy
{

enum class HagsState : uint32_t
{
    Unknown = 0,  // not read, no NVIDIA adapter, or the query failed
    On = 1,       // supported and enabled
    Off = 2,      // supported, turned off in Windows
    NotSupported, // the driver or Windows version does not offer it
};

// From KMTQAITYPE_WDDM_2_7_CAPS of the NVIDIA adapter. A failed query stays Unknown.
inline HagsState FromCaps(bool queried, bool hwSchSupported, bool hwSchEnabled)
{
    if (!queried)
        return HagsState::Unknown;

    if (hwSchEnabled)
        return HagsState::On;

    return hwSchSupported ? HagsState::Off : HagsState::NotSupported;
}

// Warn only on Windows (Wine/Proton has no HAGS and DLSS-G on Linux does not use it), only when the
// state is known to be off or unsupported, and only while a DLSS FG / MFG unlocker drives the real
// DLSS-G runtime this session.
inline bool ShouldWarn(bool isRunningOnLinux, HagsState state, bool unlockerActive)
{
    if (isRunningOnLinux || !unlockerActive)
        return false;

    return state == HagsState::Off || state == HagsState::NotSupported;
}

inline const char* StateName(HagsState state)
{
    switch (state)
    {
    case HagsState::On:
        return "on";
    case HagsState::Off:
        return "off";
    case HagsState::NotSupported:
        return "not supported";
    default:
        return "unknown";
    }
}

// Shown in the log and in the frame generation menu section.
inline const char* WarningText(HagsState state)
{
    if (state == HagsState::NotSupported)
        return "Hardware-accelerated GPU scheduling is not available on this system. DLSS Frame Generation needs "
               "it: the game may hide DLSS FG or crash when it is turned on. It needs Windows 10 2004 or newer and "
               "a current NVIDIA driver.";

    return "Hardware-accelerated GPU scheduling is off. DLSS Frame Generation needs it: the game may hide DLSS FG "
           "or crash when it is turned on. Turn it on in Windows Settings > System > Display > Graphics, then "
           "restart Windows.";
}

} // namespace HagsPolicy
