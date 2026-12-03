// Harness for tests/nr-lean-barriers/run.py. Markers are replaced with verbatim production code
// extracted from the tree; the tests below compare what it records in each arm.
#include <cassert>
#include <cstdint>
#include <initializer_list>
#include <utility>
#include <vector>

#include <d3d12.h>
#include "vulkan_stub.h"

// @@D3D12_HEADER@@

namespace DlssNr::Dx12Internal
{
// @@LEGACY_BARRIER@@
} // namespace DlssNr::Dx12Internal

namespace VkHarness
{
// @@VK_SNIPPETS@@
} // namespace VkHarness
using namespace VkHarness;

template <typename Barrier>
std::vector<Barrier> Flatten(const std::vector<std::vector<Barrier>>& calls)
{
    std::vector<Barrier> flat;
    for (const auto& call : calls)
        flat.insert(flat.end(), call.begin(), call.end());
    return flat;
}

static void TestDx12()
{
    ID3D12Resource a, b, c, d;
    ID3D12GraphicsCommandList legacyCmd, leanOffCmd, leanOnCmd;

    struct Step
    {
        ID3D12Resource* res;
        int from;
        int to;
    };
    const std::vector<Step> steps = {
        { &a, 1, 2 }, { &b, 1, 2 }, // adjacent pair
        { &a, 2, 3 },               // single
        { &c, 4, 5 }, { &c, 5, 5 }, // pair with a no-op inside
        { &d, 6, 7 },
    };

    // Legacy reference: the extracted Barrier() from DlssNr_Dx12_Resources.cpp.
    for (const auto& s : steps)
        DlssNr::Dx12Internal::Barrier(&legacyCmd, s.res, s.from, s.to);

    // Lean off: every transition must record its own call, immediately.
    {
        DlssNr::Dx12Internal::BarrierBatch batch(&leanOffCmd, false);
        for (const auto& s : steps)
            batch.Transition(s.res, s.from, s.to);
    }

    // Lean on: grouped at the same flush boundaries the recording stream would have.
    {
        DlssNr::Dx12Internal::BarrierBatch batch(&leanOnCmd, true);
        batch.Transition(&a, 1, 2);
        batch.Transition(&b, 1, 2);
        batch.Flush();
        batch.Transition(&a, 2, 3);
        batch.Flush();
        batch.Transition(&c, 4, 5);
        batch.Transition(&c, 5, 5); // no-op: skipped in every arm
        batch.Transition(&d, 6, 7);
    }

    // Same ordered barrier list in all three arms.
    assert(Flatten(legacyCmd.calls) == Flatten(leanOffCmd.calls));
    assert(Flatten(legacyCmd.calls) == Flatten(leanOnCmd.calls));

    // Call shapes: legacy and lean-off are one call per real transition (5 of them, the no-op drops
    // out); lean-on merges into the flush groups.
    assert(legacyCmd.calls.size() == 5 && leanOffCmd.calls.size() == 5);
    assert(leanOnCmd.calls.size() == 3);
    assert(leanOnCmd.calls[0].size() == 2 && leanOnCmd.calls[1].size() == 1 && leanOnCmd.calls[2].size() == 2);

    // Capacity: 17 transitions on one lean batch go out as two calls (16 + 1), still in order.
    {
        ID3D12GraphicsCommandList overflowCmd;
        DlssNr::Dx12Internal::BarrierBatch batch(&overflowCmd, true);
        std::vector<Step> overflow;
        for (int i = 0; i < 17; ++i)
        {
            overflow.push_back({ &a, i, i + 1 });
            batch.Transition(overflow.back().res, overflow.back().from, overflow.back().to);
        }
        batch.Flush();
        assert(overflowCmd.calls.size() == 2);
        assert(overflowCmd.calls[0].size() == 16 && overflowCmd.calls[1].size() == 1);

        ID3D12GraphicsCommandList overflowLegacy;
        for (const auto& s : overflow)
            DlssNr::Dx12Internal::Barrier(&overflowLegacy, s.res, s.from, s.to);
        assert(Flatten(overflowLegacy.calls) == Flatten(overflowCmd.calls));
    }

    // The destructor flushes what was gathered.
    {
        ID3D12GraphicsCommandList dtorCmd;
        {
            DlssNr::Dx12Internal::BarrierBatch batch(&dtorCmd, true);
            batch.Transition(&a, 9, 10);
            batch.Transition(&b, 9, 10);
        }
        assert(dtorCmd.calls.size() == 1 && dtorCmd.calls[0].size() == 2);
    }
}

static void TestVk()
{
    VkBarrierLog().clear();

    VkImage handleA = reinterpret_cast<VkImage>(static_cast<uintptr_t>(0x1));
    VkImage handleB = reinterpret_cast<VkImage>(static_cast<uintptr_t>(0x2));

    OwnedImage imgA, imgB, imgNull;
    imgA.image = handleA;
    imgB.image = handleB;

    auto script = [&](bool lean)
    {
        TransitionBatch(nullptr, lean, { { &imgA, VK_IMAGE_LAYOUT_GENERAL },
                                         { &imgB, VK_IMAGE_LAYOUT_GENERAL },
                                         { &imgA, VK_IMAGE_LAYOUT_GENERAL }, // no-op: already GENERAL
                                         { &imgNull, VK_IMAGE_LAYOUT_GENERAL }, // no image: skipped
                                         { &imgA, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL } });
    };

    // Reference: the extracted Transition() one call at a time.
    {
        imgA.layout = imgB.layout = VK_IMAGE_LAYOUT_UNDEFINED;
        Transition(nullptr, imgA, VK_IMAGE_LAYOUT_GENERAL);
        Transition(nullptr, imgB, VK_IMAGE_LAYOUT_GENERAL);
        Transition(nullptr, imgA, VK_IMAGE_LAYOUT_GENERAL);
        Transition(nullptr, imgA, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        assert(imgA.layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        assert(imgB.layout == VK_IMAGE_LAYOUT_GENERAL);
    }
    const auto reference = VkBarrierLog();
    VkBarrierLog().clear();

    {
        imgA.layout = imgB.layout = VK_IMAGE_LAYOUT_UNDEFINED;
        script(false);
        assert(imgA.layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        assert(imgB.layout == VK_IMAGE_LAYOUT_GENERAL);
    }
    const auto leanOff = VkBarrierLog();
    VkBarrierLog().clear();

    {
        imgA.layout = imgB.layout = VK_IMAGE_LAYOUT_UNDEFINED;
        script(true);
        assert(imgA.layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        assert(imgB.layout == VK_IMAGE_LAYOUT_GENERAL);
    }
    const auto leanOn = VkBarrierLog();

    // Same ordered barrier list in all three arms; lean-on merges them into one call.
    assert(reference == leanOff);
    assert(Flatten(reference) == Flatten(leanOn));
    assert(leanOn.size() == 1 && leanOn[0].size() == 3);
    assert(reference.size() == 3);
}

int main()
{
    TestDx12();
    TestVk();
    return 0;
}
