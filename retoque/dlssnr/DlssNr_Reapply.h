#pragma once

// Portable policy and reference math for passes that repeat the last model pass's change instead of running the model
// (docs/dlssnr/design/2026-12-22-reapply-pass.md).
// Adapted from wilsjo2's OptiScaler-DLSSNR 4016cd4b through ShyVortex's port (eda033bf, 73ccb0bf, ad5407b3; GPL-3.0).

#include "DlssNr_PassSettings.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace DlssNr::Reapply
{
inline constexpr float DefaultGain = 0.81f;
inline constexpr float MaxGain = 2.0f;

inline float SanitizeGain(float configured)
{
    return std::isfinite(configured) ? std::clamp(configured, 0.0f, MaxGain) : DefaultGain;
}

// Pass index 0 always runs the model: there is no earlier change to repeat.
inline bool IsReapplied(const DlssNrPassSnapshot& passes, uint32_t pass)
{
    return pass > 0 && pass < passes.Count && pass < passes.Settings.size() && passes.Settings[pass].Reapply;
}

// Consecutive re-applying passes from `pass`, which one dispatch covers.
inline uint32_t Run(const DlssNrPassSnapshot& passes, uint32_t pass)
{
    uint32_t run = 0;
    while (IsReapplied(passes, pass + run))
        ++run;
    return run;
}

// The passes that run the model: what the GPU time and the video memory grow with.
inline uint32_t ModelPasses(const DlssNrPassSnapshot& passes)
{
    uint32_t models = 0;
    for (uint32_t pass = 0; pass < passes.Count; ++pass)
        models += IsReapplied(passes, pass) ? 0u : 1u;
    return models;
}

// Whether more than one pass runs the model, which native Vulkan's unfinished chain is asked for (nr-vk-passes.md).
template <class Config> bool ChainRequested(const Config& config)
{
    return config.DlssNrPasses.value_or_default() > 1 && ModelPasses(config.GetDlssNrPassSnapshot()) > 1;
}

inline bool Any(const DlssNrPassSnapshot& passes) { return ModelPasses(passes) != passes.Count; }

// The model pass whose change `pass` shows: itself unless it re-applies.
inline uint32_t ModelPassOf(const DlssNrPassSnapshot& passes, uint32_t pass)
{
    while (IsReapplied(passes, pass))
        --pass;
    return pass;
}

// The dispatch reads what the last model pass was shown and what it returned, and writes a third texture. The first
// pass is shown the proxy and the interpass clamp hands over its own scratch, so the two chain textures are enough.
// An extra pass without that clamp is shown one of them and answers in the other: only then is a spare needed.
inline bool NeedsSpare(const DlssNrPassSnapshot& passes, bool clampActive)
{
    if (clampActive)
        return false;
    for (uint32_t pass = 1; pass < passes.Count; ++pass)
        if (!IsReapplied(passes, pass) && IsReapplied(passes, pass + 1))
            return true;
    return false;
}

template <class Surface>
constexpr Surface Target(Surface answer, Surface shown, Surface first, Surface second, Surface spare)
{
    if (first != answer && first != shown)
        return first;
    if (second != answer && second != shown)
        return second;
    return spare;
}

namespace Reference
{
inline bool isfinite(float v) { return std::isfinite(v); }
inline float min(float a, float b) { return a < b ? a : b; }
inline float max(float a, float b) { return a > b ? a : b; }
inline float clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

#define RA_FN inline
#include "../shaders/dlssnr/precompile/dlssnr_reapply_rule.h"
#undef RA_FN
} // namespace Reference
} // namespace DlssNr::Reapply
