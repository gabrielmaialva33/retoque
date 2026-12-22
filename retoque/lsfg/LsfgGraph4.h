#pragma once

// The LSFG 4 pass graph as plain data, in LsfgGraph.h's types and with no D3D12 in sight (tests/lsfg-integration).
//
// Provenance. The structure is MAKO 5.9.0's engine/mako-backend/src/shaderchains/lsfg40.cpp (GPL-3.0-or-later,
// Eugenio Segala and contributors, Licenses/MAKO_ATTRIBUTION.txt). Which resource id of the user's lsfg-vk.dll has
// which role is our inference from the shaders' own interfaces; the images each pass needs were checked by binding
// nothing else and comparing the frames byte for byte (tools/lsfg-study/lsfg4).
//
// Unlike 3.1, almost all of the work happens once per real frame, both motion directions included; a generated frame
// is one dispatch. And one binding number names different arrays in different passes, so each pass carries its own
// tables instead of sharing Graph::pools.

#include <lsfg/LsfgGraph.h>

#include <array>

namespace Lsfg
{

constexpr uint32_t kFirstLsfg4 = 101; // resource ids 101..133 of lsfg-vk.dll
constexpr uint32_t kLastLsfg4 = 133;
constexpr uint32_t kPyramid4 = 100; // ours (precompile/lsfg4_pyramid.hlsl): the DLL has no first stage and no id 100
constexpr uint32_t kLevels4 = 10;   // array lengths the shaders declare
constexpr uint32_t kRefined4 = 3;
constexpr uint32_t kPyramidSource4 = 200;
constexpr uint32_t kPyramidLevel4 = 201;
constexpr uint32_t kOutputBinding4 = 109;

inline bool IsLsfg4(uint32_t rid) { return rid >= kPyramid4 && rid <= kLastLsfg4; }

struct GroupSize
{
    uint32_t x;
    uint32_t y;
};

inline GroupSize GroupSizeOf4(uint32_t rid)
{
    if (rid == 102 || rid == 103)
        return { 16, 16 };
    return rid >= 115 ? GroupSize { 8, 4 } : GroupSize { 8, 8 };
}

// As CbuffersOf, from the 33 modules' own reflection.
inline CbufferUse CbuffersOf4(uint32_t rid)
{
    switch (rid)
    {
    case 103:
    case 110:
        return { true, false };
    case kPyramid4:
    case 106:
    case 107:
    case 108:
    case 109:
    case 115:
    case 122:
    case 128:
        return { true, true };
    case 101:
    case 102:
    case 111:
    case 112:
    case 113:
    case 114:
        return { false, false };
    default:
        return { false, true };
    }
}

// The deepest level still spans two texels one level further down.
inline uint32_t LevelCount4(uint32_t flowWidth, uint32_t flowHeight)
{
    const uint32_t shorter = std::min(flowWidth, flowHeight);
    uint32_t levels = kLevels4;
    while (levels > 1 && ((shorter + (1u << (levels + 1)) - 1) >> (levels + 1)) < 2)
        --levels;
    return levels;
}

inline bool BuildGraph4(uint32_t width, uint32_t height, float flow, Graph& g, std::string& error)
{
    g = {};

    if (width < 64 || height < 64 || width > 16384 || height > 16384)
    {
        error = "frame size outside 64..16384";
        return false;
    }
    if (!(flow >= 0.25f && flow <= 1.0f))
    {
        error = "flow scale outside 0.25..1.0";
        return false;
    }

    const uint32_t fw = uint32_t(float(width) * flow);
    const uint32_t fh = uint32_t(float(height) * flow);
    if (fw < 64 || fh < 64)
    {
        error = "flow-scaled size below 64 on an axis";
        return false;
    }

    g.flowWidth = fw;
    g.flowHeight = fh;
    g.outputBinding = kOutputBinding4;

    const uint32_t levels = LevelCount4(fw, fh);
    const uint32_t refinedLevels = std::min(kRefined4, levels);

    auto up = [](uint32_t size, uint32_t level) { return std::max(1u, (size + (1u << level) - 1) >> level); };
    auto image = [&](uint32_t w, uint32_t h, uint32_t layers, ImageFormat format)
    {
        g.images.push_back({ w, h, layers, format });
        return uint32_t(g.images.size() - 1);
    };
    auto at = [&](uint32_t level, uint32_t layers, ImageFormat format = ImageFormat::Rgba8)
    { return image(up(fw, level), up(fh, level), layers, format); };

    // A binding: an array of `count` descriptors with `id` at `slot` and nothing in the others. kNoImage at a slot
    // is a level that does not exist (the shader then reads zeros).
    auto bind = [](uint32_t binding, bool uav, uint32_t count, uint32_t slot, uint32_t id,
                   ImageFormat format = ImageFormat::Rgba8)
    {
        GraphTable t { binding, uav, format, std::vector<uint32_t>(count, kNoImage) };
        if (id != kNoImage)
            t.images[slot] = id;
        return t;
    };
    auto read = [&](uint32_t binding, uint32_t count, uint32_t slot, uint32_t id)
    { return bind(binding, false, count, slot, id); };
    auto write = [&](uint32_t binding, uint32_t count, uint32_t slot, uint32_t id,
                     ImageFormat format = ImageFormat::Rgba8) { return bind(binding, true, count, slot, id, format); };

    auto pass = [&](std::vector<GraphPass>& dst, uint32_t rid, uint32_t w, uint32_t h, std::vector<GraphTable> tables,
                    uint32_t special = 0, uint32_t index = 0, uint32_t order = 0)
    {
        const GroupSize group = GroupSizeOf4(rid);
        GraphPass p;
        p.rid = rid;
        p.index = index;
        p.special = special;
        p.order = order;
        p.groupsX = (w + group.x - 1) / group.x;
        p.groupsY = (h + group.y - 1) / group.y;
        for (const auto& t : tables)
            for (uint32_t id : t.images)
                if (id != kNoImage)
                    (t.uav ? p.writes : p.reads).push_back(id);
        p.tables = std::move(tables);
        dst.push_back(std::move(p));
    };
    auto sized = [&](uint32_t rid, uint32_t level, std::vector<GraphTable> tables, uint32_t special = 0,
                     uint32_t index = 0, uint32_t order = 0)
    { pass(g.pre, rid, up(fw, level), up(fh, level), std::move(tables), special, index, order); };

    g.source = image(width, height, 2, ImageFormat::Display);

    // The RGB pyramid: levels 0..6 ours, 7..9 by 101 in one dispatch.
    std::array<uint32_t, kLevels4> pyramid;
    pyramid.fill(kNoImage);
    for (uint32_t l = 0; l < levels; ++l)
        pyramid[l] = at(l, 1);
    for (uint32_t l = 0; l < std::min(levels, 7u); ++l)
        sized(kPyramid4, l,
              { read(kPyramidSource4, 1, 0, l == 0 ? g.source : pyramid[l - 1]),
                write(kPyramidLevel4, 1, 0, pyramid[l]) },
              0, l);
    if (levels > 7)
    {
        GraphTable deep = write(7, 3, 0, kNoImage);
        for (uint32_t l = 7; l < levels; ++l)
            deep.images[l - 7] = pyramid[l];
        sized(101, 6, { read(6, 7, 6, pyramid[6]), deep });
    }

    // Features per level. The last image holds this frame's and the previous one's (cb_SourceIndex % 2).
    std::array<uint32_t, kLevels4> edges {}, features {};
    for (uint32_t l = 0; l < levels; ++l)
    {
        const uint32_t a = at(l + 1, 2), b = at(l + 1, 2), c = at(l + 2, 4), d = at(l + 2, 4);
        edges[l] = at(l + 1, 4);
        features[l] = at(l + 2, 8);
        sized(104, l + 1,
              { read(6, 7, l, l < 7 ? pyramid[l] : kNoImage), read(8, 3, l - 7, l < 7 ? kNoImage : pyramid[l]),
                write(7, kLevels4, l, a) },
              0, l);
        sized(105, l + 1, { read(8, kLevels4, l, a), write(9, kLevels4, l, b) }, 0, l);
        sized(106, l + 1, { read(8, kLevels4, l, a), read(10, kLevels4, l, b), write(11, kLevels4, l, edges[l]) }, 0,
              l);
        sized(107, l + 2, { read(12, kLevels4, l, edges[l]), write(13, kLevels4, l, c) }, 0, l);
        sized(108, l + 2, { read(12, kLevels4, l, edges[l]), read(14, kLevels4, l, c), write(15, kLevels4, l, d) }, 0,
              l);
        sized(109, l + 2, { read(16, kLevels4, l, d), write(17, kLevels4, l, features[l]) }, 0, l);
    }

    // The UI mask, with its running history: 111 reads what 114 wrote on the last real frame. Kept across a cut,
    // where the HUD usually stays.
    const uint32_t uiMask = at(1, 1, ImageFormat::R8), uiHistory = at(1, 1, ImageFormat::R16F);
    {
        const uint32_t a = at(1, 2), b = at(2, 2), c = at(2, 2), d = at(2, 2);
        sized(110, 1, { read(12, kLevels4, 0, edges[0]), write(19, 1, 0, a) });
        sized(111, 2, { read(20, 1, 0, a), read(30, 1, 0, uiHistory), write(21, 1, 0, b) });
        sized(112, 2, { read(22, 1, 0, b), write(23, 1, 0, c) });
        sized(113, 2, { read(24, 1, 0, c), write(25, 1, 0, d) });
        sized(114, 1,
              { read(26, 1, 0, d), write(27, 1, 0, uiMask, ImageFormat::R8),
                write(29, 1, 0, uiHistory, ImageFormat::R16F) });
    }

    // Motion both ways, coarse to fine, each direction on images of its own so that the two run side by side.
    struct Direction
    {
        uint32_t motion = kNoImage;
        uint32_t refined = kNoImage;
        uint32_t blend = kNoImage;
    };
    std::array<Direction, 2> finest;
    for (uint32_t order = 0; order < 2; ++order)
    {
        // `steps` passes: the first at the level's own size, the middle ones at half of it, the last back up.
        auto chain = [&](uint32_t rid, uint32_t steps, uint32_t binding, uint32_t level, uint32_t count, uint32_t slot,
                         uint32_t layers0, uint32_t layersN, std::vector<GraphTable> inputs, uint32_t special)
        {
            uint32_t previous = at(level + 2, layers0);
            inputs.push_back(write(binding, count, slot, previous));
            sized(rid, level + 2, std::move(inputs), special, slot, order);
            for (uint32_t j = 1; j < steps; ++j)
            {
                const uint32_t size = level + (j == steps - 1 ? 2 : 3);
                const uint32_t next = at(size, layersN);
                sized(rid + j, size,
                      { read(binding + 2 * j - 1, count, slot, previous), write(binding + 2 * j, count, slot, next) },
                      special, slot, order);
                previous = next;
            }
            return previous;
        };

        Direction& d = finest[order];
        for (uint32_t level = levels; level-- > 0;)
        {
            const uint32_t slot = kLevels4 - 1 - level; // the shaders count from the coarsest level
            const uint32_t first = level == levels - 1 ? 1 : 0;
            const GraphTable feature = read(18, kLevels4, level, features[level]);
            auto coarser = [&](uint32_t binding, uint32_t count, uint32_t s, uint32_t id)
            { return read(binding, count, id == kNoImage ? 0 : s - 1, id); };

            const uint32_t m = chain(115, 6, 31, level, kLevels4, slot, 3, 4,
                                     { feature, coarser(44, kLevels4, slot, d.motion) }, first);
            const uint32_t motion = at(level + 2, 1, ImageFormat::Rg16F);
            sized(121, level + 2,
                  { read(42, kLevels4, slot, m), coarser(44, kLevels4, slot, d.motion),
                    write(43, kLevels4, slot, motion, ImageFormat::Rg16F) },
                  first, slot, order);
            d.motion = motion;

            if (level < refinedLevels)
            {
                const uint32_t s = kRefined4 - 1 - level;
                const uint32_t start = level == refinedLevels - 1 ? 1 : 0;
                const uint32_t r = chain(128, 5, 83, level, kRefined4, s, 4, 4,
                                         { feature, coarser(94, kRefined4, s, d.refined) }, start);
                const uint32_t refined = at(level + 2, 1, ImageFormat::Rg16F);
                sized(133, level + 2,
                      { read(92, kRefined4, s, r), coarser(94, kRefined4, s, d.refined),
                        write(93, kRefined4, s, refined, ImageFormat::Rg16F) },
                      start, s, order);
                d.refined = refined;
            }

            const uint32_t b =
                chain(122, 5, 59, level, kLevels4, slot, 2, 2,
                      { feature, read(44, kLevels4, slot, d.motion),
                        read(94, kRefined4, level < refinedLevels ? kRefined4 - 1 - level : 0, d.refined) },
                      first);
            const uint32_t blend = at(level + 2, 2, ImageFormat::R16F);
            sized(127, level + 2,
                  { read(68, kLevels4, slot, b), coarser(58, kLevels4, slot, d.blend),
                    write(69, kLevels4, slot, blend, ImageFormat::R16F) },
                  first, slot, order);
            d.blend = blend;
        }
    }

    constexpr uint32_t kFinest = kLevels4 - 1, kFinestRefined = kRefined4 - 1;
    const uint32_t tail = at(2, 2, ImageFormat::R16F);
    sized(102, 2,
          { read(70, kLevels4, kFinest, finest[0].blend), read(82, kLevels4, kFinest, finest[1].blend),
            read(94, kRefined4, kFinestRefined, finest[0].refined),
            read(106, kRefined4, kFinestRefined, finest[1].refined), write(107, 1, 0, tail, ImageFormat::R16F) });

    g.output = image(width, height, 1, ImageFormat::Display);
    pass(g.main, 103, width, height,
         { read(4, 1, 0, g.source), read(28, 1, 0, uiMask), read(44, kLevels4, kFinest, finest[0].motion),
           read(58, kLevels4, kFinest, finest[1].motion), read(70, kLevels4, kFinest, finest[0].blend),
           read(82, kLevels4, kFinest, finest[1].blend), read(94, kRefined4, kFinestRefined, finest[0].refined),
           read(106, kRefined4, kFinestRefined, finest[1].refined), read(108, 1, 0, tail),
           write(kOutputBinding4, 1, 0, g.output, ImageFormat::Display) });

    return CheckGraph(g, error);
}

} // namespace Lsfg
