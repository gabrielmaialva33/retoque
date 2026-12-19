#include "pch.h"

#include "MfgAmpere.h"

using namespace MfgAmpere;
using Buffer = std::vector<uint8_t>;

struct Memory
{
    size_t writes = 0, fail = 0;
    bool Read(uintptr_t at, uint8_t* out, size_t n)
    {
        std::memcpy(out, reinterpret_cast<const void*>(at), n);
        return true;
    }
    bool Write(uintptr_t at, const uint8_t* bytes, size_t n)
    {
        std::memcpy(reinterpret_cast<void*>(at), bytes, n);
        return ++writes != fail;
    }
};

void Frame(Buffer& image)
{
    const size_t start = image.size();
    image.resize(start + 16);
    std::memcpy(image.data() + start, MfgProbe::kFatbinMagic, 4);
    image[start + 6] = 16;
    for (unsigned i = 0; i < 3; ++i)
    {
        const auto at = image.size();
        image.resize(at + (i == 2 ? 64 : 104));
        image[at] = i == 2 ? 2 : 1;
        image[at + 4] = i == 2 ? 64 : 104;
        image[at + 8] = 16;
        image[at + 16] = 15;
        image[at + 28] = i ? 89 : 120;
        image[at + 40] = 0x41;
        image[at + 41] = i == 2 ? 0 : 0x20;
        image[at + 56] = 14;
        image.push_back(0xe0);
        image.insert(image.end(), from.begin(), from.end());
        image.push_back(0);
    }
    const uint64_t length = image.size() - start - 16;
    std::memcpy(image.data() + start + 8, &length, 8);
}

void Transaction(Row row)
{
    Buffer image = { 0x81, 0xfd, 0xb0, 1, 0, 0, 0x0f, 0x8c, 0x9c, 0,    0,    0, 0xbf, 5, 0,   0,
                     0,    0x3d, 0xb0, 1, 0, 0, 0x0f, 0x93, 0xc0, 0xb8, 0x90, 1, 0,    0, 0xc3 };
    row.advertise = 0;
    row.validate = 17;
    row.minimum = 25;
    row.framesBegin = image.size();
    size_t last = 0;
    for (unsigned i = 0; i < row.count; ++i)
    {
        if (i)
            image.resize(image.size() + (i % 2 ? 8 : 16));
        last = image.size();
        Frame(image);
    }
    row.size = row.framesEnd = image.size();
    const auto original = image;
    const auto fn = reinterpret_cast<uintptr_t>(image.data() + row.minimum);
    Plan plan;
    Memory ops;
    assert(!BuildPlan(row, image, fn + 1, ops, plan));
    assert(!BuildPlan(row, Bytes(image).first(image.size() - 1), fn, ops, plan));
    for (size_t at : { size_t(2), size_t(18), size_t(26), size_t(30), last + 15, last + 16 + 15, last + 16 + 28,
                       last + 16 + 56, last + 16 + 105, last + 16 + 120 + 28, last + 16 + 240 + 28 })
    {
        image[at] ^= 0xff;
        assert(!BuildPlan(row, image, fn, ops, plan) && plan.empty());
        image[at] ^= 0xff;
    }
    assert(BuildPlan(row, image, fn, ops, plan) && !ops.writes && original == image);
    assert(plan.size() == row.count * 4 + 3 && plan.back().at == fn + 1 && plan.back().size == 1);
    for (size_t i = 1; i <= plan.size(); ++i)
    {
        Memory failure { 0, i };
        assert(MfgPatch::Commit(plan, failure) == MfgPatch::Outcome::RolledBack);
        assert(image == original);
    }
    image[26] = 0x60;
    assert(MfgPatch::Commit(plan, ops) == MfgPatch::Outcome::Stale && !ops.writes);
    image[26] = 0x90;
    assert(MfgPatch::Commit(plan, ops) == MfgPatch::Outcome::Committed && ops.writes == plan.size());
    assert(image[26] == 0x70 && image[7] == 0x1f && image[22] == 0xb0);
    assert(image[last + 44] == 86 && image[last + 164] == 122 && image[last + 284] == 122);
    assert(!std::memcmp(image.data() + last + 121, ".target sm_86 ", 14));
}

int main()
{
    for (auto arch : { 0, 0x140, 0x160, 0x180, 0x190, 0x1b0, 0x200 })
        assert(Refusal(true, arch, 1));
    assert(Refusal(false, 0x170, 1) && Refusal(true, 0x170, 0) && !Refusal(true, 0x170, 0x21));
    assert(rows[0].count == 32 && rows[1].count == 31);
    for (const auto& row : rows)
    {
        assert(Lookup(row.timestamp, row.size, row.digest) == &row);
        assert(!Lookup(row.timestamp + 1, row.size, row.digest));
        assert(!Lookup(row.timestamp, row.size + 1, row.digest));
        assert(!Lookup(row.timestamp, row.size, row.digest.substr(0, 12)));
        assert(!Lookup(row.timestamp, row.size, "cadee1aa6db3"));
        Transaction(row);
    }

    // The directive is a literal but a later match copies its tail: relabelling also changes
    // unrelated decoded text. A search in the compressed bytes alone would accept this.
    Buffer block { 0xe0 };
    block.insert(block.end(), from.begin(), from.end());
    block.insert(block.end(), { 4, 0, 0x50, 1, 2, 3, 4, 5 });
    Buffer decoded;
    size_t offset = 0;
    assert(Decode(block, 23, decoded) && !CheckDirective(block, 23, offset));
    block[15] = 14;
    assert(CheckDirective(block, 23, offset) && offset == 1);
    block[15] = 0;
    assert(!CheckDirective(block, 23, offset));
    assert(!Decode(Buffer { 0xf0, 255 }, 500, decoded));
    assert(!Decode(Buffer { 0x10, 1, 2, 0 }, 5, decoded));
    assert(!Decode(Buffer { 0x10, 1 }, SIZE_MAX, decoded));

    Session unknown, early, success;
    assert(!unknown.Admit(false) && !unknown.Refuse());
    unknown.Finish(false);
    assert(!unknown.Admit(true) && !unknown.Committed());
    assert(early.Admit(true) && !early.Committed());
    assert(early.Finish(false) && early.HoldOff() && !early.Admit(true));
    success.Finish(true);
    assert(success.Committed() && success.Admit(false));
    assert(success.Refuse() && !success.Refuse() && success.TakeResend() && !success.TakeResend());
    success.Finish(true);
    assert(success.HoldOff() && !success.CanPrepare() && !success.Admit(true));
    uint32_t arch = 0x170;
    assert(PluginLoad(nullptr, [&] { return arch == 0x170; }));
    assert(PluginLoad(&arch, [&] { return arch == 0x190; }) && arch == 0x170);
    try
    {
        PluginLoad(&arch, []() -> bool { throw 1; });
    }
    catch (int)
    {
        assert(arch == 0x170);
    }
    arch = 0x160;
    assert(PluginLoad(&arch, [&] { return arch == 0x160; }));
}
