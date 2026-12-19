#pragma once

#include "MfgPatchPlan.h"
#include "MfgProbe.h"

#include <algorithm>
#include <atomic>
#include <span>
#include <string_view>

namespace MfgAmpere
{
inline const char* Refusal(bool nvidia, uint32_t arch, uint32_t implementation)
{
    if (!nvidia)
        return "not NVIDIA";
    if (!arch)
        return "unidentified architecture";
    if (arch == 0x160)
        return "Turing (including GTX 16) is not supported";
    if (arch != 0x170)
        return "not Ampere";
    return implementation == 0 ? "GA100 is not sm_86" : nullptr;
}

struct Row
{
    const char* name;
    uint32_t timestamp, size, advertise, validate, minimum, framesBegin, framesEnd, count;
    std::string_view digest;
};

// RVAs, not file offsets. Another 310.9.16 has the same PE stamps, so require the full file digest too.
inline constexpr Row rows[] = {
    { "310.9.16", 0x6ab69977, 0x744000, 0x16952, 0x36395, 0x13fb0, 0x677cf0, 0x71bfa8, 32,
      "8d59d49b36410dd6b62fef2503a5871d347415bd85d943fa0848563a95dd50c7" },
    { "310.9.1", 0x6a986031, 0x737000, 0x16862, 0x35e4f, 0x13eb0, 0x675730, 0x710d28, 31,
      "ff6e90eb78b827927dff5b4ecc6b1c870c2e9bca29ed9f48c7d348cc9e170b82" },
};

inline const Row* Lookup(uint32_t timestamp, uint32_t size, std::string_view digest)
{
    for (const auto& row : rows)
        if (timestamp == row.timestamp && size == row.size && digest == row.digest)
            return &row;
    return nullptr;
}

// Windows reader shared with the probe. Null means the file selected at startup, before mapping.
const Row* Qualify(void* provider);

// slInit may run before the provider load. File evidence allows only the scoped plugin answer,
// never wrapper writes. A refusal after either form of admission is terminal until restart.
class Session
{
    enum Phase
    {
        Waiting,
        Provisional,
        Ready,
        Blocked,
        Held
    };
    std::atomic<Phase> phase { Waiting };
    std::atomic<bool> resend { false };

  public:
    bool Committed() const { return phase.load() == Ready; }
    bool HoldOff() const { return phase.load() == Held; }
    bool TakeResend() { return resend.exchange(false); }

    bool Admit(bool fileQualified)
    {
        Phase expected = Waiting;
        if (fileQualified && phase.compare_exchange_strong(expected, Provisional))
            return true;
        return Committed() || (fileQualified && phase.load() == Provisional);
    }

    bool Refuse()
    {
        auto current = phase.load();
        while (current == Ready || current == Provisional)
            if (phase.compare_exchange_weak(current, Held))
            {
                resend = true;
                return true;
            }
        return false;
    }

    bool CanPrepare() const
    {
        const auto current = phase.load();
        return current != Blocked && current != Held;
    }

