#pragma once

#include <cstdint>

// docs/dlssnr/design/dlssg-transient-reflex-status.md. Streamline's DLSS-G checks, every frame, that the Reflex marker
// frame ID matches the present's; for a few frames after the game toggles DLSS-G off and on (leaving a menu) they can
// disagree, and slDLSSGGetState reports eFailReflexNotDetectedAtRuntime. Witcher 3 reads that status and turns frame
// generation off for the rest of the session (2026-12-05: "50470 != 50473", then only eOff requests). With
// [DLSSG] HideTransientReflexStatus on, that one bit is hidden from the game while the game asks for DLSS-G, for at
// most GraceMs from the first report of an episode. A report that outlasts the window is passed on unchanged until it
// clears: then Reflex really is missing, and the game should know. Every other status bit is passed on as is.
namespace StreamlineDlssgTransientStatus
{
inline constexpr uint32_t ReflexBit = 1u << 1; // sl::DLSSGStatus::eFailReflexNotDetectedAtRuntime
inline constexpr uint64_t GraceMs = 2000;

enum class Event : uint8_t
{
    None,    // nothing changed: status passed on (no report, or an expired or unarmed one)
    Began,   // first report of an episode, hidden
    Hidden,  // a later report inside the window, hidden
    Expired, // the report outlasted the window (or the option went off mid-episode): passed on from now
    Cleared  // the report went away; episode over
};

struct Verdict
{
    uint32_t status = 0; // what the game is shown
    Event event = Event::None;
    uint64_t episodeMs = 0; // time since the episode began (Expired, Cleared)
    uint64_t hidden = 0;    // reports hidden in this episode (Began, Hidden, Expired, Cleared)
    uint64_t episode = 0;   // the episode's number, from 1 (Began)
};

// Not thread safe: the caller serialises calls (slDLSSGGetState can arrive on several threads). nowMs is a monotonic
// clock in milliseconds.
struct Gate
{
    bool active = false; // an episode is open
    bool expired = false;
    uint64_t startMs = 0;
    uint64_t hidden = 0;
    uint64_t episodes = 0;

    Verdict Filter(uint32_t status, bool enabled, bool gameWantsFg, uint64_t nowMs)
    {
        const bool reported = (status & ReflexBit) != 0;

        if (!reported)
        {
            if (!active)
                return { status, Event::None, 0, 0 };

            const Verdict cleared { status, Event::Cleared, nowMs - startMs, hidden };
            active = false;
            expired = false;
            hidden = 0;
            return cleared;
        }

        if (!active)
        {
            // Armed only while the game asks for DLSS-G: with frame generation off the status changes nothing.
            if (!enabled || !gameWantsFg)
                return { status, Event::None, 0, 0 };

            active = true;
            expired = false;
            startMs = nowMs;
            hidden = 1;
            ++episodes;
            return { status & ~ReflexBit, Event::Began, 0, hidden, episodes };
        }

        if (expired)
            return { status, Event::None, nowMs - startMs, hidden };

        if (!enabled || nowMs - startMs > GraceMs)
        {
            expired = true;
            return { status, Event::Expired, nowMs - startMs, hidden };
        }

        ++hidden;
        return { status & ~ReflexBit, Event::Hidden, nowMs - startMs, hidden };
    }
};
} // namespace StreamlineDlssgTransientStatus
