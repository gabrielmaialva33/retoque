// Per-pixel rule for re-applying a model pass's change, shared by dlssnr_reapply.hlsl and tests/nr-reapply.
// See docs/dlssnr/design/2026-12-22-reapply-pass.md.
//
// The idea and the 0.81 gain are wilsjo2's (OptiScaler-DLSSNR 4016cd4b), taken through ShyVortex's port
// (73ccb0bf); GPL-3.0.
//
// Plain C/HLSL subset: define RA_FN (`inline` in C++, empty in HLSL) before including this header.

#ifndef DLSSNR_REAPPLY_RULE_H
#define DLSSNR_REAPPLY_RULE_H

// answer + gain * (answer - shown), one channel. A run of r passes is one call with r times the gain: each channel's
// change keeps its sign, so clamping once gives what clamping after every step would.
// The range is [0, 1] widened to hold both inputs, so a passthrough float frame keeps its values outside it and a
// gain of zero returns the answer exactly. A non-finite answer becomes what the model was shown.
RA_FN float ReapplyChannel(float answer, float shown, float gain)
{
    const float base = isfinite(answer) ? answer : (isfinite(shown) ? shown : 0.0f);
    const float from = isfinite(shown) ? shown : base;
    const float lo = min(0.0f, min(base, from));
    const float hi = max(1.0f, max(base, from));
    return clamp(base + gain * (base - from), lo, hi);
}

#endif // DLSSNR_REAPPLY_RULE_H
