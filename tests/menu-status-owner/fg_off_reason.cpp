// The FG tab's OFF line: production wording and order (retoque/menu/FgOffReason.h).
#include <menu/FgOffReason.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

static void Says(const char* text, const char* part, const char* what)
{
    if (part == nullptr ? text == nullptr : text != nullptr && std::strstr(text, part) != nullptr)
        return;
    std::fprintf(stderr, "FAIL: FG off reason: %s: got '%s'\n", what, text == nullptr ? "(nothing)" : text);
    std::exit(1);
}

int main()
{
    using namespace FgMenu;

    // Nothing known: the first thing missing is the output itself, whatever else is off
    OffFacts facts;
    facts.needsUpscaler = true;
    Says(OffReason(facts), "did not start with the game's display", "no swapchain first");

    facts.ownsSwapchain = true;
    Says(OffReason(facts), "Turn on DLSS, FSR or XeSS", "upscaler before the switch: its card hides the switch");

    // DOOM Eternal, 2026-12-28: input and output picked, DLSS running, [FrameGen] Enabled left at auto
    facts.upscalerRunning = true;
    Says(OffReason(facts), "Frame Gen is Off", "the switch itself");

    facts.followsGame = true;
    Says(OffReason(facts), "the game has its frame generation off", "Default follows the game");

    facts.followsGame = false;
    facts.enabled = true;
    facts.waiting = true;
    Says(OffReason(facts), "Waiting for gameplay", "paused");

    facts.waiting = false;
    Says(OffReason(facts), "check the log", "on and nothing generated");

    // Only the upscaler input waits for an upscaler
    facts.needsUpscaler = false;
    facts.upscalerRunning = false;
    facts.enabled = false;
    Says(OffReason(facts), "Frame Gen is Off", "no upscaler needed");

    Says(PairReason(true, false, false), "Pick an FG Output", "input alone");
    Says(PairReason(false, true, false), "Pick an FG Input", "output alone");
    Says(PairReason(true, false, true), nullptr, "Nvngx input needs no output");
    Says(PairReason(true, true, false), nullptr, "both");
    Says(PairReason(false, false, false), nullptr, "neither");
    std::puts("PASS: FG off reasons and their order");
}
