#pragma once

// Why the FG tab says OFF, in the order the user can act on it. The menu gathers the facts
// (menu_common.cpp, RenderFGStatus); the wording and the order live here so the host test runs them
// (tests/menu-status-owner).
namespace FgMenu
{
struct OffFacts
{
    bool ownsSwapchain = false;   // the output took the game's swapchain
    bool needsUpscaler = false;   // FG Input is OptiFG (Upscaler)
    bool upscalerRunning = false; // an upscaler evaluated and is still running
    bool followsGame = false;     // Frame Gen is at Default
    bool enabled = false;         // Config::IsFGEnabled()
    bool waiting = false;         // on, and paused until the game sends frame data
};

inline const char* OffReason(const OffFacts& facts)
{
    // The settings card with the Frame Gen slider is hidden until these two are met
    if (!facts.ownsSwapchain)
        return "FG Output did not start with the game's display\nRestart the game; if it stays like this, check the "
               "log";
    if (facts.needsUpscaler && !facts.upscalerRunning)
        return "Waiting for an upscaler\nTurn on DLSS, FSR or XeSS in the game options";
    if (!facts.enabled)
        return facts.followsGame ? "Frame Gen is at Default and the game has its frame generation off"
                                 : "Frame Gen is Off, turn it on in the FG settings below";
    if (facts.waiting)
        return "Waiting for gameplay frames, as in menus and loading screens";
    return "On, but no frame was generated yet\nIf it stays like this during gameplay, check the log";
}

// Only one half of the pair picked: nothing generates, and no status is shown at all without an output.
// DLSSG via Nvngx works without an FG Output.
inline const char* PairReason(bool inputPicked, bool outputPicked, bool inputWorksAlone)
{
    if (inputPicked && !outputPicked && !inputWorksAlone)
        return "Pick an FG Output too, nothing generates without one";
    if (!inputPicked && outputPicked)
        return "Pick an FG Input too, the output has nothing to generate from";
    return nullptr;
}
} // namespace FgMenu
