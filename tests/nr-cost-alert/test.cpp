// Host test for retoque/dlssnr/DlssNr_CostAlert.h: the pure "NR cannot keep up" trigger rule driven over synthetic
// observations. Sustained over threshold, hysteresis, no trigger on unknown data, once per session (or until settings
// change), and a bounded per-tick credit.
#include "dlssnr/DlssNr_CostAlert.h"

#include <cmath>
#include <cstdio>

using namespace DlssNr::CostAlert;

static int failures = 0;

static void Check(bool ok, const char* what)
{
    if (!ok)
    {
        std::printf("FAIL: %s\n", what);
        failures++;
    }
}

// Ticks a rules instance every 16.67 ms (60 FPS). The first tick credits nothing (the clock starts there), so 181
// ticks is the first at or past a 3 s sustain window.
struct Stepper
{
    Rules rules;
    double now = 0.0;

    void Tick(double costMs, double budgetMs = 1000.0 / 60.0, bool fresh = true, uint64_t generation = 1)
    {
        Observation o;
        o.nowMs = now;
        o.costMs = costMs;
        o.frameBudgetMs = budgetMs;
        o.fresh = fresh;
        o.generation = generation;
        rules.Tick(o);
        now += 1000.0 / 60.0;
    }

    void Ticks(int count, double costMs)
    {
        for (int i = 0; i < count; ++i)
            Tick(costMs);
    }
};

static void TestSustainedTriggers()
{
    Stepper s;
    s.Ticks(179, 20.0);
    Check(!s.rules.Shown(), "not shown before the sustain window");
    Check(s.rules.SustainedMs() > 0.0, "the window accumulated");

    s.Ticks(40, 20.0);
    Check(s.rules.Shown(), "sustained cost above the budget triggers");
}

static void TestUnknownDataNeverTriggers()
{
    // Non-finite or non-positive cost, and non-finite or zero budget, are unknown and never trigger.
    for (double cost : { std::nan(""), -1.0, 0.0 })
    {
        Stepper s;
        s.Ticks(500, cost);
        Check(!s.rules.Shown(), "an unknown cost never triggers");
    }
    {
        Stepper s;
        for (int i = 0; i < 500; ++i)
            s.Tick(20.0, std::nan(""));
        Check(!s.rules.Shown(), "a NaN budget never triggers");
    }
    {
        Stepper s;
        for (int i = 0; i < 500; ++i)
            s.Tick(20.0, 0.0);
        Check(!s.rules.Shown(), "a zero budget never triggers");
    }

    // A stale sample is unknown: it resets the window instead of keeping it.
    Stepper s;
    s.Ticks(179, 20.0);
    s.Tick(20.0, 1000.0 / 60.0, false);
    Check(!s.rules.Shown() && s.rules.SustainedMs() == 0.0, "a stale sample resets the window and never triggers");
}

static void TestHysteresis()
{
    Stepper s;
    s.Ticks(100, 20.0);
    const double held = s.rules.SustainedMs();

    // The band between 0.9 and 1.0 of the budget holds the window rather than resets it.
    s.Tick(0.95 * (1000.0 / 60.0));
    Check(s.rules.SustainedMs() == held, "inside the hysteresis band the window holds");

    // Well below the band resets it.
    s.Tick(0.5 * (1000.0 / 60.0));
    Check(s.rules.SustainedMs() == 0.0, "well below the band resets the window");
}

static void TestDismissAndSettingsChange()
{
    Stepper s;
    s.Ticks(200, 20.0);
    Check(s.rules.Shown(), "triggered");

    s.rules.Dismiss();
    Check(!s.rules.Shown() && s.rules.Dismissed(), "dismissed hides the notice");

    // It stays dismissed for the session, however long the cost stays high.
    s.Ticks(1000, 20.0);
    Check(!s.rules.Shown(), "a dismissed notice does not re-trigger while settings are unchanged");

    // A settings change (contract generation) re-arms it.
    Rules rearmed;
    double now = 0.0;
    for (int i = 0; i < 200; ++i)
    {
        rearmed.Tick({ now, 20.0, 1000.0 / 60.0, true, 1 });
        now += 1000.0 / 60.0;
    }
    Check(rearmed.Shown(), "rearmed instance triggered");
    rearmed.Dismiss();

    now = 100000.0;
    for (int i = 0; i < 200; ++i)
    {
        rearmed.Tick({ now, 20.0, 1000.0 / 60.0, true, 2 });
        now += 1000.0 / 60.0;
    }
    Check(rearmed.Shown(), "a settings change re-arms the notice");
}

static void TestBoundedTick()
{
    Rules rules;
    // A long pause (10 s) must only credit one bounded tick, not ten seconds of "sustained".
    rules.Tick({ 0.0, 20.0, 1000.0 / 60.0, true, 1 });
    rules.Tick({ 10000.0, 20.0, 1000.0 / 60.0, true, 1 });
    Check(rules.SustainedMs() <= Rules::kMaxTickMs + 0.001, "a long pause credits only one bounded tick");
}

int main()
{
    TestSustainedTriggers();
    TestUnknownDataNeverTriggers();
    TestHysteresis();
    TestDismissAndSettingsChange();
    TestBoundedTick();

    if (failures == 0)
        std::printf("nr-cost-alert: PASS\n");

    return failures == 0 ? 0 : 1;
}