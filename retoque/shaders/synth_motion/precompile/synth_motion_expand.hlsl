// OptiScaler synthesized-motion estimator: the last pass, ours (not FidelityFX code).
//
// Expands the level-0 optical flow -- one vector per 8x8 block of the colour, in colour pixels --
// into one R16G16_FLOAT vector per colour pixel, the output contract in shaders/synth_motion/README.md
// and docs/dlssnr/design/synthesized-motion.md §4:
//   .rg = displacement from the current frame to the previous one, in colour pixels, +x right, +y down
//         (prev = cur + mv, the DLSS/FSR convention).
// FFX's flow already has exactly that meaning and those units: the search looks for the current
// frame's block in the previous frame's luma, and stores where it found it relative to the block
// (ffx_opticalflow_compute_optical_flow_v5.h: newVector = currentVector + minSadCoord, the offset into
// the SECOND image, which is the previous frame). Level 0 is the colour's own resolution. So the
// reconstruction is bilinear between block centres, with no sign or unit conversion.
//
// Then one choice per pixel, between that vector, zero and the vectors of the blocks around it
// (synthesized-motion.md, "Static overlays" and "Candidates from the blocks around").
// A thin static overlay -- a crosshair arm, a HUD stroke -- covers a small part of its block, the
// moving world decides the block's vector, and without this the overlay is handed the camera's motion
// and frame generation drags it along (Generation Zero, 2026-09-28). The scene beside the overlay has the
// opposite problem: its blend is pulled toward zero by the blocks the overlay decided. Every hypothesis is
// scored on the level-0 luma pair over the 3x3 around the pixel, weighted 1-2-1 by 1-2-1:
//   S(c) = sum w * |cur(p + o) - prev(p + o + round(c))|
// and the cheapest replaces v only when 2 * S(c) + 64 < S(v): it must leave under half of v's error and be
// at least 4 levels better on average. A tie -- flat content, a line along the motion, noise -- keeps v,
// so a moving scene is never frozen; between candidates a tie goes to zero, then to the nearer listed. The
// blocks are tried only where they disagree, so a uniform pan pays for zero alone. round() here takes halves
// away from zero, so every vector of half a pixel or more is tested. Nothing is tested where p + round(v)
// leaves the frame (content entering at the border has nothing to compare).
//
// gZero forces zeros (the estimator has no trustworthy field this frame). FFX already writes zero
// vectors on a scene change and on the first frames after a reset, so this is belt and braces.

#if defined(VK_MODE)
// One push constant block, and storage images of named formats (nr-vulkan-present-host.md, "Stage 5").
struct SynthMotionExpandConstants
{
    uint2 gExtent;
    uint2 gFlowSize;
    uint gZero;
    uint3 gPad;
};
[[vk::push_constant]] SynthMotionExpandConstants gExpand;
#define gExtent gExpand.gExtent
#define gFlowSize gExpand.gFlowSize
#define gZero gExpand.gZero
#define SM_VK_FORMAT(format) [[vk::image_format(format)]]
#else
cbuffer SynthMotionExpand : register(b0)
{
    uint2 gExtent;   // colour extent
    uint2 gFlowSize; // level-0 flow texture extent (ceil(extent / 8))
    uint gZero;
    uint3 gPad;
};
#define SM_VK_FORMAT(format)
#endif

SM_VK_FORMAT("rg16i") RWTexture2D<int2> r_flow : register(u0);
SM_VK_FORMAT("rg16f") RWTexture2D<float2> rw_motion : register(u1);
// Level-0 luma, R8_UINT at the colour extent, read through UAVs like every internal texture of the
// estimator (synth_motion_callbacks.h). u2 is this frame's, u3 the previous frame's.
SM_VK_FORMAT("r8ui") RWTexture2D<uint> r_luma : register(u2);
SM_VK_FORMAT("r8ui") RWTexture2D<uint> r_luma_previous : register(u3);

// 4 levels of mean absolute difference, over weights that sum to 16.
static const uint kZeroFloor = 64;

// The group's 8x8 pixels and a 1 px apron, of both frames: the 3x3 taps at the same position come from
// here, 2 loads per thread instead of 18. The displaced taps differ per pixel and stay texture loads.
groupshared uint gsCurrent[10][10];
groupshared uint gsPrevious[10][10];
// The vectors of the group's own block and the eight around it.
groupshared int2 gsFlow[9];

