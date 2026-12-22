#pragma once

#include <atomic>
#include <cstdint>

// Where a low latency output sleeps for a game that sends Reflex markers but never calls sleep. The outputs sleep at
// the simulation start then, which is too late for a game that marks its input first: the wait makes that input
// older. This says when the sleep can go before the input sample instead.
// The rule is janblade's (OptiScaler-F5-DLSSNR-Multipass 4f53cd2d, fad4b071; GPL-3.0).
class LatencyInputSleep
{
    // Frames in a row with the input marked before the simulation start, on its thread, before the sleep moves
    static constexpr uint32_t ordered_frames = 3;
    // SIMULATION_END only counts while the game sends it
    static constexpr uint64_t end_marker_window = 10;

    // Atomic: a game may mark its input, simulation and presents on different threads
    std::atomic_uint64_t simulation_id = 0;
    std::atomic_uint64_t simulation_end_id = 0;
    std::atomic_uint64_t input_id = 0;
    std::atomic_uint64_t present_id = 0;
    std::atomic_uint64_t slept_id = 0; // The frame the input sample slept for, until its simulation start
    std::atomic_uint32_t simulation_thread = 0;
    std::atomic_uint32_t input_thread = 0;
    std::atomic_uint32_t present_thread = 0;
    std::atomic_uint32_t ordered = 0;

    // Whether waiting on this thread holds nothing of the frame before back
    bool last_frame_left(uint32_t thread) const
    {
        const bool sends_ends = simulation_end_id != 0 && simulation_end_id + end_marker_window >= simulation_id;

        if (sends_ends && simulation_end_id < simulation_id)
            return false;

        return present_thread != thread || present_id >= simulation_id;
    }

  public:
    // Before the frame's INPUT_SAMPLE is handled: true = sleep now. game_never_sleeps is the output's own rule for
    // sleeping at the simulation start.
    bool on_input_sample(uint64_t id, uint32_t thread, bool enabled, bool game_never_sleeps)
    {
        input_id = id;
        input_thread = thread;

        if (!enabled || !game_never_sleeps || slept_id == id)
            return false;

        // In or after its frame's simulation, on another thread, or an order not seen often enough
        if (id <= simulation_id || thread != simulation_thread || ordered < ordered_frames || !last_frame_left(thread))
            return false;

        slept_id = id;
        return true;
    }

    // Before the frame's SIMULATION_START is handled: true = its input sample slept already
    bool on_simulation_start(uint64_t id, uint32_t thread)
    {
        const bool in_order = input_id == id && input_thread == thread;
        const uint32_t seen = ordered;
        ordered = !in_order ? 0 : seen < ordered_frames ? seen + 1 : seen;
        simulation_id = id;
        simulation_thread = thread;

        return slept_id.exchange(0) == id;
    }

    void on_simulation_end(uint64_t id) { simulation_end_id = id; }

    void on_present_start(uint64_t id, uint32_t thread)
    {
        present_id = id;
        present_thread = thread;
    }

    // The game's own sleep: false = the input sample slept for the coming frame already, once
    bool on_sleep() { return slept_id.exchange(0) == 0; }
};
