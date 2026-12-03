// Per-pixel picture-adjustment rule shared by dlssnr_post_adjust.hlsl and tests/nr-post-adjust.
// See docs/dlssnr/design/post-adjust.md.
//
// The maths is janblade's OptiScaler-F5-DLSSNR-Multipass picture adjustments
// (OptiScaler/dlssnr/DlssNr_LutCustom.h, commits f55f63d9, 8ec26641, ba4d1e97, e742ff73; GPL-3.0,
// https://github.com/janblade/OptiScaler-F5-DLSSNR-Multipass), reduced to its adjustment kernel only:
// the LUT stack, the worker-thread lattice bake and the parallel custom-LUT path are not ported. The
// kernel works on light relative to the frame's white (1.0 = paper white), which Retoque reaches by
// decoding the composed output per its colour policy: display sRGB for a tone-mapped/SDR frame, and
// value / white point for a linear HDR frame (the value is then light in the frame's own units).
//
// Plain C/HLSL subset: define PA_FN (`inline` in C++, empty in HLSL) and PA_UNROLL (`[unroll]` in
// HLSL, empty in C++) before including this header. The includer also provides `float3`, `min`, `max`,
// `clamp`, `saturate`, `isfinite`, `abs`, `sign`, `pow`, `exp2` and `sqrt`.

#ifndef DLSSNR_POST_ADJUST_RULE_H
#define DLSSNR_POST_ADJUST_RULE_H

// BT.709 luminance weights, and the tone-curve pivot (mid grey's tone value is computed below).
PA_FN float PALuma(float3 v) { return 0.2126f * v.x + 0.7152f * v.y + 0.0722f * v.z; }

PA_FN float PASrgbEncode(float l)
{
    l = max(l, 0.0f);
    return l <= 0.0031308f ? l * 12.92f : 1.055f * pow(l, 1.0f / 2.4f) - 0.055f;
}

// Not clamped at 1: a tone value above white (an SDR pixel pushed over it by exposure) stays above it.
PA_FN float PASrgbDecode(float v)
{
    v = max(v, 0.0f);
    return v <= 0.04045f ? v / 12.92f : pow((v + 0.055f) / 1.055f, 2.4f);
}

// OkLab (Bjorn Ottosson), from linear BT.709 light; the cube root is sign-preserving so negative l/m/s
// stay negative.
PA_FN float3 PACbrtSigned(float3 v) { return sign(v) * pow(abs(v), 1.0f / 3.0f); }

PA_FN float3 PALinearToOklab(float3 c)
{
    const float3 lms = PACbrtSigned(float3(0.4122214708f * c.x + 0.5363325363f * c.y + 0.0514459929f * c.z,
                                           0.2119034982f * c.x + 0.6806995451f * c.y + 0.1073969566f * c.z,
                                           0.0883024619f * c.x + 0.2817188376f * c.y + 0.6299787005f * c.z));
    return float3(0.2104542553f * lms.x + 0.7936177850f * lms.y - 0.0040720468f * lms.z,
                  1.9779984951f * lms.x - 2.4285922050f * lms.y + 0.4505937099f * lms.z,
                  0.0259040371f * lms.x + 0.7827717662f * lms.y - 0.8086757660f * lms.z);
}

PA_FN float3 PAOklabToLinear(float3 lab)
{
    const float l = lab.x + 0.3963377774f * lab.y + 0.2158037573f * lab.z;
    const float m = lab.x - 0.1055613458f * lab.y - 0.0638541728f * lab.z;
    const float s = lab.x - 0.0894841775f * lab.y - 1.2914855480f * lab.z;
    const float l3 = l * l * l, m3 = m * m * m, s3 = s * s * s;
    return float3(4.0767416621f * l3 - 3.3077115913f * m3 + 0.2309699292f * s3,
                  -1.2684380046f * l3 + 2.6097574011f * m3 - 0.3413193965f * s3,
                  -0.0041960863f * l3 - 0.7034186147f * m3 + 1.7076147010f * s3);
}

// Chroma times `factor` in OkLab (hue angle and OkLab lightness kept). More colour is eased into the
// edge of the primaries (a soft limit, within a small margin lifted by white), so the picture never
// needs a per-channel clip.
PA_FN float3 PAScaleChromaAt(float3 lab, float f) { return PAOklabToLinear(float3(lab.x, lab.y * f, lab.z * f)); }

PA_FN bool PAScaleChromaInside(float3 lab, float noise, float f)
{
    const float3 t = PAScaleChromaAt(lab, f);
    return min(min(t.x, t.y), t.z) >= -noise;
}