uint DisplacedCost(int2 pixel, uint2 tid, int2 d, int2 last)
{
    uint sum = 0;

    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            const uint w = uint((2 - abs(x)) * (2 - abs(y)));
            const int current = int(gsCurrent[tid.y + 1 + y][tid.x + 1 + x]);
            const int2 at = clamp(pixel + d + int2(x, y), int2(0, 0), last);
            sum += w * uint(abs(current - int(r_luma_previous[at])));
        }
    }

    return sum;
}

uint StillCost(uint2 tid)
{
    uint sum = 0;

    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            const uint w = uint((2 - abs(x)) * (2 - abs(y)));
            const uint2 tile = tid + uint2(1 + x, 1 + y);
            sum += w * uint(abs(int(gsCurrent[tile.y][tile.x]) - int(gsPrevious[tile.y][tile.x])));
        }
    }

    return sum;
}

[numthreads(8, 8, 1)]
void CS(uint2 id : SV_DispatchThreadID, uint2 gid : SV_GroupID, uint2 tid : SV_GroupThreadID, uint gi : SV_GroupIndex)
{
    // Uniform over the dispatch, so the whole group leaves before the barrier together.
    if (gZero != 0)
    {
        if (all(id < gExtent))
            rw_motion[id] = float2(0.0f, 0.0f);
        return;
    }

    const int2 last = int2(gExtent) - 1;
    const int2 apron = int2(gid * 8) - 1;
    for (uint i = gi; i < 100; i += 64)
    {
        const int2 at = clamp(apron + int2(i % 10, i / 10), int2(0, 0), last);
        gsCurrent[i / 10][i % 10] = r_luma[at];
        gsPrevious[i / 10][i % 10] = r_luma_previous[at];
    }
    const int2 hi = int2(gFlowSize) - 1;
    if (gi < 9)
        gsFlow[gi] = r_flow[clamp(int2(gid) + int2(gi % 3, gi / 3) - 1, int2(0, 0), hi)];
    GroupMemoryBarrierWithGroupSync();

    if (any(id >= gExtent))
        return;

    // Block centres sit at 8 * b + 4 - 0.5 in pixel-centre coordinates.
    const float2 p = (float2(id) + 0.5f) / 8.0f - 0.5f;
    const int2 b0 = int2(floor(p));
    const float2 f = p - float2(b0);

    // The four blocks around the pixel are among the nine around its own.
    const int2 corner = b0 - int2(gid) + 1;
    const int first = corner.y * 3 + corner.x;
    const float2 v00 = float2(gsFlow[first]);
    const float2 v10 = float2(gsFlow[first + 1]);
    const float2 v01 = float2(gsFlow[first + 3]);
    const float2 v11 = float2(gsFlow[first + 4]);

    float2 v = lerp(lerp(v00, v10, f.x), lerp(v01, v11, f.x), f.y);

    // Halves away from zero: round() is half to even, so a 1/16 blend weight toward a camera block,
    // (-0.5, -0.5), rounded to no displacement and was never tested (harness, 2026-09-28).
    const int2 pixel = int2(id);
    const int2 d = int2(sign(v)) * int2(floor(abs(v) + 0.5f));
    const int2 target = pixel + d;

    if (all(target >= 0) && all(target <= last))
    {
        bool agree = true;
        for (uint n = 1; n < 9; ++n)
            agree = agree && all(gsFlow[n] == gsFlow[0]);

        if (any(d != 0) || !agree)
        {
            const uint still = StillCost(tid);
            const uint own = any(d != 0) ? DisplacedCost(pixel, tid, d, last) : still;
            uint best = still;
            int2 choice = int2(0, 0);

            // Under the floor nothing can replace v, so nothing else is read.
            if (!agree && own > kZeroFloor)
            {
                for (uint c = 0; c < 9; ++c)
                {
                    const int2 candidate = gsFlow[c];
                    const int2 to = pixel + candidate;

                    bool seen = all(candidate == 0) || any(to < 0) || any(to > last);
                    for (uint k = 0; k < c; ++k)
                        seen = seen || all(gsFlow[k] == candidate);

                    if (seen)
                        continue;

                    const uint cost = DisplacedCost(pixel, tid, candidate, last);
                    if (cost < best)
                    {
                        best = cost;
                        choice = candidate;
                    }
                }
            }

            if (2 * best + kZeroFloor < own)
                v = float2(choice);
        }
    }

    rw_motion[id] = v;
}