    bool Finish(bool committed)
    {
        auto current = phase.load();
        while (current != Held && current != Blocked)
        {
            if (!committed && current != Waiting)
                return Refuse();
            if (phase.compare_exchange_weak(current, committed ? Ready : Blocked))
                break;
        }
        return false;
    }
};

// Change just the matched adapter's field for the duration of the game's DLSS-G plugin callback.
template <typename Load> bool PluginLoad(uint32_t* architecture, Load load)
{
    if (!architecture || *architecture != 0x170)
        return load();
    struct Restore
    {
        uint32_t& field;
        ~Restore() { field = 0x170; }
    } restore { *architecture };
    *architecture = 0x190;
    return load();
}

using Bytes = std::span<const uint8_t>;
using Plan = std::vector<MfgPatch::Site>;

// A raw LZ4 block, not a frame. Bound both expansions and overlapping back-references by the
// declared output length; the largest PTX observed in these rows is under 91 KiB.
inline bool Decode(Bytes input, size_t length, std::vector<uint8_t>& out)
{
    if (!length || length > 128 * 1024)
        return false;
    out.clear();
    out.reserve(length);
    const auto extend = [&](size_t& n)
    {
        if (n != 15)
            return true;
        while (!input.empty())
        {
            const auto extra = input.front();
            input = input.subspan(1);
            n += extra;
            if (n > length)
                return false;
            if (extra != 255)
                return true;
        }
        return false;
    };
    while (!input.empty())
    {
        const auto token = input.front();
        input = input.subspan(1);
        size_t literals = token >> 4;
        if (!extend(literals) || literals > input.size() || literals > length - out.size())
            return false;
        out.insert(out.end(), input.begin(), input.begin() + literals);
        input = input.subspan(literals);
        if (input.empty())
            return out.size() == length;
        if (input.size() < 2)
            return false;
        const auto distance = MfgProbe::detail::ReadU16(input.data());
        input = input.subspan(2);
        size_t match = token & 15;
        if (!distance || distance > out.size() || !extend(match) || match + 4 > length - out.size())
            return false;
        for (size_t i = 0; i < match + 4; ++i)
            out.push_back(out[out.size() - distance]);
    }
    return false;
}

inline constexpr std::string_view from = ".target sm_120";
inline constexpr std::string_view to = ".target sm_86 ";
static_assert(from.size() == to.size());

inline size_t UniqueTarget(Bytes bytes)
{
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    const auto at = text.find(from);
    return at != text.npos && text.find(from, at + 1) == text.npos ? at : text.npos;
}

inline bool CheckDirective(Bytes compressed, size_t length, size_t& offset)
{
    std::vector<uint8_t> expected, actual;
    if (!Decode(compressed, length, expected))
        return false;
    offset = UniqueTarget(compressed);
    const auto decoded = UniqueTarget(expected);
    if (offset == from.npos || decoded == from.npos)
        return false;
    std::vector<uint8_t> edited(compressed.begin(), compressed.end());
    std::copy(to.begin(), to.end(), edited.begin() + offset);
    std::copy(to.begin(), to.end(), expected.begin() + decoded);
    return Decode(edited, length, actual) && actual == expected;
}

template <typename Ops> bool PlanFrame(Bytes frame, Ops& ops, Plan& plan)
{
    using namespace MfgProbe::detail;
    const uint32_t labels[] = { 86, 122, 122 };
    for (unsigned i = 0; i < 3; ++i)
    {
        const auto p = frame.data();
        const bool sass = i == 2;
        const size_t header = sass ? 64 : 104;
        if (frame.size() < header || ReadU16(p) != (sass ? 2 : 1) || ReadU32(p + 4) != header ||
            ReadU32(p + 28) != (i == 0 ? 120u : 89u) || ReadU64(p + 40) != (sass ? 0x41u : 0x2041u))
            return false;
        const auto payload = ReadU64(p + 8);
        if (!payload || payload > frame.size() - header)
            return false;
        if (!i)
        {
            const auto packed = ReadU32(p + 16);
            size_t at = 0;
            if (packed > payload || !CheckDirective(frame.subspan(header, packed), ReadU64(p + 56), at) ||
                !MfgPatch::AddSite(plan, ops, reinterpret_cast<uintptr_t>(p + header + at),
                                   reinterpret_cast<const uint8_t*>(to.data()), to.size()))
                return false;
        }
        if (!MfgPatch::AddSite(plan, ops, reinterpret_cast<uintptr_t>(p + 28),
                               reinterpret_cast<const uint8_t*>(&labels[i]), sizeof(uint32_t)))
            return false;
        frame = frame.subspan(header + payload);
    }
    return frame.empty();
}

template <typename Ops> bool PlanFrames(Bytes data, unsigned count, Ops& ops, Plan& plan)
{
    using namespace MfgProbe::detail;
    while (count--)
    {
        if (data.size() < 16 || std::memcmp(data.data(), MfgProbe::kFatbinMagic, 4) || ReadU16(data.data() + 6) != 16)
            return false;
        const auto size = ReadU64(data.data() + 8);
        if (size > data.size() - 16 || !PlanFrame(data.subspan(16, size), ops, plan))
            return false;
        data = data.subspan(16 + size);
        if (count)
        {
            // These two builds leave 8 or 16 bytes between consecutive frame containers.
            if (data.size() < 16)
                return false;
            data = data.subspan(std::memcmp(data.data() + 8, MfgProbe::kFatbinMagic, 4) == 0 ? 8 : 16);
        }
    }
    return data.empty();
}

template <typename Ops> bool BuildPlan(const Row& row, Bytes image, uintptr_t fn, Ops& ops, Plan& result)
{
    constexpr uint8_t advertise[] = { 0x81, 0xfd, 0xb0, 1, 0, 0, 0x0f, 0x8c, 0x9c, 0, 0, 0, 0xbf, 5, 0, 0, 0 };
    constexpr uint8_t validate[] = { 0x3d, 0xb0, 1, 0, 0, 0x0f, 0x93, 0xc0 };
    constexpr uint8_t minimum[] = { 0xb8, 0x90, 1, 0, 0, 0xc3 };
    constexpr uint8_t nop[] = { 0x0f, 0x1f, 0x44, 0, 0, 0x90 };
    constexpr uint8_t always[] = { 0xb0, 1, 0x90 };
    constexpr uint8_t low = 0x70;
    result.clear();
    const auto base = reinterpret_cast<uintptr_t>(image.data());
    const auto matches = [&](size_t rva, Bytes expected)
    {
        return rva <= image.size() && expected.size() <= image.size() - rva &&
               !std::memcmp(image.data() + rva, expected.data(), expected.size());
    };
    if (image.size() != row.size || row.framesEnd > row.size || row.framesBegin >= row.framesEnd ||
        fn != base + row.minimum || !matches(row.minimum, minimum) || !matches(row.advertise, advertise) ||
        !matches(row.validate, validate))
        return false;

    Plan plan;
    if (!PlanFrames(image.subspan(row.framesBegin, row.framesEnd - row.framesBegin), row.count, ops, plan) ||
        !MfgPatch::AddSite(plan, ops, base + row.advertise + 6, nop, sizeof(nop)) ||
        !MfgPatch::AddSite(plan, ops, base + row.validate + 5, always, sizeof(always)) ||
        !MfgPatch::AddSite(plan, ops, fn + 1, &low, 1))
        return false;
    result.swap(plan);
    return true;
}
} // namespace MfgAmpere
