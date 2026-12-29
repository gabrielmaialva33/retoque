// The production marker and sleep functions of both outputs, over a clock-free trace: 'S' = the output slept.
#include "slices.h"

#include <cstdio>
#include <cstdlib>
#include <string>

#define CHECK(x)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(x))                                                                                                      \
        {                                                                                                              \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x);                                                    \
            std::exit(1);                                                                                              \
        }                                                                                                              \
    } while (0)

using M = MarkerType;
static int device;

template <class Output> struct Game
{
    Output output;
    int input = 0, start = 0;

    int mark(uint64_t id, M type, uint32_t thread = 1)
    {
        g_thread = thread;
        const int before = g_sleeps;
        output.set_marker((IUnknown*) &device, MarkerParams { id, type });
        const int slept = g_sleeps - before;
        CHECK(slept <= 1);
        (type == M::INPUT_SAMPLE ? input : start) += slept;
        CHECK(slept == 0 || type == M::INPUT_SAMPLE || type == M::SIMULATION_START);
        return slept;
    }

    int sleep(std::optional<uint32_t> id = {})
    {
        const int before = g_sleeps;
        output.sleep(id);
        return g_sleeps - before;
    }

    // One frame of a game that marks its input first and presents on another thread
    int frame(uint64_t id, uint32_t inputThread = 1)
    {
        int slept = mark(id, M::INPUT_SAMPLE, inputThread);
        slept += mark(id, M::SIMULATION_START);
        mark(id, M::SIMULATION_END);
        mark(id, M::PRESENT_START, 2);
        return slept;
    }

    void clear() { input = start = 0; }
};

// frames_awake: the last frame the game slept for, plus this, is the last one no marker sleeps for. LatencyFleX 2
// counts simulation starts, the frame of a sleep has not started yet.
template <class Output> void cases(uint64_t threshold, uint64_t frames_awake)
{
    auto& on = Config::Instance()->LowLatencySleepBeforeInput.value;
    const uint64_t first = threshold + 1; // the first frame a marker sleeps for

    {
        on = false;
        Game<Output> game;
        for (uint64_t id = 1; id <= 100; ++id)
            CHECK(game.frame(id) == (id >= first ? 1 : 0));
        CHECK(game.input == 0);
        CHECK(game.sleep(101) == 1 && game.sleep(101) == 1);
    }
    {
        on = true;
        Game<Output> game;
        for (uint64_t id = 1; id <= 100; ++id)
            CHECK(game.frame(id) == (id >= first ? 1 : 0));
        CHECK(game.start == 0 && game.input == int(100 - threshold));

        // Turned off in the menu, then on
        on = false;
        game.clear();
        for (uint64_t id = 101; id <= 110; ++id)
            CHECK(game.frame(id) == 1);
        CHECK(game.input == 0);
        on = true;
        game.clear();
        for (uint64_t id = 111; id <= 120; ++id)
            CHECK(game.frame(id) == 1);
        CHECK(game.start == 0);

        // The game starts to sleep in the middle of a frame: one sleep for it, later ones all run
        CHECK(game.mark(121, M::INPUT_SAMPLE) == 1);
        CHECK(game.sleep(121) == 0);
        CHECK(game.mark(121, M::SIMULATION_START) == 0);
        game.clear();
        for (uint64_t id = 122; id <= 200; ++id)
        {
            CHECK(game.sleep(uint32_t(id)) == 1);
            CHECK(game.frame(id) == 0);
        }

        // And stops again
        for (uint64_t id = 201; id <= 300; ++id)
            CHECK(game.frame(id) == (id > 200 + frames_awake ? 1 : 0));
        CHECK(game.start == 0);

        // A frame without its input marker sleeps at the start, the order is learned again
        CHECK(game.mark(301, M::SIMULATION_START) == 1);
        game.mark(301, M::SIMULATION_END);
        game.clear();
        for (uint64_t id = 302; id <= 310; ++id)
            CHECK(game.frame(id) == 1);
        CHECK(game.start == 3 && game.input == 6);

        // The input is marked, its simulation never starts: the next frame sleeps anyway
        CHECK(game.mark(311, M::INPUT_SAMPLE) == 1);
        CHECK(game.frame(312) == 1);
        CHECK(game.mark(313, M::INPUT_SAMPLE) == 1);
        CHECK(game.mark(314, M::SIMULATION_START) == 1);
        game.mark(314, M::SIMULATION_END);
        for (uint64_t id = 315; id <= 320; ++id)
            game.frame(id);

        // Once in order, a single input after its simulation or on another thread still does not sleep
        CHECK(game.mark(321, M::SIMULATION_START) == 1);
        game.mark(321, M::SIMULATION_END);
        CHECK(game.mark(321, M::INPUT_SAMPLE) == 0);
        for (uint64_t id = 322; id <= 330; ++id)
            game.frame(id);
        CHECK(game.mark(330, M::INPUT_SAMPLE) == 0 && game.mark(329, M::INPUT_SAMPLE) == 0);
        CHECK(game.mark(331, M::INPUT_SAMPLE, 3) == 0);
        CHECK(game.mark(331, M::SIMULATION_START) == 1);
        game.mark(331, M::SIMULATION_END);
        for (uint64_t id = 332; id <= 340; ++id)
            game.frame(id);

        // Only one of the game's sleeps is skipped
        CHECK(game.mark(341, M::INPUT_SAMPLE) == 1);
        CHECK(game.sleep(341) == 0 && game.sleep(341) == 1);
    }

    on = true;
    const uint64_t last = 200;
    const int marked = int(last - threshold); // frames a marker sleeps for
    {
        Game<Output> game;
        for (uint64_t id = 1; id <= last; ++id)
            game.frame(id, 3);
        CHECK(game.input == 0 && game.start == marked); // input on another thread
    }
    {
        Game<Output> game;
        for (uint64_t id = 1; id <= last; ++id)
        {
            game.mark(id, M::SIMULATION_START);
            game.mark(id, M::INPUT_SAMPLE);
            game.mark(id, M::SIMULATION_END);
        }
        CHECK(game.input == 0 && game.start == marked); // input inside its simulation
    }
    {
        Game<Output> game;
        for (uint64_t id = 1; id <= last; ++id)
        {
            game.mark(id, M::SIMULATION_START);
            game.mark(id + 1, M::INPUT_SAMPLE);
            game.mark(id, M::SIMULATION_END);
        }
        CHECK(game.input == 0 && game.start == marked); // input inside the frame before
    }
    {
        Game<Output> game;
        for (uint64_t id = 1; id <= last; ++id)
        {
            game.mark(id, M::INPUT_SAMPLE);
            game.mark(id - 1, M::PRESENT_START);
            game.mark(id, M::SIMULATION_START);
        }
        CHECK(game.input == 0 && game.start == marked); // the wait would delay the last frame's present
    }
    {
        Game<Output> game;
        for (uint64_t id = 1; id <= last; ++id)
        {
            game.mark(id - 1, M::PRESENT_START);
            game.mark(id, M::INPUT_SAMPLE);
            game.mark(id, M::SIMULATION_START);
        }
        CHECK(game.input == marked && game.start == 0); // presented first, and no SIMULATION_END at all
    }
    {
        Game<Output> game;
        for (uint64_t id = 3; id <= last; ++id)
        {
            game.mark(id, M::INPUT_SAMPLE);
            game.mark(id, M::SIMULATION_START);
            game.mark(id, M::SIMULATION_END);
            game.mark(id - 2, M::PRESENT_START, 2);
        }
        CHECK(game.input > 0 && game.start == 0); // presents two frames behind, on another thread
    }
    {
        Game<Output> game;
        for (uint64_t id = 1; id <= last; ++id)
            game.mark(id, M::SIMULATION_START);
        CHECK(game.input == 0 && game.start == marked); // no input markers
    }
}

