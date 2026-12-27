#pragma once

#include <atomic>
#include <cstdint>

// The present pass and the game's own DLSS-G (docs/dlssnr/design/nr-before-dlssg.md).
//
// The wrapped swapchain sits below the game's DLSS-G and sees both real and generated frames after
// interpolation input was taken. Editing just one present per cycle there causes flicker.
//
// Without a boundary above DLSS-G, edit before interpolation or leave all frames untouched:
//   - HookMethod=2 declines on the wrapped entry while the game's DLSS-G is active, and says why;
//   - Auto stays on the upscaled route, where the pass edits the upscaler's output before DLSS-G interpolates it.
//     Once the game's DLSS-G has been seen, Auto keeps that route for the session, so a game that switches DLSS-G
//     off in its menus does not move the pass between routes, and reset its history, every time.
//   - HookMethod=1 is untouched.
// OptiScaler's own frame generation is not the game's: its FG present hook runs the pass before FG, as it always has.
//
// No Windows types: RunPresentPass and the upscaled route fill Inputs, and tests/nr-present-boundary drives the rest.
namespace DlssNr::PresentBoundary
{
struct Inputs
{
    uint32_t hookMethod = 1;   // [DlssNr] HookMethod: 0 auto, 1 upscaled, 2 present
    bool fgHook = false;       // this present came through OptiScaler's own FG present hook
    bool ownFgActive = false;  // OptiScaler's own frame generation output is active and not paused
    bool gameDlssgSet = false; // the mode last passed to Streamline's DLSS-G is not eOff
    int gameDlssgCount = 0;    // DLSSG.MultiFrameCount at DLSS-G's last NGX evaluate (0 once it stops)
    bool boundaryLive = false; // the pass runs at the game's own Present, above DLSS-G (step 1; never yet)
};

// The game's DLSS-G is making frames from what this present shows. Both signals are also set when OptiScaler's own
// DLSS-G output runs, which is why its frame generation being active rules this out.
inline bool GameDlssgActive(const Inputs& in) { return !in.ownFgActive && (in.gameDlssgSet || in.gameDlssgCount > 0); }

// Once true, stays true for the process. Only Auto reads it.
inline std::atomic<bool> g_gameDlssgSeen { false };

// Records the game's DLSS-G for Auto. Returns true the first time, so the caller can log the change once.
inline bool NoteGameDlssg(const Inputs& in) { return GameDlssgActive(in) && !g_gameDlssgSeen.exchange(true); }

// The placement Auto and the explicit values come down to here. Auto that has seen the game's DLSS-G behaves as 1
// unless the boundary owns the pass, where 2 is correct again.
inline uint32_t EffectiveMethod(const Inputs& in)
{
    if (in.hookMethod == 0 && g_gameDlssgSeen.load() && !in.boundaryLive)
        return 1;

    return in.hookMethod;
}

// Whether the upscaled route hands the frame to a present pass (it captures the temporal inputs and returns), given
// that a present entry is live and, for Auto, has already been handed temporal inputs.
inline bool UpscaledDefersToPresent(const Inputs& in, bool presentHookLive, bool temporalValid)
{
    const uint32_t method = EffectiveMethod(in);
    return method == 2 || (method == 0 && presentHookLive && temporalValid);
}

// Whether the upscaled route captures the temporal inputs a present pass would use.
inline bool UpscaledCapturesForPresent(const Inputs& in, bool presentHookLive)
{
    const uint32_t method = EffectiveMethod(in);
    return method == 2 || (method == 0 && presentHookLive);
}

enum class PresentVerdict
{
    Upscaled, // the upscaled route owns the pass; the present entry only reports its status
    Run,      // this present entry runs the pass
    Declined, // HookMethod=2 under the game's DLSS-G on an entry below it: the frame is shown as drawn
};

inline PresentVerdict Decide(const Inputs& in, bool temporalValid)
{
    const uint32_t method = EffectiveMethod(in);

    if (method != 2 && !(method == 0 && temporalValid))
        return PresentVerdict::Upscaled;

    // Auto under the game's DLSS-G is upscaled even before NoteGameDlssg has latched it.
    if (method == 0 && !in.fgHook && !in.boundaryLive && GameDlssgActive(in))
        return PresentVerdict::Upscaled;

    if (!in.fgHook && !in.boundaryLive && GameDlssgActive(in))
        return PresentVerdict::Declined;

    return PresentVerdict::Run;
}

// One present can reach RunPresentPass more than once: at the game's own Present, in OptiScaler's FG present hook and
// on the wrapped swapchain under both. Which of those calls has the frame is decided here, once per call; Decide then
// says whether the present route runs at all.
struct EntryInputs
{
    bool boundary = false;             // this call is the game's own Present, above its DLSS-G
    bool fgHook = false;               // this call came through OptiScaler's own FG present hook
    bool boundaryLive = false;         // the boundary ran the pass within the last half second
    bool synthesizedFg = false;        // synthesized frame generation is the FG input
    bool bridgeOrFgSwapchain = false;  // the D3D11 bridge, or an FG swapchain, exists
    unsigned long long flip = 0;       // presents counted so far
    unsigned long long lastFgFlip = 0; // the count when the FG hook last had a frame (0: never)
};

enum class Entry
{
    Own,           // this call has the frame
    Synthesized,   // synthesized FG runs the pass on the base frame, in the bridge's host or the FG hook
    BelowBoundary, // the pass at the game's own Present has every frame
    BelowFgHook,   // the FG hook has this flip: not counted again, and no pass here
};

// How many presents after the FG hook's last one the wrapped entry still leaves to it.
inline constexpr unsigned long long kFgHookTimeout = 16;

inline Entry DecideEntry(const EntryInputs& in)
{
    // First, so the boundary stands down for it too.
    if (!in.fgHook && in.synthesizedFg && in.bridgeOrFgSwapchain)
        return Entry::Synthesized;

    if (!in.boundary && in.boundaryLive)
        return Entry::BelowBoundary;

    if (!in.fgHook && !in.boundary && in.lastFgFlip != 0 && in.flip - in.lastFgFlip < kFgHookTimeout)
        return Entry::BelowFgHook;

    return Entry::Own;
}

inline constexpr const char* kDeclinedReason =
    "the game's DLSS-G interpolates before this pass; HookMethod=1 edits the frames it interpolates";

// What the last present entry decided, for the status text.
inline std::atomic<bool> g_lastDeclined { false };
} // namespace DlssNr::PresentBoundary
