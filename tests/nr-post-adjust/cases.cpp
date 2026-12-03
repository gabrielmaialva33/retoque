#include <dlssnr/DlssNr_PostAdjust.h>

#include <cassert>
#include <cmath>
#include <cstring>
#include <limits>

namespace
{
namespace PA = DlssNr::PostAdjust;
using F3 = PA::Reference::float3;

bool BitEqual(float a, float b)
{
    uint32_t ua = 0, ub = 0;
    std::memcpy(&ua, &a, sizeof(float));
    std::memcpy(&ub, &b, sizeof(float));
    return ua == ub;
}

bool Near(float a, float b, float eps = 1e-5f) { return std::abs(a - b) <= eps; }

bool Near3(const F3& a, const F3& b, float eps = 1e-5f)
{
    return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps);
}

PA::Params NeutralParams() { return PA::Params {}; }

F3 Apply(const F3& v, unsigned int linearHdr, float whitePoint, const PA::Params& p)
{
    return PA::Reference::PostAdjustApply(v, linearHdr, whitePoint, p.Exposure, p.Brightness, p.Gamma, p.Blacks,
                                          p.Whites, p.Contrast, p.Temperature, p.Saturation);
}

// OkLab hue angle of linear light, in radians.
float HueAngle(const F3& linear)
{
    const F3 lab = PA::Reference::PALinearToOklab(linear);
    return std::atan2(lab.z, lab.y);
}
} // namespace

