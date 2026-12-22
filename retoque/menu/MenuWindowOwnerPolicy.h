#pragma once

// The DX menu and its input draw on one window. When another window presents, does the menu stay where it is?
// Lease adapted from ShyVortex/OptiScaler-DLSSNR-PreSR-Multipass, 5e3a5a3d; the frame generation window's precedence
// from janblade/OptiScaler-F5-DLSSNR-Multipass, 434004fd (both GPL-3.0).
#include <chrono>

namespace MenuWindowOwnerPolicy
{
inline constexpr std::chrono::milliseconds kOwnerLease { 1000 };

struct Windows
{
    bool ownerHasFG = false; // frame generation presents on the menu's window
    bool otherHasFG = false; // ... on the window presenting now
    bool otherInsideOwner = false;
    bool ownerInsideOther = false;
};

// Only for a live owner and another live window. A present the menu refuses must not renew the owner's lease.
constexpr bool StaysOnOwner(const Windows& windows, std::chrono::steady_clock::duration sinceOwnerPresent)
{
    const bool leased = sinceOwnerPresent < kOwnerLease;

    // Both are set while the window of frame generation isn't known
    if (windows.ownerHasFG != windows.otherHasFG)
    {
        if (windows.otherHasFG)
            return false;

        // Not even to its parent, which would lose the menu again at the next frame
        if (leased)
            return true;
    }

    // A window inside the menu's one (video player, web view) never takes the menu, its parent always does
    if (windows.otherInsideOwner)
        return true;

    if (windows.ownerInsideOther)
        return false;

    return leased;
}
} // namespace MenuWindowOwnerPolicy
