#pragma once

// Release-while-off: when NR has been switched off, whether to retire the generation still resident in
// video memory ([DlssNr] ReleaseWhenOff, default off; docs/dlssnr/design/release-when-off.md).
//
// While NR is off, the pass keeps its NGX feature and textures so re-enabling is instant. On cards with
// little room that memory can keep DLSS-G over the driver's VRAM budget, which then refuses frame
// generation with eWarnOutOfVRAM (source: shyvortex-presr, ShyVortex/OptiScaler-NR-PreSR-MFG#44, MWII on an
// RTX 3070). Adapted from shyvortex-presr commits 2708b9a6, 6ce814b5 and b2d19482 (GPL-3.0, the same
// licence as this fork) onto this tree's own retirement machinery: the decision rule is theirs, the
// retire/drain here goes through ParkNr*/TickNrRetired exactly as a rebuild's teardown does.
//
// NR's memory is freed only when NR has been off for a while and memory is tight, so quick hotkey A/B
// toggling and cards with room to spare keep the instant re-enable. An unknown budget reading never frees
// on its own. Standard library only; the replay seam drives the clock. Tested by tests/nr-memory-release.

#include "DlssNr_ReplayClock.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>

namespace DlssNr::MemoryRelease
{
// NR must stay off this long before its memory is freed (quick hotkey toggling never frees).
inline constexpr uint64_t OffDelayMs = 3000;
// Free when less than this is left under the DXGI budget: DLSS-G needed about 0.5 GB in that report, plus margin.
inline constexpr uint64_t MinHeadroomBytes = 1ull << 30;
// A DLSS-G eWarnOutOfVRAM this recent counts as tight memory, whatever the headroom reading says.
inline constexpr uint64_t OutOfVramWindowMs = 10000;
// While NR is off, the decision (and the DXGI query behind it) runs at most this often.
inline constexpr uint64_t PollMs = 1000;

enum class Reason
{
    Keep,
    LowHeadroom,   // DXGI budget minus current usage is below MinHeadroomBytes
    DlssgOutOfVram // DLSS-G recently answered its options with eWarnOutOfVRAM
};

// headroomBytes is empty when the DXGI query is unavailable or failed: an unknown reading never frees on its own.
// sinceOutOfVramMs is empty when DLSS-G has not reported eWarnOutOfVRAM.
constexpr Reason Decide(std::optional<uint64_t> headroomBytes, std::optional<uint64_t> sinceOutOfVramMs)
{
    if (sinceOutOfVramMs && *sinceOutOfVramMs <= OutOfVramWindowMs)
        return Reason::DlssgOutOfVram;
    if (headroomBytes && *headroomBytes < MinHeadroomBytes)
        return Reason::LowHeadroom;
    return Reason::Keep;
}

constexpr std::optional<uint64_t> Headroom(uint64_t budgetBytes, uint64_t usageBytes)
{
    if (budgetBytes == 0)
        return std::nullopt; // no budget reported: unknown, not "no room"
    return usageBytes >= budgetBytes ? 0 : budgetBytes - usageBytes;
}

constexpr const char* Describe(Reason reason)
{
    switch (reason)
    {
    case Reason::LowHeadroom:
        return "little video memory left under the budget";
    case Reason::DlssgOutOfVram:
        return "DLSS-G reported it is out of video memory";
    default:
        return "memory not tight";
    }
}

// Per-owner timing: when NR went off and when the decision last ran. Due() answers whether the caller should
// query DXGI and Decide() on this frame. The mutex the caller already holds serializes it (g_nrMutex); it is
// not itself thread-safe.
class Tracker
{
  public:
    bool Due(bool nrOff, bool hasOwner, uint64_t nowMs)
    {
        if (!nrOff || !hasOwner)
        {
            Reset();
            return false;
        }
        if (!_offSinceMs)
            _offSinceMs = nowMs;
        if (nowMs - *_offSinceMs < OffDelayMs)
            return false;
        if (_lastCheckMs && nowMs - *_lastCheckMs < PollMs)
            return false;
        _lastCheckMs = nowMs;
        return true;
    }

    // Any frame NR ran on: the off timer starts only once NR stays off. Cheap, so the caller needs no gate.
    void Reset()
    {
        _offSinceMs.reset();
        _lastCheckMs.reset();
    }

    uint64_t OffForMs(uint64_t nowMs) const { return _offSinceMs ? nowMs - *_offSinceMs : 0; }

  private:
    std::optional<uint64_t> _offSinceMs;
    std::optional<uint64_t> _lastCheckMs;
};

// The clock NR's decisions run on (the replay seam's, so a replayed session replays the schedule too).
inline uint64_t NowMs()
{
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(DlssNr::ReplayClock::Now().time_since_epoch()).count());
}

// Last DLSS-G eWarnOutOfVRAM, from the game's slDLSSGSetOptions and OptiScaler's own DLSS-G options. 0 = never.
inline std::atomic<uint64_t> lastOutOfVramMs { 0 };

inline void NoteOutOfVram(uint64_t nowMs) { lastOutOfVramMs.store(nowMs == 0 ? 1 : nowMs, std::memory_order_relaxed); }

inline std::optional<uint64_t> SinceOutOfVram(uint64_t nowMs)
{
    const auto last = lastOutOfVramMs.load(std::memory_order_relaxed);
    if (last == 0 || nowMs < last)
        return std::nullopt;
    return nowMs - last;
}
} // namespace DlssNr::MemoryRelease
