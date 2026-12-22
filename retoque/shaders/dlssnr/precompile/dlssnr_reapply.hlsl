// Repeats the last model pass's change instead of running the model again (D3D12).
// docs/dlssnr/design/2026-12-22-reapply-pass.md; per-pixel math in dlssnr_reapply_rule.h.
//
// Build (from retoque/shaders/dlssnr/precompile, dxc under the msvc-wine prefix lock on Linux):
//   dxc -T cs_6_0 -E CSMain -O3 -Qstrip_debug -Qstrip_reflect -Fo DlssNr_Reapply_Shader.cso dlssnr_reapply.hlsl
//   python3 ../../../../OptiScaler/shaders/shader_tools/create_header.py DlssNr_Reapply_Shader.cso DlssNr_Reapply_Shader.h DlssNr_Reapply_cso

Texture2D<float4> gAnswer : register(t0); // what the last model pass returned
Texture2D<float4> gShown : register(t1);  // what that pass was shown
RWTexture2D<float4> gOut : register(u0);

cbuffer Params : register(b0)
{
    uint gWidth;
    uint gHeight;
    float gGain; // passes in the run times ReapplyGain
};

#define RA_FN
#include "dlssnr_reapply_rule.h"

[numthreads(8, 8, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= gWidth || id.y >= gHeight)
        return;

    const float4 answer = gAnswer.Load(int3(id.xy, 0));
    const float4 shown = gShown.Load(int3(id.xy, 0));
    const float alpha = isfinite(answer.a) ? answer.a : (isfinite(shown.a) ? shown.a : 1.0);
    gOut[id.xy] = float4(ReapplyChannel(answer.r, shown.r, gGain), ReapplyChannel(answer.g, shown.g, gGain),
                         ReapplyChannel(answer.b, shown.b, gGain), alpha);
}
