#pragma once

// How much the pass changes the picture (docs/dlssnr/design/effect-reading.md). "Running" says the model's edit was
// composed; it does not say anybody can see it. This reads the pulse metric's grid (dlssnr_pulse.hlsl), whose fourth
// channel sums |output - frame| per tile, while the menu is open, and says when the edit is too small to notice.
//
// Pure C++ (stdlib only): tests/nr-effect drives it on the host. No device, no Config.

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>

#include "DlssNr_Pulse.h"

namespace DlssNr::Effect
{
// Under both the edit is called faint: 1% of the frame's light is about the smallest change of level an eye notices,
// and the most changed regions are looked at too, so an edit that is only a face is not called nothing. Six captured
// Witcher 3 pairs read 7.7% to 17.3% over the frame and 26% to 48% in those regions.
constexpr double kFaintFrame = 0.01;
constexpr double kFaintRegions = 0.03;

// Tiles that stand for "the most changed regions": 8 of 256, 3% of the frame.
constexpr unsigned kRegions = 8;

// A dark tile is measured against at least this share of the frame's mean light, so noise in a black corner is not
// the strongest edit in the picture.
constexpr double kDarkFloor = 0.1;

// A frame that is already tone mapped holds codes, not light. For a small change, light moves about 2.2 times as much.
constexpr double kCodeToLight = 2.2;

// Measured frames averaged into a reading, and how many it takes before one is shown.
constexpr unsigned kWindow = 30;
constexpr unsigned kEnough = 15;

struct Sample
{
    double frame = NAN;   // share of the frame's light the edit moved
    double regions = NAN; // the same over the kRegions most changed tiles

    bool Valid() const { return std::isfinite(frame) && std::isfinite(regions); }
};

inline Sample Measure(const float* grid, bool linearLight)
{
    if (grid == nullptr)
        return {};

    std::array<double, Pulse::kGrid * Pulse::kGrid> light {};
    std::array<double, Pulse::kGrid * Pulse::kGrid> moved {};
    unsigned tiles = 0;
    double sumLight = 0.0;
    double sumMoved = 0.0;
    for (unsigned i = 0; i < Pulse::kGrid * Pulse::kGrid; ++i)
    {
        const float* tile = grid + i * 4;
        if (!(tile[2] > 0.0f) || !std::isfinite(tile[1]) || !std::isfinite(tile[2]) || !std::isfinite(tile[3]))
            continue;
        // Per pixel, so a tile of an uneven split weighs what its neighbours do.
        light[tiles] = static_cast<double>(tile[1]) / tile[2];
        moved[tiles] = static_cast<double>(tile[3]) / tile[2];
        sumLight += light[tiles];
        sumMoved += moved[tiles];
        ++tiles;
    }
    if (tiles < kRegions || !(sumLight > 0.0))
        return {};

    const double floor = kDarkFloor * sumLight / tiles;
    for (unsigned i = 0; i < tiles; ++i)
        moved[i] /= std::max(light[i], floor);
    std::partial_sort(moved.begin(), moved.begin() + kRegions, moved.begin() + tiles, std::greater<>());

    double regions = 0.0;
    for (unsigned i = 0; i < kRegions; ++i)
        regions += moved[i];

    const double scale = linearLight ? 1.0 : kCodeToLight;
    return { scale * sumMoved / sumLight, scale * regions / kRegions };
}

enum class Verdict : uint8_t
{
    Measuring, // nothing to say yet
    Faint,     // composed, and too small to notice
    Visible,
};

struct Reading
{
    Verdict verdict = Verdict::Measuring;
    double frame = 0.0;
    double regions = 0.0;
};

// The last kWindow measured frames.
class Meter
{
    std::array<Sample, kWindow> _samples {};
    unsigned _count = 0;
    unsigned _next = 0;

  public:
    void Reset() { _count = _next = 0; }

    void Add(const Sample& sample)
    {
        if (!sample.Valid())
            return;
        _samples[_next] = sample;
        _next = (_next + 1) % kWindow;
        _count = std::min(_count + 1, kWindow);
    }

    Reading Latest() const
    {
        if (_count < kEnough)
            return {};

        Reading reading;
        for (unsigned i = 0; i < _count; ++i)
        {
            reading.frame += _samples[i].frame / _count;
            reading.regions += _samples[i].regions / _count;
        }
        reading.verdict =
            reading.frame < kFaintFrame && reading.regions < kFaintRegions ? Verdict::Faint : Verdict::Visible;
        return reading;
    }
};

// The menu asks on every frame it draws the panel; the renderer measures while the last ask is this recent, so a
// closed menu costs nothing.
constexpr int64_t kAskedForMs = 500;

inline bool Asked(int64_t askedAtMs, int64_t nowMs)
{
    return askedAtMs != 0 && nowMs >= askedAtMs && nowMs - askedAtMs < kAskedForMs;
}

// What the picture must be for the difference to be the edit's: applied, whole and not replaced by a view.
struct Shown
{
    bool applied = true;    // [DlssNr] ApplyModel
    uint32_t compare = 0;   // [DlssNr] Compare
    uint32_t debugView = 0; // [DlssNr] DebugView
    bool proxy = false;     // [DlssNr] UseProxy: returns before the resolve
};

inline bool Measurable(const Shown& in) { return in.applied && in.compare == 0 && in.debugView == 0 && !in.proxy; }
} // namespace DlssNr::Effect
