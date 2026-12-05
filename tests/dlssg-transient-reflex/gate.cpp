// The rule of [DLSSG] HideTransientReflexStatus (retoque/hooks/Streamline_DlssgTransientStatus.h), under ASan/UBSan.
#include <hooks/Streamline_DlssgTransientStatus.h>

#include <cstdio>
#include <cstdlib>

using namespace StreamlineDlssgTransientStatus;

static int g_failures = 0;
#define CHECK(x)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(x))                                                                                                      \
        {                                                                                                              \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);                                                   \
            ++g_failures;                                                                                              \
        }                                                                                                              \
    } while (0)

constexpr uint32_t kResolution = 1u << 0; // eFailResolutionTooLow
constexpr uint32_t kHdr = 1u << 2;        // eFailHDRFormatNotSupported

int main()
{
    static_assert(ReflexBit == 2u, "sl::DLSSGStatus::eFailReflexNotDetectedAtRuntime is 1 << 1");

    // No report: passed on, nothing happens.
    {
        Gate g;
        const Verdict v = g.Filter(0, true, true, 100);
        CHECK(v.status == 0 && v.event == Event::None && !g.active);
        CHECK(g.Filter(kHdr, true, true, 101).status == kHdr);
    }

    // The 2026-12-05 case: a short mismatch while the game asks for DLSS-G is never shown, and its end is reported.
    {
        Gate g;
        Verdict v = g.Filter(ReflexBit, true, true, 1000);
        CHECK(v.status == 0 && v.event == Event::Began && v.hidden == 1 && v.episode == 1 && g.episodes == 1);
        v = g.Filter(ReflexBit, true, true, 1016);
        CHECK(v.status == 0 && v.event == Event::Hidden && v.hidden == 2 && v.episodeMs == 16);
        v = g.Filter(ReflexBit, true, true, 1000 + GraceMs); // the window's last millisecond still hides
        CHECK(v.status == 0 && v.event == Event::Hidden);
        v = g.Filter(0, true, true, 1000 + GraceMs + 1);
        CHECK(v.status == 0 && v.event == Event::Cleared && v.hidden == 3 && v.episodeMs == GraceMs + 1);
        CHECK(!g.active && g.hidden == 0);
        // A later mismatch is a new episode with a fresh window.
        v = g.Filter(ReflexBit, true, true, 50000);
        CHECK(v.status == 0 && v.event == Event::Began && v.episode == 2 && g.episodes == 2);
    }

    // Only the Reflex bit is hidden; any other failure reaches the game.
    {
        Gate g;
        const Verdict v = g.Filter(ReflexBit | kResolution, true, true, 10);
        CHECK(v.status == kResolution && v.event == Event::Began);
    }

    // A report that outlasts the window is passed on, and stays passed on until it clears.
    {
        Gate g;
        g.Filter(ReflexBit, true, true, 0);
        Verdict v = g.Filter(ReflexBit, true, true, GraceMs + 1);
        CHECK(v.status == ReflexBit && v.event == Event::Expired && v.episodeMs == GraceMs + 1 && v.hidden == 1);
        v = g.Filter(ReflexBit, true, true, GraceMs + 2);
        CHECK(v.status == ReflexBit && v.event == Event::None);
        v = g.Filter(ReflexBit, true, true, 10 * GraceMs);
        CHECK(v.status == ReflexBit && v.event == Event::None);
        v = g.Filter(0, true, true, 10 * GraceMs + 5);
        CHECK(v.status == 0 && v.event == Event::Cleared && !g.active && !g.expired);
        // Cleared resets the latch: the next mismatch is hidden again.
        CHECK(g.Filter(ReflexBit, true, true, 20 * GraceMs).status == 0);
    }

    // Off: everything passed on, nothing armed.
    {
        Gate g;
        for (uint64_t t = 0; t < 3 * GraceMs; t += 100)
        {
            const Verdict v = g.Filter(ReflexBit, false, true, t);
            CHECK(v.status == ReflexBit && v.event == Event::None);
        }
        CHECK(!g.active && g.episodes == 0);
    }

    // Switched off mid-episode: passed on from the next query.
    {
        Gate g;
        g.Filter(ReflexBit, true, true, 0);
        const Verdict v = g.Filter(ReflexBit, false, true, 5);
        CHECK(v.status == ReflexBit && v.event == Event::Expired);
    }

    // Not armed while the game has DLSS-G off; arms (with a fresh window) once the game asks for it.
    {
        Gate g;
        Verdict v = g.Filter(ReflexBit, true, false, 0);
        CHECK(v.status == ReflexBit && v.event == Event::None && !g.active);
        v = g.Filter(ReflexBit, true, false, 5 * GraceMs);
        CHECK(v.status == ReflexBit && !g.active);
        v = g.Filter(ReflexBit, true, true, 6 * GraceMs);
        CHECK(v.status == 0 && v.event == Event::Began && g.startMs == 6 * GraceMs);
        // Once armed, the game turning DLSS-G off inside the window (a menu) does not end the episode early.
        v = g.Filter(ReflexBit, true, false, 6 * GraceMs + 10);
        CHECK(v.status == 0 && v.event == Event::Hidden);
    }

    // Time zero is a valid start (active is its own flag, not startMs != 0).
    {
        Gate g;
        CHECK(g.Filter(ReflexBit, true, true, 0).event == Event::Began);
        CHECK(g.Filter(ReflexBit, true, true, 1).event == Event::Hidden);
    }

    if (g_failures)
    {
        std::printf("%d check(s) failed\n", g_failures);
        return EXIT_FAILURE;
    }
    std::printf("PASS: transient Reflex status gate\n");
    return EXIT_SUCCESS;
}