PA_FN float3 PAScaleChroma(float3 c, float factor)
{
    const float3 lab = PALinearToOklab(c);
    // "Inside the primaries" with a margin of 2% of the brightest channel (lifted back to 0 below), so a
    // colour on the edge still has room instead of the room jumping from none to a lot across the edge.
    const float noise = 0.02f * max(max(max(c.x, c.y), c.z), 1e-6f);

    float f = factor;
    if (factor > 1.0f)
    {
        // More colour: eased into the edge of the primaries instead of stopping hard at it. The largest
        // factor still inside, searched up to twice the one asked for, and a soft minimum of the two.
        float good = 1.0f, bad = 2.0f * factor;
        if (PAScaleChromaInside(lab, noise, bad))
            good = bad;
        else
            for (int i = 0; i < 12; ++i)
            {
                const float mid = 0.5f * (good + bad);
                if (PAScaleChromaInside(lab, noise, mid))
                    good = mid;
                else
                    bad = mid;
            }
        const float want = factor - 1.0f, room = good - 1.0f;
        f = room <= 0.0f ? 1.0f : 1.0f + want * room / pow(pow(want, 4.0f) + pow(room, 4.0f), 0.25f);
    }
    else if (!PAScaleChromaInside(lab, noise, f))
    {
        // Less colour leaving the primaries (rare): the nearest factor inside, toward 1.
        float good = 1.0f, bad = f;
        for (int i = 0; i < 12; ++i)
        {
            const float mid = 0.5f * (good + bad);
            if (PAScaleChromaInside(lab, noise, mid))
                good = mid;
            else
                bad = mid;
        }
        f = good;
    }

    // Within the margin a channel may land a little below 0: lifted by adding that much white to all
    // three (keeps the hue better than clipping the one channel).
    const float3 scaled = PAScaleChromaAt(lab, f);
    const float lift = max(-min(min(scaled.x, scaled.y), scaled.z), 0.0f);
    return float3(max(scaled.x + lift, 0.0f), max(scaled.y + lift, 0.0f), max(scaled.z + lift, 0.0f));
}

// The tone curves on t in 0..1, in the order they apply. Each keeps t = 0 and t = 1 (brightness moves
// 0) and is monotonic over the whole range of its control; above 1 (an SDR pixel over white) the value
// passes through.
PA_FN float PAToneCurve(float contrast, float gamma, float blacks, float whites, float brightness, float t, float pivot)
{
    if (t >= 1.0f)
        return t;
    t = max(t, 0.0f);

    // Contrast up: a power S around mid grey's tone value, slope 2^contrast there, 0 and 1 kept.
    // Contrast down: a cubic through 0, the pivot and 1, so the slope stays finite at black and white.
    if (contrast > 0.0f)
    {
        const float k = exp2(contrast);
        t = t < pivot ? pivot * pow(t / pivot, k) : 1.0f - (1.0f - pivot) * pow((1.0f - t) / (1.0f - pivot), k);
    }
    else if (contrast < 0.0f)
        t = t + 0.5f * contrast * t * (1.0f - t) * (t - pivot) / (pivot * (1.0f - pivot));

    // Gamma: + lifts the midtones.
    if (gamma != 0.0f)
        t = pow(t, exp2(-gamma));

    // Blacks and whites: a bump on the dark / bright tones, black and white kept. 0.81 = 0.12 * 27/4.
    if (blacks != 0.0f)
        t = t + blacks * 0.81f * t * (1.0f - t) * (1.0f - t);
    if (whites != 0.0f)
        t = t + whites * 0.81f * t * t * (1.0f - t);

    // Brightness down: the black level lowered by up to 0.2, white kept. Brightness up is per channel.
    if (brightness < 0.0f)
        t = max(t + 0.2f * brightness * (1.0f - t), 0.0f);

    return clamp(t, 0.0f, 1.0f);
}

// How much of a tone curve's change a tone value keeps. 1 on SDR, where white is the end of the
// picture. On linear HDR it eases to 0 between 0.6 and white, so every curve meets the light above
// white (left alone) with the same value and slope 1.
PA_FN float PAToneRoll(unsigned int linearHdr, float t)
{
    if (linearHdr == 0u)
        return 1.0f;
    const float s = clamp((t - 0.6f) / (1.0f - 0.6f), 0.0f, 1.0f);
    return 1.0f - s * s * (3.0f - 2.0f * s);
}

// Brightness up: the black level raised by up to 0.2 on each channel's tone value, white kept, as a
// TV's brightness does.
PA_FN float PABrightnessLift(float brightness, float t) { return t >= 1.0f ? t : t + 0.2f * brightness * (1.0f - t); }

// Temperature as white-balance gains on light: warm raises red and lowers blue, normalised so a grey
// keeps its luminance.
PA_FN float3 PATemperatureGains(float temperature)
{
    const float3 gains = float3(1.0f + 0.2f * temperature, 1.0f, 1.0f - 0.2f * temperature);
    const float y = PALuma(gains);
    return float3(gains.x / y, gains.y / y, gains.z / y);
}

