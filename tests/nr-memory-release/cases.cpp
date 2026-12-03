// Host cases for the release-while-off decision rule (retoque/dlssnr/DlssNr_MemoryRelease.h,
// docs/dlssnr/design/release-when-off.md). Pure: caller-supplied clocks, no Windows headers.
#include <dlssnr/DlssNr_MemoryRelease.h>

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace
{
using DlssNr::MemoryRelease::Decide;
using DlssNr::MemoryRelease::Describe;
using DlssNr::MemoryRelease::Headroom;
using DlssNr::MemoryRelease::MinHeadroomBytes;
using DlssNr::MemoryRelease::NoteOutOfVram;
using DlssNr::MemoryRelease::OffDelayMs;
using DlssNr::MemoryRelease::OutOfVramWindowMs;
using DlssNr::MemoryRelease::PollMs;
using DlssNr::MemoryRelease::Reason;
using DlssNr::MemoryRelease::SinceOutOfVram;
using DlssNr::MemoryRelease::Tracker;
using std::nullopt;
using std::optional;

void TestHeadroom()
{
    // A budget of zero is "unknown", never "no room": an unknown reading must not free.
    assert(!Headroom(0, 0));
    assert(!Headroom(0, 5u << 30));
    assert(Headroom(1000, 400) == optional<uint64_t>(600));
    // Saturated or over-budget clamps to zero headroom (which is below the minimum).
    assert(Headroom(1000, 1000) == optional<uint64_t>(0));
    assert(Headroom(1000, 2500) == optional<uint64_t>(0));
}

void TestDecide()
{
    const optional<uint64_t> unknown;
    const optional<uint64_t> roomy = MinHeadroomBytes * 4ull;
    const optional<uint64_t> tight = MinHeadroomBytes - 1;

    // The default card: room, no out-of-VRAM note -> keep.
    assert(Decide(roomy, nullopt) == Reason::Keep);
    assert(Decide(unknown, nullopt) == Reason::Keep);

    // An unknown headroom reading never frees on its own, even with zero usage implied.
    assert(Decide(unknown, nullopt) == Reason::Keep);
    assert(Decide(nullopt, nullopt) == Reason::Keep);

    // Headroom boundary: strictly below the minimum frees; exactly at it does not.
    assert(Decide(tight, nullopt) == Reason::LowHeadroom);
    assert(Decide(optional<uint64_t>(MinHeadroomBytes), nullopt) == Reason::Keep);
    assert(Decide(optional<uint64_t>(0), nullopt) == Reason::LowHeadroom);

    // A fresh DLSS-G out-of-VRAM is tight memory whatever the headroom says -- including unknown.
    assert(Decide(roomy, optional<uint64_t>(0)) == Reason::DlssgOutOfVram);
    assert(Decide(roomy, optional<uint64_t>(OutOfVramWindowMs)) == Reason::DlssgOutOfVram);
    assert(Decide(unknown, optional<uint64_t>(500)) == Reason::DlssgOutOfVram);
    // The window is inclusive; one millisecond past it the note no longer counts.
    assert(Decide(roomy, optional<uint64_t>(OutOfVramWindowMs + 1)) == Reason::Keep);

    // Both signs: the out-of-VRAM refusal is the answer, it is the direct evidence.
    assert(Decide(tight, optional<uint64_t>(100)) == Reason::DlssgOutOfVram);
    // A stale note leaves the headroom reading to decide.
    assert(Decide(tight, optional<uint64_t>(OutOfVramWindowMs * 10)) == Reason::LowHeadroom);

    assert(std::strcmp(Describe(Reason::Keep), "memory not tight") == 0);
    assert(std::strlen(Describe(Reason::LowHeadroom)) > 0);
    assert(std::strlen(Describe(Reason::DlssgOutOfVram)) > 0);
}

void TestTracker()
{
    // The contract's numbers are fixed by the design note, not by whatever the header happens to declare.
    static_assert(OffDelayMs == 3000, "quick toggles are protected by the full 3 s");
    static_assert(MinHeadroomBytes == (1ull << 30), "1 GiB under the budget");
    static_assert(OutOfVramWindowMs == 10000, "a 10 s out-of-VRAM window");
    static_assert(PollMs == 1000, "the decision runs at most once a second");
    // NR on, or nothing resident: never due, and the off timer does not accumulate.
    {
        Tracker t;
        assert(!t.Due(false, true, 1000));
        assert(!t.Due(true, false, 1000));
        assert(!t.Due(true, false, 1000 + OffDelayMs * 4));
        assert(t.OffForMs(1000 + OffDelayMs * 4) == 0);
    }

    // Off with an owner: armed at the first off frame, due only after the delay has fully elapsed.
    {
        Tracker t;
        assert(!t.Due(true, true, 10'000));
        assert(t.OffForMs(10'000) == 0);
        assert(!t.Due(true, true, 10'000 + OffDelayMs - 1));
        assert(t.Due(true, true, 10'000 + OffDelayMs));
        assert(t.OffForMs(10'000 + OffDelayMs) == OffDelayMs);
    }

    // The decision (and behind it the DXGI query) runs at most once per poll interval.
    {
        Tracker t;
        const uint64_t t0 = 100'000;
        assert(!t.Due(true, true, t0)); // arms the off timer
        assert(t.Due(true, true, t0 + OffDelayMs));
        assert(!t.Due(true, true, t0 + OffDelayMs + PollMs - 1));
        assert(t.Due(true, true, t0 + OffDelayMs + PollMs));
        assert(t.Due(true, true, t0 + OffDelayMs + PollMs * 2));
    }

    // Quick toggles never free: any frame NR ran on restarts the timer, however late it comes.
    {
        Tracker t;
        uint64_t now = 0;
        const uint64_t frame = 16;
        for (int i = 0; i < 400; ++i, now += frame)
            t.Due(true, true, now);
        assert(t.Due(true, true, now + PollMs)); // 7.4 s off, past the last poll stamp: due
        const uint64_t base = now + PollMs;
        // 500 ms on, then off again: the 3 s count starts over from the new off.
        t.Due(false, true, base + 500);
        const uint64_t off2 = base + 800;
        assert(!t.Due(true, true, off2));
        assert(!t.Due(true, true, off2 + OffDelayMs - 1));
        assert(t.Due(true, true, off2 + OffDelayMs));
    }

    // Turning NR back on also drops the stale poll stamp: the next off period re-arms cleanly.
    {
        Tracker t;
        assert(!t.Due(true, true, 1'000)); // armed
        assert(t.Due(true, true, 1'000 + OffDelayMs));
        t.Reset();
        assert(!t.Due(true, true, 1'000 + OffDelayMs + PollMs * 3)); // re-arms here, not due yet
        assert(t.OffForMs(1'000 + OffDelayMs + PollMs * 3) == 0);
    }
}

void TestOutOfVramNote()
{
    auto& last = DlssNr::MemoryRelease::lastOutOfVramMs;
    last.store(0, std::memory_order_relaxed);

    // Never seen: no note, at any clock.
    assert(!SinceOutOfVram(0));
    assert(!SinceOutOfVram(1'000'000));

    NoteOutOfVram(50'000);
    assert(SinceOutOfVram(50'000) == optional<uint64_t>(0));
    assert(SinceOutOfVram(50'000 + OutOfVramWindowMs) == optional<uint64_t>(OutOfVramWindowMs));
    assert(SinceOutOfVram(50'000 + OutOfVramWindowMs + 1) == optional<uint64_t>(OutOfVramWindowMs + 1));
    // A clock read from before the note (another thread's stale now) is no note at all.
    assert(!SinceOutOfVram(49'999));
    // A later note replaces the earlier one.
    NoteOutOfVram(60'000);
    assert(SinceOutOfVram(65'000) == optional<uint64_t>(5000));
    // Zero is the "never" sentinel, so a note at clock zero is stored as one.
    NoteOutOfVram(0);
    assert(SinceOutOfVram(0) == nullopt); // nowMs < stored 1
    assert(SinceOutOfVram(1) == optional<uint64_t>(0));

    last.store(0, std::memory_order_relaxed);
    assert(!SinceOutOfVram(123'456));
}

} // namespace

int main()
{
    TestHeadroom();
    TestDecide();
    TestTracker();
    TestOutOfVramNote();
    std::puts("PASS: release-while-off rule (headroom, decide, tracker, out-of-VRAM note)");
    return 0;
}
