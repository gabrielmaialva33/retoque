#include <dlssnr/DlssNr_Chain.h>
#include <dlssnr/DlssNr_PassClamp.h>
#include <dlssnr/DlssNr_Reapply.h>

#include <cassert>
#include <cmath>
#include <limits>

namespace
{
namespace RA = DlssNr::Reapply;
using RA::Reference::ReapplyChannel;

bool Near(float a, float b, float eps = 1e-5f) { return std::abs(a - b) <= eps; }

DlssNrPassSnapshot Shape(uint32_t count, uint32_t reapplyBits)
{
    DlssNrPassSnapshot passes;
    passes.Count = count;
    passes.Individual = true;
    for (uint32_t i = 0; i < passes.Settings.size(); ++i)
        passes.Settings[i].Reapply = (reapplyBits >> i) & 1u;
    return passes;
}

void Rule()
{
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    // The change is repeated in both directions, and a zero gain is the answer itself.
    assert(Near(ReapplyChannel(0.5f, 0.4f, 1.0f), 0.6f));
    assert(Near(ReapplyChannel(0.4f, 0.5f, 1.0f), 0.3f));
    assert(Near(ReapplyChannel(0.5f, 0.4f, 0.81f), 0.581f));
    for (float answer : { -0.25f, 0.0f, 0.1234567f, 1.0f, 2.75f })
        assert(ReapplyChannel(answer, 0.3f, 0.0f) == answer);
    // An unchanged pixel stays unchanged at any gain.
    assert(ReapplyChannel(0.7f, 0.7f, 18.0f) == 0.7f);
    // An encoded picture stays inside [0, 1].
    assert(ReapplyChannel(0.9f, 0.5f, 1.0f) == 1.0f);
    assert(ReapplyChannel(0.1f, 0.5f, 1.0f) == 0.0f);
    // A passthrough float frame keeps what it already had outside that range.
    assert(ReapplyChannel(1.6f, 1.6f, 0.81f) == 1.6f);
    assert(Near(ReapplyChannel(1.5f, 1.6f, 0.5f), 1.45f));
    assert(ReapplyChannel(1.8f, 1.6f, 1.0f) == 1.8f);
    // A non-finite answer becomes what the model was shown, never a grey.
    for (float bad : { nan, inf, -inf })
    {
        assert(ReapplyChannel(bad, 0.02f, 0.81f) == 0.02f);
        assert(ReapplyChannel(0.02f, bad, 0.81f) == 0.02f);
        assert(ReapplyChannel(bad, bad, 0.81f) == 0.0f);
    }
    // One dispatch with r times the gain is r clamped steps of the same change.
    for (float answer : { 0.05f, 0.3f, 0.55f, 0.95f })
        for (float shown : { 0.0f, 0.4f, 1.0f })
            for (uint32_t run = 1; run <= 9; ++run)
            {
                float stepped = answer;
                for (uint32_t i = 0; i < run; ++i)
                    stepped = std::clamp(stepped + 0.81f * (answer - shown), 0.0f, 1.0f);
                assert(Near(ReapplyChannel(answer, shown, float(run) * 0.81f), stepped, 1e-4f));
            }

    assert(RA::SanitizeGain(1.0f) == 1.0f && RA::SanitizeGain(-1.0f) == 0.0f && RA::SanitizeGain(5.0f) == 2.0f);
    assert(RA::SanitizeGain(nan) == 0.81f && RA::SanitizeGain(inf) == 0.81f);
}

void Settings()
{
    namespace PC = DlssNr::PassConfig;
    DlssNrResolvedPassSettings master;
    master.Intensity = 0.7f;
    DlssNrPassSettings sparse;
    sparse.Intensity = 0.5f;
    sparse.Reapply = true;

    // Off with individual settings off, and the first pass never re-applies whatever the ini says.
    assert(!PC::Resolve(master, sparse, false).Reapply);
    PC::Overrides overrides;
    PC::Set(overrides, 0, sparse);
    assert(!PC::Get(overrides, 0).Reapply && PC::Get(overrides, 0).Intensity == 0.5f);
    PC::Set(overrides, 1, sparse);
    assert(PC::Get(overrides, 1).Reapply == true);

    // Model settings a re-applying pass ignores do not make it a different pass: no settling, reset or rebuild.
    const auto before = PC::Resolve(master, sparse, true);
    assert(before.Reapply);
    sparse.Intensity = 1.5f;
    master.Style = 2;
    assert(PC::Resolve(master, sparse, true) == before);
    sparse.Reapply = false;
    const auto model = PC::Resolve(master, sparse, true);
    assert(!model.Reapply && model.Intensity == 1.5f && model.Style == 2);
}

// Dispatch's walk over a chain, on surface names: every shape of 1..10 passes, with and without the clamp.
enum Surface
{
    None,
    Proxy,
    First,
    Second,
    Spare,
    Clamp0,
    Clamp1,
};

void Walk(uint32_t count, uint32_t bits, bool clamp)
{
    const auto passes = Shape(count, bits);
    const uint32_t models = RA::ModelPasses(passes);
    const bool clampActive = DlssNr::PassClamp::Active(models, clamp, 1.0f);
    const bool spareWanted = RA::NeedsSpare(passes, clampActive);
    const Surface spare = spareWanted ? Spare : None;
    const Surface clamp1 = DlssNr::PassClamp::NeedsSecondScratch(models, clamp, 1.0f) ? Clamp1 : None;

    DlssNr::Chain::Routing<Surface> chain(Proxy, First, Second);
    Surface shown = Proxy;
    uint32_t lastModel = 0, ran = 1;
    bool usedSpare = false;
    chain.Success();
    for (uint32_t i = 1; i < count; ++i)
    {
        if (const uint32_t run = RA::Run(passes, i))
        {
            // One dispatch covers the run: a model pass or the end follows it.
            assert(i + run == count || !RA::IsReapplied(passes, i + run));
            const Surface target = RA::Target(chain.answer, shown, chain.first, chain.second, spare);
            assert(target != None && target != Proxy && target != chain.answer && target != shown);
            usedSpare |= target == Spare;
            for (uint32_t covered = i; covered < i + run; ++covered)
                assert(RA::ModelPassOf(passes, covered) == lastModel);
            chain.Reapplied(target, run);
            i += run - 1;
            continue;
        }
        assert(RA::ModelPassOf(passes, i) == i);
        Surface input = chain.Input();
        const Surface output = chain.Output();
        if (clampActive)
        {
            const auto boundary = DlssNr::PassClamp::PlanBoundary(chain.Models(), input, shown, Clamp0, clamp1);
            assert(boundary.target != None);
            assert(boundary.target != boundary.raw && boundary.target != boundary.proxy);
            input = boundary.target;
        }
        assert(output != input && (output == First || output == Second));
        shown = input;
        lastModel = i;
        ++ran;
        chain.Success();
    }
    assert(chain.completed == count && chain.Models() == models && models == ran);
    assert(chain.reapplied == count - models && RA::Any(passes) == (models != count));
    // The spare exists exactly when a dispatch of this shape writes it.
    assert(usedSpare == spareWanted);
    if (!RA::Any(passes))
        assert(chain.answer == (count % 2 == 1 ? First : Second));
}

void Shapes()
{
    for (uint32_t count = 1; count <= DlssNr::PassConfig::MaxPasses; ++count)
        for (uint32_t bits = 0; bits < (1u << count); ++bits) // bit 0 too: the first pass still runs the model
        {
            Walk(count, bits, false);
            Walk(count, bits, true);
        }
    // Passes past the count do not extend a run.
    assert(RA::Run(Shape(2, 0b1110), 1) == 1);
    // Two passes, the second re-applied: one model, and no texture beyond the chain's two.
    assert(RA::ModelPasses(Shape(2, 0b10)) == 1 && !RA::NeedsSpare(Shape(2, 0b10), false));
    assert(RA::NeedsSpare(Shape(3, 0b100), false) && !RA::NeedsSpare(Shape(3, 0b100), true));
}
} // namespace

int main()
{
    Rule();
    Settings();
    Shapes();
}
