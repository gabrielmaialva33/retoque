#pragma once

#include "DlssNr_PresentGuideRing.h"
#include <cstdint>
#include <string>

namespace DlssNr::PresentGuideBudget
{
inline constexpr uint64_t kDefaultGuideCapBytes = 512ull << 20;
inline constexpr uint64_t kAdapterHeadroomBytes = 128ull << 20;
inline constexpr int64_t kMemoryCacheTtlMs = 250;

enum class Refusal : uint8_t
{
    None,
    InvalidRequest,
    RetiredCap,
    GuideCap,
    AdapterBudget,
};

struct Observation
{
    bool matchingReuse = false;
    bool isGrowth = false;
    uint64_t residentBytes = 0;
    uint64_t parkedBytes = 0;
    uint64_t requestedPairBytes = 0;
    uint64_t guideCapBytes = kDefaultGuideCapBytes;
    bool retiredCapOk = true;
    bool dxgiFresh = false;
    uint64_t dxgiBudgetBytes = 0;
    uint64_t dxgiUsageBytes = 0;
};

struct Decision
{
    bool allowed = false;
    Refusal refusal = Refusal::InvalidRequest;
    uint64_t committedAfterBytes = 0;
};

constexpr uint64_t Add(uint64_t a, uint64_t b) { return b > UINT64_MAX - a ? UINT64_MAX : a + b; }

constexpr Decision Evaluate(const Observation& o)
{
    const uint64_t live = Add(o.residentBytes, o.parkedBytes);
    if (o.matchingReuse)
        return { true, Refusal::None, live };
    if (!o.requestedPairBytes || o.requestedPairBytes == UINT64_MAX)
        return {};
    if (!o.retiredCapOk)
        return { false, Refusal::RetiredCap };
    if (live > o.guideCapBytes || o.requestedPairBytes > o.guideCapBytes - live)
        return { false, Refusal::GuideCap };

    // CurrentUsage already includes the live clones. Only the new textures and the reserve are incremental.
    const bool known = o.dxgiFresh && o.dxgiBudgetBytes != 0;
    if (o.isGrowth || (known && o.residentBytes != 0))
    {
        const uint64_t reserve = o.isGrowth ? kAdapterHeadroomBytes : 0;
        if (!known || o.dxgiUsageBytes > o.dxgiBudgetBytes || reserve > o.dxgiBudgetBytes - o.dxgiUsageBytes ||
            o.requestedPairBytes > o.dxgiBudgetBytes - o.dxgiUsageBytes - reserve)
            return { false, Refusal::AdapterBudget };
    }
    return { true, Refusal::None, live + o.requestedPairBytes };
}

enum class Reason : uint8_t
{
    Off,
    Quiet,
    Pressure,
    Grew,
    Ceiling,
    GuideCap,
    AdapterBudget,
    UnknownSize,
    Shrunk,
    Draining,
    Failed,
};

struct Snapshot
{
    uint8_t activeLimit = PresentGuides::kMinRingSize;
    Reason reason = Reason::Off;
};

inline const char* Explanation(Reason reason)
{
    switch (reason)
    {
    case Reason::Off:
        return "growth off";
    case Reason::Quiet:
        return "no pressure";
    case Reason::Pressure:
        return "busy, waiting for sustained pressure";
    case Reason::Grew:
        return "grew under pressure";
    case Reason::Ceiling:
        return "at limit";
    case Reason::GuideCap:
        return "guide VRAM cap";
    case Reason::AdapterBudget:
        return "insufficient or unknown VRAM budget";
    case Reason::UnknownSize:
        return "unknown allocation size";
    case Reason::Shrunk:
        return "reduced after quiet period";
    case Reason::Draining:
        return "growth off, draining";
    case Reason::Failed:
        return "growth attempt failed";
    }
    return "?";
}

inline std::string Describe(Snapshot s)
{
    return "ring " + std::to_string(s.activeLimit) + " slots (" + Explanation(s.reason) + ")";
}

// One producer window, additionally bounded in time if presents stop. A stuck queue, a single burst,
// or busy captures without consumer starvation cannot buy extra slots.
class Growth
{
    static constexpr int64_t kPressureMs = 1000;
    static constexpr int64_t kQuietMs = 5000;
    int64_t _busySince = -1;
    int64_t _lastPressure = -1;
    int64_t _lastChange = -1;
    int64_t _lastEvent = -1;
    bool _miss = false, _reuse = false, _used = false;

  public:
    Reason reason = Reason::Off;

    void EndWindow()
    {
        _busySince = -1;
        _miss = _reuse = _used = false;
    }

    void NotePresent(bool used, bool missed)
    {
        if (_busySince < 0)
            return;
        _miss |= missed;
        _used |= used && _reuse;
        if (!used && !missed)
            EndWindow();
    }

    void NoteReuse() { _reuse = _busySince >= 0; }

    bool Begin(bool enabled, size_t active, int64_t now)
    {
        if (!enabled)
        {
            *this = {};
            if (active > PresentGuides::kMinRingSize)
                reason = Reason::Draining;
            return active > PresentGuides::kMinRingSize;
        }
        if (_busySince >= 0 && now - _busySince > kPressureMs)
            EndWindow();
        if (_lastEvent < 0 || now - _lastEvent > kPressureMs)
            reason = Reason::Quiet;
        return active > PresentGuides::kMinRingSize && now - _lastPressure >= kQuietMs;
    }

    void AtCapacity(int64_t now) { _lastPressure = now; }

    void BudgetRefused(Refusal refusal, int64_t now)
    {
        _lastEvent = now;
        reason = refusal == Refusal::AdapterBudget ? Reason::AdapterBudget
                 : refusal == Refusal::GuideCap    ? Reason::GuideCap
                                                   : Reason::UnknownSize;
    }

    // Called only on a fully blocked scan, before counting this attempt.
    bool MayGrow(size_t active, uint32_t slotsBusy, int64_t now)
    {
        AtCapacity(now);
        _lastEvent = now;
        if (active >= PresentGuides::kMaxRingSize)
        {
            reason = Reason::Ceiling;
            return false;
        }
        if (_busySince < 0)
            _busySince = now;
        if (slotsBusy && _miss && _used && (_lastChange < 0 || now - _lastChange >= kPressureMs))
        {
            reason = Reason::Failed; // overwritten on budget refusal or successful commit
            return true;
        }
        if (reason == Reason::Quiet || reason == Reason::Off || reason == Reason::Shrunk)
            reason = Reason::Pressure;
        return false;
    }

    void Changed(bool grew, int64_t now)
    {
        EndWindow();
        _lastChange = _lastPressure = _lastEvent = now;
        reason = grew ? Reason::Grew : Reason::Shrunk;
    }
};
} // namespace DlssNr::PresentGuideBudget
