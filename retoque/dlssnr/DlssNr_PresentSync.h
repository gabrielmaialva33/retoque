#pragma once

#include <atomic>
#include <optional>

namespace DlssNr
{
// What [DlssNr] PresentSync=auto means for the D3D12 present pass.
//
// The wait exists for frame generation: an interposer that paces the client queue can flip the buffer before the
// pass's write-back retires, and the next pass then re-reads its own output (scottmudge afad5195, nr-present-hook.md).
// Without FG the same queue orders write-back and flip, so a CPU wait would only stall Present.
//
// At the FG hook on FSR-FG's game queue, Present already signals a fence after the pass and the
// consumer queue waits on it. This holds for FFX and the fork's presenter (including LSFG); see
// presentInterpolated and Present in FrameInterpolationSwapchainDX12.cpp and MfgSwapChain_Dx12.cpp.
//
// Keep the CPU wait for single-flight multi-pass recordings: an unfinished one would block admission
// of the next frame even when the GPU already orders the work (chain-in-flight.md).
struct PresentSyncInputs
{
    bool fgHook = false;      // the pass was called from a frame generation present hook
    bool fgOutput = false;    // OptiScaler's own frame generation output is selected
    bool dlssgSeen = false;   // the game set DLSS-G options or a DLSS-G frame count was detected
    bool dlssgLoaded = false; // Streamline's DLSS-G plugin or nvngx_dlssg.dll is loaded in the process
    bool boundary = false;    // the pass ran at the game's own Present, ahead of its DLSS-G

    // The swapchain behind the frame generation hook, for the one that orders the pass itself.
    bool fsrFgOutput = false;         // that output is FSR-FG: FFX's swapchain or the fork's presenter
    bool fsrFgCustomProvider = false; // ...unless a custom FSR-FG provider is named: the swapchain may be its own
    bool onFgGameQueue = false;       // the pass was submitted on the queue that swapchain was created on
    bool serialRecordings = false;    // tracked recordings admitted one at a time: the next waits for this one
};

// The answer and why, one literal per branch: the log says it when it changes.
struct PresentSyncDecision
{
    bool wait = true;
    const char* why = "";
};

inline PresentSyncDecision DecidePresentSync(std::optional<bool> configured, const PresentSyncInputs& in)
{
    if (configured.has_value())
        return { *configured, *configured ? "PresentSync=true" : "PresentSync=false" };

    // At the game's own Present the write-back is on the game's queue ahead of the fence Streamline signals there for
    // DLSS-G, which waits on it before reading the buffer (nr-before-dlssg.md, step 0b, measured in Crimson Desert):
    // the order the wait would enforce is already the queue's. Waiting would only hold the game's present thread.
    if (in.boundary)
        return { false, "auto: at the game's own Present, ahead of its DLSS-G" };

    // DLSS-G paces the client queue from outside whatever swapchain OptiScaler made, FSR-FG's included.
    if (in.dlssgSeen || in.dlssgLoaded)
        return { true, "auto: DLSS-G was seen or is loaded" };

    // Only at the hook, which runs just before that swapchain's Present, and only on the queue its fence is
    // signalled on. Every other output, a custom provider's swapchain, another queue and the wrapped entry below
    // keep the wait.
    if (in.fgHook && in.fsrFgOutput && !in.fsrFgCustomProvider && in.onFgGameQueue)
    {
        // Not for the flip, then, but for the next frame: its recording would be refused while this one runs.
        if (in.serialRecordings)
            return { true, "auto: FSR-FG, with multi-pass recordings admitted one at a time" };

        return { false, "auto: FSR-FG's swapchain orders the game queue's work ahead of its own on the GPU" };
    }

    if (in.fgHook || in.fgOutput)
        return { true, "auto: frame generation whose swapchain is not known to order the pass" };

    return { false, "auto: no frame generation" };
}

inline bool PresentSyncWanted(std::optional<bool> configured, const PresentSyncInputs& in)
{
    return DecidePresentSync(configured, in).wait;
}

// What the last present pass decided, for the menu to show what auto is doing.
inline std::atomic<bool> g_presentSyncWaits { true };
} // namespace DlssNr
