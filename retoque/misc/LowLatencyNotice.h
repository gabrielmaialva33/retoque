#pragma once

#include <atomic>
#include <cstdint>

// The overlay's "Low latency is off" line: OptiScaler's frame generation runs and no low latency output waits, so the
// added latency isn't taken back. The rule is janblade's (OptiScaler-F5-DLSSNR-Multipass 0cb9e916, e0d92db6; GPL-3.0).
class LowLatencyNotice
{
    // Both have to pass, so low and high frame rates are judged alike
    static constexpr double quiet_ms = 500.0;
    static constexpr uint64_t quiet_presents = 20;

    std::atomic<double> slept_ms = 0.0;
    std::atomic_uint64_t slept_present = 0;
    std::atomic_uint64_t off_present = 0; // The last sleep call that found low latency off, 0 = never

  public:
    struct State
    {
        bool fg_generating = false; // OptiScaler's own, DLSSG brings its Reflex
        bool native_xell = false;   // The game's XeLL sleeps where it isn't counted
        bool force_disabled = false;
        bool limiter_only = false;
    };

    // After an output's sleep call. lowers_latency false = it returned at once or only limited the frame rate.
    void on_sleep(bool lowers_latency, double now_ms, uint64_t present)
    {
        if (lowers_latency)
        {
            slept_ms = now_ms;
            slept_present = present;
            off_present = 0;
        }
        else
        {
            off_present = present + 1;
        }
    }

    // Why nothing waits, nullptr when there is nothing to say
    const char* reason(const State& state, double now_ms, uint64_t present) const
    {
        if (!state.fg_generating || state.native_xell)
            return nullptr;

        if (present - slept_present < quiet_presents || now_ms - slept_ms < quiet_ms)
            return nullptr;

        if (state.force_disabled)
            return "Force State is Force Disable";

        const uint64_t off = off_present;

        if (off == 0 || present + 1 - off >= quiet_presents)
            return "the game makes no low latency calls";

        return state.limiter_only ? "the output only limits the FPS" : "it's off in the game";
    }
};
