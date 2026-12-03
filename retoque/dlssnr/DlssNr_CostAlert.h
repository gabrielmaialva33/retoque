#pragma once

// The "NR cannot keep up" notice: when Neural Rendering's fence-confirmed GPU cost (GpuTiming::Snapshot::totalMs)
// stays above the frame budget for a few seconds, the menu shows one dismissible notice that names the controls to
// lower (Working Scale, Cadence, Passes). It is the idea of a cost-over-budget warning, not any code or wording from
// DLSS5-NeuralScreen (PolyForm Strict): the trigger is built only on Retoque's own GpuTiming data.
//
// This header is the pure, host-tested trigger rule. It is fed one observation per menu frame; it never guesses and
// never triggers on unknown data. The menu owns the single Rules instance and the notice's ImGui presentation.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace DlssNr::CostAlert
{
struct Observation
{
    double nowMs = 0.0;         // Monotonic clock, ms.
    double costMs = 0.0;        // NR GPU dispatch cost; 0 or non-finite means unknown.
    double frameBudgetMs = 0.0; // 1000 / frame rate; 0 or non-finite means unknown.
    bool fresh = false;         // The GPU sample this cost came from is recent enough to trust.
    uint64_t generation = 0;    // Timing contract generation; a change re-arms a dismissed notice.
};

class Rules
{
  public:
    // Cost must exceed the budget to count; it must fall well below it to reset the window (hysteresis), so a brief
    // dip in the band between the two neither adds nor resets. A single tick is never credited with more than
    // kMaxTickMs, so a long pause cannot read as "sustained".
    static constexpr double kCostAboveBudget = 1.0;
    static constexpr double kCostBelowBudget = 0.9;
    static constexpr double kSustainMs = 3000.0;
    static constexpr double kMaxTickMs = 100.0;
    static constexpr double kMaxSampleAgeMs = 1000.0;

    bool Tick(const Observation& o)
    {
        if (o.generation != generation_)
        {
            // Settings changed: the notice re-arms (once more per settings change).
            generation_ = o.generation;
            shown_ = false;
            dismissed_ = false;
            sustainedMs_ = 0.0;
            lastTickMs_ = o.nowMs;
        }

        const double elapsed =
            lastTickMs_ > 0.0 && o.nowMs >= lastTickMs_ ? std::min(o.nowMs - lastTickMs_, kMaxTickMs) : 0.0;
        lastTickMs_ = o.nowMs;

        const bool known = o.fresh && std::isfinite(o.costMs) && std::isfinite(o.frameBudgetMs) && o.costMs > 0.0 &&
                           o.frameBudgetMs > 0.0;

        if (!known)
        {
            // No trigger on unknown data; it also resets the window, so a dropout re-arms from zero.
            sustainedMs_ = 0.0;
            return shown_;
        }

        if (o.costMs > kCostAboveBudget * o.frameBudgetMs)
            sustainedMs_ += elapsed;
        else if (o.costMs <= kCostBelowBudget * o.frameBudgetMs)
            sustainedMs_ = 0.0;

        if (sustainedMs_ >= kSustainMs && !dismissed_)
            shown_ = true;

        return shown_;
    }

    void Dismiss()
    {
        dismissed_ = true;
        shown_ = false;
        sustainedMs_ = 0.0;
    }

    bool Shown() const { return shown_; }
    bool Dismissed() const { return dismissed_; }
    double SustainedMs() const { return sustainedMs_; }

  private:
    bool shown_ = false;
    bool dismissed_ = false;
    double sustainedMs_ = 0.0;
    double lastTickMs_ = 0.0;
    uint64_t generation_ = 0;
};

// The notice's wording names the existing controls the user can lower. Wrapped in Localization::Tr at the call site.
inline constexpr const char* kNoticeText =
    "Neural Rendering cannot keep up: its measured GPU cost has stayed above the frame budget. "
    "Lower the Working Scale, raise the Cadence, or reduce the Passes.";
} // namespace DlssNr::CostAlert

class Config;

namespace DlssNr
{
// Menu-facing runtime, defined in DlssNr_Menu.cpp. Ticked every menu frame even when the NR panel is not drawn; the
// panel reads Shown()/Dismissed() and the user's Dismiss() on the notice's button.
void CostAlertTick(Config* config, bool visible, double frameTimeMs, double baseFrameTimeMs, double nowMs);
bool CostAlertShown();
void CostAlertDismiss();
} // namespace DlssNr