// Upstream's rule (edb4f6e1): a sleep on the submitting thread between RENDERSUBMIT_START and its end moves the start
// after the sleep. XeLL's own sleep before the input sample counts like the game's. Since 17fca3b9 only in the games
// with the quirk.
void rendersubmit()
{
    auto& on = Config::Instance()->LowLatencySleepBeforeInput.value;
    on = false;
    State::Instance().gameQuirks.set = false;
    {
        Game<XeLL> game;
        for (uint32_t id = 1; id <= 8; ++id)
        {
            g_trace.clear();
            game.mark(id, M::RENDERSUBMIT_START);
            game.sleep(id + 1);
            game.mark(id, M::RENDERSUBMIT_END);
            CHECK(g_trace == "RZr");
        }
    }
    State::Instance().gameQuirks.set = true;
    {
        Game<XeLL> game;
        std::string last;
        for (uint32_t id = 1; id <= 6; ++id)
        {
            game.sleep(id);
            game.mark(id, M::SIMULATION_START);
            game.mark(id, M::SIMULATION_END);
            g_trace.clear();
            game.mark(id, M::RENDERSUBMIT_START);
            game.sleep(id + 1);
            game.mark(id, M::RENDERSUBMIT_END);
            game.mark(id, M::PRESENT_START);
            last = g_trace;
            CHECK(last == (id <= 3 ? "RZr" : "ZRr"));
        }
        // No sleep in it anymore: sent at the end, then right away again
        for (uint32_t id = 7; id <= 10; ++id)
        {
            g_trace.clear();
            game.mark(id, M::RENDERSUBMIT_START);
            CHECK(g_trace == (id <= 9 ? "" : "R"));
            game.mark(id, M::RENDERSUBMIT_END);
            CHECK(g_trace == "Rr");
        }
    }
    on = true;
    {
        // The next frame's input is marked, and slept for, inside the render submit
        Game<XeLL> game;
        for (uint64_t id = 1; id <= 40; ++id)
        {
            game.mark(id, M::SIMULATION_START);
            game.mark(id, M::SIMULATION_END);
            game.mark(id, M::PRESENT_START, 2);
            g_trace.clear();
            game.mark(id, M::RENDERSUBMIT_START);
            game.mark(id + 1, M::INPUT_SAMPLE);
            const std::string before = g_trace;
            game.mark(id, M::RENDERSUBMIT_END);
            CHECK(id <= 30 || before == "ZR"); // right after the sleep, not at the end
        }
        CHECK(game.input > 3 && g_trace == "ZRr");
    }
}

int main()
{
    rendersubmit();
    cases<XeLL>(10, 10);
    cases<LatencyFlex2>(20, 19);
    std::puts("PASS: XeLL and LatencyFleX 2 sleep once per frame, before the input only where it is safe");
}
