#pragma once

// Portable policy and reference math for the post-NR picture adjustments
// (docs/dlssnr/design/post-adjust.md).
// The adjustment kernel is janblade's OptiScaler-F5-DLSSNR-Multipass picture adjustments
// (OptiScaler/dlssnr/DlssNr_LutCustom.h, GPL-3.0), reduced to its kernel only: no LUT stack, no worker
// thread, no custom-LUT path.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace DlssNr::PostAdjust
{
struct Params
{
    float Exposure = 0.0f;    // EV, -3..+3
    float Brightness = 0.0f;  // -1..+1: black level up / down, white stays
    float Gamma = 0.0f;       // -1..+1: + brighter midtones
    float Blacks = 0.0f;      // -1..+1: + lifts the dark tones, black stays
    float Whites = 0.0f;      // -1..+1: + brightens the bright tones, white stays
    float Contrast = 0.0f;    // -1..+1: around mid grey
    float Temperature = 0.0f; // -1..+1: + warmer, - cooler
    float Saturation = 0.0f;  // -1..+1: -1 grey
};

// The ranges the controls are read with (Config clamps the ini to them too).
constexpr float kExposureMax = 3.0f;
constexpr float kControlMax = 1.0f;

// The controls as they are applied: clamped to their ranges, NaN as 0.
inline Params Clamp(const Params& p)
{
    const auto c = [](float v, float m) { return std::isfinite(v) ? std::clamp(v, -m, m) : 0.0f; };
    return { c(p.Exposure, kExposureMax),   c(p.Brightness, kControlMax), c(p.Gamma, kControlMax),
             c(p.Blacks, kControlMax),      c(p.Whites, kControlMax),     c(p.Contrast, kControlMax),
             c(p.Temperature, kControlMax), c(p.Saturation, kControlMax) };
}

namespace Reference
{
struct float3
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    constexpr float3() = default;
    constexpr float3(float vx, float vy, float vz) : x(vx), y(vy), z(vz) {}
};

constexpr float3 operator+(float3 a, float3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
constexpr float3 operator-(float3 a, float3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
constexpr float3 operator*(float s, float3 v) { return { s * v.x, s * v.y, s * v.z }; }
constexpr float3 operator*(float3 v, float s) { return { v.x * s, v.y * s, v.z * s }; }
constexpr float3 operator*(float3 a, float3 b) { return { a.x * b.x, a.y * b.y, a.z * b.z }; }

inline bool isfinite(float v) { return std::isfinite(v); }
inline float abs(float v) { return std::fabs(v); }
inline float3 abs(float3 v) { return { std::fabs(v.x), std::fabs(v.y), std::fabs(v.z) }; }
inline float3 sign(float3 v)
{
    const auto s = [](float c) { return c > 0.0f ? 1.0f : (c < 0.0f ? -1.0f : 0.0f); };
    return { s(v.x), s(v.y), s(v.z) };
}
inline float pow(float a, float b) { return std::pow(a, b); }
inline float3 pow(float3 v, float e) { return { std::pow(v.x, e), std::pow(v.y, e), std::pow(v.z, e) }; }
inline float exp2(float v) { return std::exp2(v); }
inline float min(float a, float b) { return a < b ? a : b; }
inline float max(float a, float b) { return a > b ? a : b; }
inline float3 min(float3 a, float3 b) { return { min(a.x, b.x), min(a.y, b.y), min(a.z, b.z) }; }
inline float3 max(float3 a, float3 b) { return { max(a.x, b.x), max(a.y, b.y), max(a.z, b.z) }; }
inline float clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float3 clamp(float3 v, float3 lo, float3 hi)
{
    return { clamp(v.x, lo.x, hi.x), clamp(v.y, lo.y, hi.y), clamp(v.z, lo.z, hi.z) };
}

#define PA_FN inline
#define PA_UNROLL
#include "../shaders/dlssnr/precompile/dlssnr_post_adjust_rule.h"
#undef PA_UNROLL
#undef PA_FN
} // namespace Reference

// Every control at 0 (or NaN) is no adjustment at all: nothing is built, uploaded or dispatched, and
// the shader would return its input bit for bit.
inline bool IsNeutral(const Params& p)
{
    return Reference::PostAdjustNeutral(p.Exposure, p.Brightness, p.Gamma, p.Blacks, p.Whites, p.Contrast,
                                        p.Temperature, p.Saturation);
}

inline bool Requested(const Params& p) { return !IsNeutral(p); }
} // namespace DlssNr::PostAdjust