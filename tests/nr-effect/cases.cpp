// The effect reading's rule (retoque/dlssnr/DlssNr_Effect.h), as the renderer runs it on every readback. See README.md.
#include <cmath>
#include <cstdio>
#include <vector>

#include <dlssnr/DlssNr_Effect.h>

using namespace DlssNr::Effect;
namespace Pulse = DlssNr::Pulse;

namespace
{
int g_failures = 0;

void check(bool ok, const char* what)
{
    std::printf("  [%s] %s\n", ok ? "ok" : "FAIL", what);
    if (!ok)
        ++g_failures;
}

bool Near(double a, double b, double tolerance = 1e-6) { return std::fabs(a - b) <= tolerance; }

constexpr unsigned kTiles = Pulse::kGrid * Pulse::kGrid;

// Every tile holds `light` per pixel, of which the edit moved `share`.
std::vector<float> Grid(float light, float share, float pixels = 64.0f)
{
    std::vector<float> grid(Pulse::kGridFloats, 0.0f);
    for (unsigned i = 0; i < kTiles; ++i)
    {
        grid[i * 4 + 0] = light * pixels;
        grid[i * 4 + 1] = light * pixels;
        grid[i * 4 + 2] = pixels;
        grid[i * 4 + 3] = light * share * pixels;
    }
    return grid;
}

Reading After(const std::vector<float>& grid, unsigned frames, bool linear = true)
{
    Meter meter;
    for (unsigned i = 0; i < frames; ++i)
        meter.Add(Measure(grid.data(), linear));
    return meter.Latest();
}
} // namespace

int main()
{
    std::printf("the share of the frame's light the edit moved\n");
    {
        const Sample even = Measure(Grid(0.5f, 0.08f).data(), true);
        check(Near(even.frame, 0.08) && Near(even.regions, 0.08), "an even edit reads the same everywhere");
        check(Near(Measure(Grid(200.0f, 0.08f).data(), true).frame, 0.08), "whatever the buffer's scale");
        check(Near(Measure(Grid(0.5f, 0.01f).data(), false).frame, 0.022),
              "codes are read as the light they stand for");

        // The light of every tile is unchanged: brighter and darker pixels cancel. The fourth channel still counts
        // them.
        const auto grid = Grid(0.5f, 0.08f);
        check(Near(Pulse::EditLight(grid.data()), 0.0) && Measure(grid.data(), true).frame > 0.07,
              "an edit that cancels over a tile is still an edit");
    }

    std::printf("grids with nothing to read\n");
    {
        check(!Measure(nullptr, true).Valid(), "no readback");
        check(!Measure(std::vector<float>(Pulse::kGridFloats, 0.0f).data(), true).Valid(), "nothing measured");
        check(!Measure(Grid(0.0f, 0.0f).data(), true).Valid(), "a black frame");

        auto broken = Grid(0.5f, 0.08f);
        broken[3] = NAN;
        broken[4 + 1] = INFINITY;
        check(Near(Measure(broken.data(), true).frame, 0.08), "a tile that is not finite is left out");

        Meter meter;
        for (unsigned i = 0; i < 100; ++i)
            meter.Add({});
        check(meter.Latest().verdict == Verdict::Measuring, "and such frames never make a reading");
    }

    std::printf("faint and visible\n");
    {
        check(After(Grid(0.5f, 0.08f), kEnough - 1).verdict == Verdict::Measuring,
              "nothing is said before kEnough frames");
        check(After(Grid(0.5f, 0.0f), kEnough).verdict == Verdict::Faint, "an edit that changes nothing");
        check(After(Grid(0.5f, 0.005f), kEnough).verdict == Verdict::Faint, "half a percent");
        check(After(Grid(0.5f, 0.015f), kEnough).verdict == Verdict::Visible, "one and a half");
        check(After(Grid(0.5f, 0.005f), kEnough, false).verdict == Verdict::Visible,
              "half a percent of code is more light");

        // A face: 8 tiles changed by a tenth, the other 248 untouched. 0.3% of the frame, and plain to see.
        auto face = Grid(0.5f, 0.0f);
        for (unsigned i = 100; i < 100 + kRegions; ++i)
            face[i * 4 + 3] = 0.1f * face[i * 4 + 1];
        const Reading reading = After(face, kEnough);
        check(reading.frame < kFaintFrame && Near(reading.regions, 0.1), "small over the frame, strong where it is");
        check(reading.verdict == Verdict::Visible, "an edit that is only a face is not faint");

        // Black corners where a rounding step is all there is to measure.
        auto corners = Grid(0.5f, 0.0f);
        for (unsigned i = 0; i < kRegions; ++i)
        {
            corners[i * 4 + 1] = 0.0001f * 64.0f;
            corners[i * 4 + 3] = 0.0001f * 64.0f;
        }
        check(After(corners, kEnough).verdict == Verdict::Faint, "noise in the dark does not pass for an edit");
    }

    std::printf("the window\n");
    {
        Meter meter;
        for (unsigned i = 0; i < kWindow; ++i)
            meter.Add(Measure(Grid(0.5f, 0.0f).data(), true));
        for (unsigned i = 0; i < kWindow; ++i)
            meter.Add(Measure(Grid(0.5f, 0.08f).data(), true));
        check(Near(meter.Latest().frame, 0.08), "kWindow frames after a slider moved, only the new edit is read");
        meter.Reset();
        check(meter.Latest().verdict == Verdict::Measuring, "a reset forgets");
    }

    std::printf("when it is measured\n");
    {
        check(!Asked(0, 10), "never before the menu asked");
        check(Asked(1000, 1000) && Asked(1000, 1000 + kAskedForMs - 1), "while it keeps asking");
        check(!Asked(1000, 1000 + kAskedForMs), "and not once it closed");
        check(Measurable({}), "the plain picture");
        check(!Measurable({ .applied = false }), "not with the edit hidden");
        check(!Measurable({ .compare = 1 }), "not with half the picture original");
        check(!Measurable({ .debugView = 3 }), "not with a debug view in its place");
        check(!Measurable({ .proxy = true }), "not under the driver proxy");
    }

    if (g_failures != 0)
    {
        std::printf("FAIL: %d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf(
        "PASS: an edit nobody can see is called faint; an even one, a local one and one that cancels are not\n");
    return 0;
}
