// LSFG 4's first stage, one pyramid level per dispatch: level 0 is the presented frame at the flow scale, every other
// one the 2x2 average of the level above it. Ours, because lsfg-vk.dll has no such stage (LsfgGraph4.h).
// The registers follow the DLL's converted shaders: binding N is register 0 of space N, samplers in space 3.
//
//   dxc -T cs_6_0 -E main -O3 -Fo Lsfg4_Pyramid_Shader.cso lsfg4_pyramid.hlsl
//   python3 ../../../OptiScaler/shaders/shader_tools/create_header.py Lsfg4_Pyramid_Shader.cso \
//       Lsfg4_Pyramid_Shader.h Lsfg4_Pyramid_cso

cbuffer Frame : register(b0, space0)
{
    float timestamp;
    uint sourceIndex;
    uint advancedColorKind;
    uint hdrSupport;
    float resolutionInvScale;
    float uiThreshold;
};

cbuffer Pass : register(b1, space0)
{
    uint special;
    uint level;
};

SamplerState Clamp : register(s0, space3);
Texture2DArray<float4> Above : register(t0, space200);
RWTexture2D<float4> Level : register(u0, space201);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint2 size;
    Level.GetDimensions(size.x, size.y);
    if (any(id.xy >= size))
        return;

    uint2 from;
    uint layers;
    Above.GetDimensions(from.x, from.y, layers);

    float3 color;
    if (level > 0)
    {
        const uint2 last = from - 1; // an odd edge repeats its last texel
        const uint2 a = min(id.xy * 2, last);
        const uint2 b = min(id.xy * 2 + 1, last);
        color = (Above.Load(uint4(a, 0, 0)).rgb + Above.Load(uint4(b.x, a.y, 0, 0)).rgb +
                 Above.Load(uint4(a.x, b.y, 0, 0)).rgb + Above.Load(uint4(b, 0, 0)).rgb) * 0.25;
    }
    else
    {
        const uint slice = sourceIndex % 2;
        if (all(from == size))
        {
            color = Above.Load(uint4(id.xy, slice, 0)).rgb;
        }
        else
        {
            // Four bilinear taps a quarter of the footprint from its centre: a box filter at 0.5 and 0.25.
            const float2 centre = (id.xy + 0.5) / size;
            const float2 step = 0.25 / size;
            color = 0;
            for (int i = 0; i < 4; ++i)
            {
                const float2 side = float2(i & 1 ? 1 : -1, i & 2 ? 1 : -1);
                color += Above.SampleLevel(Clamp, float3(centre + side * step, slice), 0).rgb * 0.25;
            }
        }
    }
    Level[id.xy] = float4(color, 1); // the frame's alpha carries no picture
}