int main()
{
    // 1. Neutral and clamp policy.
    {
        const PA::Params zero {};
        assert(PA::IsNeutral(zero));
        assert(!PA::Requested(zero));

        const PA::Params nanParams { std::numeric_limits<float>::quiet_NaN(), 0, 0, 0, 0, 0, 0, 0 };
        assert(PA::IsNeutral(nanParams)); // NaN counts as 0

        const PA::Params tiny { 5e-5f, 0, 0, 0, 0, 0, 0, 0 }; // below 1e-4
        assert(PA::IsNeutral(tiny));

        const PA::Params on { 0.2f, 0, 0, 0, 0, 0, 0, 0 };
        assert(!PA::IsNeutral(on));
        assert(PA::Requested(on));

        const PA::Params over { 99.0f, -99.0f, 0, 0, 0, 0, 0, 0 };
        const PA::Params clamped = PA::Clamp(over);
        assert(clamped.Exposure == PA::kExposureMax);
        assert(clamped.Brightness == -PA::kControlMax);

        const PA::Params clampedNan = PA::Clamp(nanParams);
        assert(clampedNan.Exposure == 0.0f);
    }

    // 2. Neutral = identity, bit for bit, on both decodes (no decode/encode round trip).
    {
        const F3 v(0.1234567f, 0.5f, 0.9876543f);
        const F3 sdr = Apply(v, 0u, 1.0f, NeutralParams());
        assert(BitEqual(sdr.x, v.x) && BitEqual(sdr.y, v.y) && BitEqual(sdr.z, v.z));

        const F3 linear(0.5f, 1.25f, 2.0f);
        const F3 hdr = Apply(linear, 1u, 2.0f, NeutralParams());
        assert(BitEqual(hdr.x, linear.x) && BitEqual(hdr.y, linear.y) && BitEqual(hdr.z, linear.z));
    }

    // 3. Exposure on linear HDR: +1 EV doubles light relative to white.
    {
        PA::Params p {};
        p.Exposure = 1.0f;
        const F3 in(0.18f, 0.18f, 0.18f);
        const F3 out = Apply(in, 1u, 1.0f, p);
        assert(Near3(out, F3(0.36f, 0.36f, 0.36f)));
    }

    // 4. Temperature keeps a grey's luminance (normalised white-balance gains).
    {
        PA::Params p {};
        p.Temperature = 0.5f;
        const F3 in(0.5f, 0.5f, 0.5f);
        const F3 out = Apply(in, 1u, 1.0f, p);
        const float before = PA::Reference::PALuma(in);
        const float after = PA::Reference::PALuma(out);
        assert(Near(before, after));
        // And it is warmer: red up, blue down.
        assert(out.x > out.y && out.y > out.z);
    }

    // 5. Saturation keeps the hue (OkLab hue angle) and -1 goes grey.
    {
        PA::Params up {};
        up.Saturation = 0.6f;
        const F3 colour(0.5f, 0.3f, 0.2f);
        const F3 more = Apply(colour, 1u, 1.0f, up);
        assert(Near(HueAngle(colour), HueAngle(more), 1e-4f));

        PA::Params grey {};
        grey.Saturation = -1.0f;
        const F3 out = Apply(colour, 1u, 1.0f, grey);
        const float luma = PA::Reference::PALuma(out);
        assert(Near(out.x, luma) && Near(out.y, luma) && Near(out.z, luma));
    }

    // 6. White cap: contrast up brightens a saturated pixel only to paper white -- the peak channel is capped at
    // 1.0 by one ratio on all channels, so the hue holds and nothing is clipped.
    {
        PA::Params p {};
        p.Contrast = 1.0f;
        const F3 in(0.9f, 0.1f, 0.1f); // light, peak 0.9 below white; luminance ~0.27 is brightened by contrast up
        const F3 out = Apply(in, 1u, 1.0f, p);
        assert(Near(out.x, 1.0f)); // the peak reached exactly white, not past it
        assert(out.y > in.y && out.z > in.z);
        // One ratio on all channels: the chromatic direction is unchanged.
        assert(Near(out.y / out.x, in.y / in.x, 1e-5f));
        assert(Near(out.z / out.x, in.z / in.x, 1e-5f));
    }

    // 7. HDR highlights: a linear-HDR pixel whose peak channel is above paper white is not brightened by the tone
    // curves (the cap holds it at 1.0 ratio), and white / above-white luminance is left alone.
    {
        PA::Params p {};
        p.Contrast = 1.0f;
        const F3 above(1.5f, 0.1f, 0.1f); // peak 1.5 > 1, luminance ~0.4 < 1: the tone curve would brighten it
        const F3 out = Apply(above, 1u, 1.0f, p);
        assert(BitEqual(out.x, above.x) && BitEqual(out.y, above.y) && BitEqual(out.z, above.z));

        const F3 white(1.0f, 1.0f, 1.0f);
        assert(Near3(Apply(white, 1u, 1.0f, p), white));

        const F3 super(2.0f, 2.0f, 2.0f);
        assert(Near3(Apply(super, 1u, 1.0f, p), super));
    }

    // 8. Tone roll meets the untouched highlights with slope 1: a linear-HDR pixel just below paper white changes less
    // than one at mid tone, for the same control.
    {
        PA::Params p {};
        p.Contrast = 1.0f;
        const F3 mid(0.3f, 0.3f, 0.3f);          // tone value ~0.55, below the roll band: full effect
        const F3 justBelow(0.85f, 0.85f, 0.85f); // tone value ~0.93, inside the roll band
        const F3 midOut = Apply(mid, 1u, 1.0f, p);
        const F3 lowOut = Apply(justBelow, 1u, 1.0f, p);
        const float midChange = std::abs(midOut.x - mid.x);
        const float lowChange = std::abs(lowOut.x - justBelow.x);
        assert(lowChange < midChange);
    }

    // 9. Saturation gamut search: a very saturated colour pushed further is only taken as far as it stays inside the
    // primaries -- no channel goes negative (which would turn the hue) -- and the hue is approximately kept by the
    // soft limit.
    {
        PA::Params p {};
        p.Saturation = 1.0f;
        const F3 sat(0.8f, 0.05f, 0.02f);
        const F3 out = Apply(sat, 1u, 1.0f, p);
        assert(out.x >= -1e-5f && out.y >= -1e-5f && out.z >= -1e-5f);
        assert(std::abs(HueAngle(sat) - HueAngle(out)) < 0.05f);
    }

    // 10. Brightness up raises the black level per channel (black becomes grey), white stays.
    {
        PA::Params p {};
        p.Brightness = 1.0f;
        const F3 black(0.0f, 0.0f, 0.0f);
        const F3 out = Apply(black, 0u, 1.0f, p);
        assert(out.x > 0.0f && out.y > 0.0f && out.z > 0.0f);

        const F3 white(1.0f, 1.0f, 1.0f);
        assert(Near3(Apply(white, 0u, 1.0f, p), white));
    }

    return 0;
}