// The adjustment kernel on light relative to white. `linearHdr` only changes the tone curves'
// roll-off near white; exposure, temperature and saturation work on light directly.
PA_FN float3 PostAdjustAdjustLight(float3 light, unsigned int linearHdr, float exposure, float brightness, float gamma,
                                   float blacks, float whites, float contrast, float temperature, float saturation)
{
    if (exposure != 0.0f)
    {
        const float gain = exp2(exposure);
        light = float3(light.x * gain, light.y * gain, light.z * gain);
    }

    if (temperature != 0.0f)
    {
        const float3 gains = PATemperatureGains(temperature);
        light = float3(light.x * gains.x, light.y * gains.y, light.z * gains.z);
    }

    if (saturation != 0.0f)
        light = PAScaleChroma(light, 1.0f + saturation);

    if (contrast != 0.0f || gamma != 0.0f || blacks != 0.0f || whites != 0.0f || brightness < 0.0f)
    {
        // The tone value is the pixel's luminance, so a colour and a grey of the same luminance move
        // together; the result is one ratio on all channels (hue and saturation hold), capped where
        // brightening would take a channel past white (on linear HDR a channel already above paper
        // white is not brightened at all).
        const float y = PALuma(light);
        const float t = PASrgbEncode(y);
        if (t < 1.0f && y > 1e-7f)
        {
            const float pivot = PASrgbEncode(0.18f);
            const float t2 =
                t + (PAToneCurve(contrast, gamma, blacks, whites, brightness, t, pivot) - t) * PAToneRoll(linearHdr, t);
            float ratio = PASrgbDecode(t2) / y;
            if (ratio > 1.0f)
            {
                const float m = max(max(light.x, light.y), light.z);
                ratio = min(ratio, m > 1.0f ? 1.0f : 1.0f / m);
            }
            light = float3(light.x * ratio, light.y * ratio, light.z * ratio);
        }
    }

    if (brightness > 0.0f)
    {
        const float tx = PASrgbEncode(light.x);
        const float ty = PASrgbEncode(light.y);
        const float tz = PASrgbEncode(light.z);
        light = float3(PASrgbDecode(tx + (PABrightnessLift(brightness, tx) - tx) * PAToneRoll(linearHdr, tx)),
                       PASrgbDecode(ty + (PABrightnessLift(brightness, ty) - ty) * PAToneRoll(linearHdr, ty)),
                       PASrgbDecode(tz + (PABrightnessLift(brightness, tz) - tz) * PAToneRoll(linearHdr, tz)));
    }

    return float3(isfinite(light.x) ? light.x : 0.0f, isfinite(light.y) ? light.y : 0.0f,
                  isfinite(light.z) ? light.z : 0.0f);
}

// A control below this counts as 0 (a slider dragged back to the middle lands within float noise of
// it); NaN counts as 0 too.
PA_FN bool PostAdjustNeutral(float exposure, float brightness, float gamma, float blacks, float whites, float contrast,
                             float temperature, float saturation)
{
    const float eps = 1e-4f;
    return !(abs(exposure) > eps) && !(abs(brightness) > eps) && !(abs(gamma) > eps) && !(abs(blacks) > eps) &&
           !(abs(whites) > eps) && !(abs(contrast) > eps) && !(abs(temperature) > eps) && !(abs(saturation) > eps);
}

// One output value through the adjustments, back in the output's own encoding. `linearHdr` 0 reads the
// value as display sRGB (white = 1.0); 1 reads it as linear light divided by `whitePoint`. With every
// control neutral the input is returned bit for bit: no decode/encode round trip.
PA_FN float3 PostAdjustApply(float3 v, unsigned int linearHdr, float whitePoint, float exposure, float brightness,
                             float gamma, float blacks, float whites, float contrast, float temperature,
                             float saturation)
{
    if (PostAdjustNeutral(exposure, brightness, gamma, blacks, whites, contrast, temperature, saturation))
        return v;

    float3 light;
    if (linearHdr != 0u)
    {
        const float wp = whitePoint > 1e-6f ? whitePoint : 1.0f;
        light = float3(v.x / wp, v.y / wp, v.z / wp);
    }
    else
    {
        light = float3(PASrgbDecode(clamp(v.x, 0.0f, 1.0f)), PASrgbDecode(clamp(v.y, 0.0f, 1.0f)),
                       PASrgbDecode(clamp(v.z, 0.0f, 1.0f)));
    }

    light = PostAdjustAdjustLight(light, linearHdr, exposure, brightness, gamma, blacks, whites, contrast, temperature,
                                  saturation);

    if (linearHdr != 0u)
    {
        const float wp = whitePoint > 1e-6f ? whitePoint : 1.0f;
        return float3(light.x * wp, light.y * wp, light.z * wp);
    }

    // Light above white is scaled down by the peak channel (one scalar: the hue holds where a
    // per-channel clip would turn it).
    const float m = max(max(light.x, light.y), light.z);
    const float scale = m > 1.0f ? 1.0f / m : 1.0f;
    return float3(PASrgbEncode(min(light.x * scale, 1.0f)), PASrgbEncode(min(light.y * scale, 1.0f)),
                  PASrgbEncode(min(light.z * scale, 1.0f)));
}

#endif // DLSSNR_POST_ADJUST_RULE_H