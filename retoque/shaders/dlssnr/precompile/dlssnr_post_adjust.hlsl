// Post-NR picture adjustments (D3D12): a display colour grade over the composed output.
// docs/dlssnr/design/post-adjust.md; per-pixel math in dlssnr_post_adjust_rule.h.
//
// One read, one write, no sampler: the composed output is read as a shader resource and the graded
// result is written to a same-format scratch, which the caller copies back over the output. The caller
// dispatches this only while some control is off neutral, so the off path records nothing.
//
// Build (from retoque/shaders/dlssnr/precompile, native Linux dxc):
//   dxc -T cs_6_0 -E CSMain -O3 -Qstrip_debug -Qstrip_reflect -Fo DlssNr_PostAdjust_Shader.cso dlssnr_post_adjust.hlsl
//   python3 ../../../../OptiScaler/shaders/shader_tools/create_header.py DlssNr_PostAdjust_Shader.cso DlssNr_PostAdjust_Shader.h DlssNr_PostAdjust_cso

Texture2D<float4> gIn : register(t0);
RWTexture2D<float4> gOut : register(u0);

cbuffer Params : register(b0)
{
    uint gWidth;
    uint gHeight;
    uint gLinearHdr; // 0 display sRGB (white = 1.0), 1 linear light (white = gWhitePoint)
    float gWhitePoint;
    float gExposure;
    float gBrightness;
    float gGamma;
    float gBlacks;
    float gWhites;
    float gContrast;
    float gTemperature;
    float gSaturation;
};

#define PA_FN
#define PA_UNROLL [unroll]
#include "dlssnr_post_adjust_rule.h"

[numthreads(8, 8, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= gWidth || id.y >= gHeight)
        return;

    const float4 src = gIn.Load(int3(id.xy, 0));
    const float3 graded = PostAdjustApply(src.rgb, gLinearHdr, gWhitePoint, gExposure, gBrightness, gGamma, gBlacks,
                                          gWhites, gContrast, gTemperature, gSaturation);
    gOut[id.xy] = float4(graded, src.a);
}