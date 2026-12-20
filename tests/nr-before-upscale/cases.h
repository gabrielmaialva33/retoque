#include <cstdio>
using namespace std::chrono;
using DlssNr::ScopedPreUpscale;

struct Fixture
{
    ID3D12Device device;
    ID3D12Resource color { {}, &device }, depth { {}, &device }, motion { {}, &device }, output { {}, &device },
        exposure { {}, &device };
    ID3D12GraphicsCommandList cmd;
    NVSDK_NGX_Parameter params;
    Config& cfg = *Config::Instance();
    Fixture()
    {
        cmd.device = &device;
        cfg = {};
        cfg.DlssNrWorkingScale = 1.0f;
        trackingAccepted = true;
        trackingOptIn = false;
        trackingCalls = 0;
        State::Instance().frameCount = 100;
        cfg.DlssNrEnabled = true;
        cfg.DlssNrStage = 1;
        params.typed = { { "Color", &color }, { "Depth", &depth }, { "Motion", &motion }, { "Output", &output } };
        params.untyped["Exposure"] = &exposure;
        params.numbers = { { "NVSDK_Width", 1280 },
                           { "NVSDK_Height", 720 },
                           { "OutWidth", 1920 },
                           { "OutHeight", 1080 },
                           { "Flags", 1 } };
        g_pre = {};
        g_preDevice = nullptr;
        g_preAllocationFailed = false;
        g_preExtent.Reset();
        g_compose.reset();
        DlssNr_Dx12::calls = 0;
        DlssNr_Dx12::writes = true;
        DlssNr_Dx12::modelCalled = true;
        DlssNr_Dx12::modelResult = 1;
        for (auto& stage : g_coverage)
            stage = {};
        for (auto& totals : g_coverageLogged)
            totals = {};
        infoLogs.clear();
        warnLogs.clear();
        DlssNr_Dx12::createdOn = nullptr;
        DlssNr::s_multiViews.Reset();
        DlssNr::g_resetOnReturn = false;
        Stable();
    }
    ~Fixture()
    {
        g_compose.reset();
        g_nrDeviceOwner.Reset();
    }
    void Stable() { g_preExtent.Observe(1280, 720, steady_clock::now() - milliseconds(501), color.desc.Format); }
    void Restored()
    {
        assert(params.typed["Color"] == &color);
        assert(color.state == cfg.ColorResourceBarrier.value_or(1));
        assert(depth.state == cfg.DepthResourceBarrier.value_or(1));
        assert(motion.state == cfg.MVResourceBarrier.value_or(1));
        assert(exposure.state == cfg.ExposureResourceBarrier.value_or(1));
        if (g_pre.scratch)
            assert(g_pre.scratch->state == 2);
    }
};

int main()
{
    unsigned checks = 0;
    // An unsupported adapter must not own the pass or write a single command on either route.
    {
        Fixture f;
        DlssNr::adapterRefusal = "not RTX";
        {
            ScopedPreUpscale p(&f.cmd, &f.params, true);
            assert(!p.Swapped());
        }
        f.cfg.DlssNrStage = 0;
        DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params);
        f.Restored();
        assert(!g_nrDeviceOwner.device && !g_compose);
        assert(f.device.allocations == 0 && f.cmd.barriers == 0 && trackingCalls == 0 && DlssNr_Dx12::calls == 0);
        DlssNr::adapterRefusal = nullptr;
        DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params);
        assert(DlssNr_Dx12::calls == 1);
        ++checks;
    }
    // An existing pass on A cannot normalize, allocate, track or replay inputs on B.
    {
        ID3D12Device other;
        Fixture f;
        assert(DlssNr::EnsureCompose(&other));
        auto* original = g_compose.get();
        {
            ScopedPreUpscale p(&f.cmd, &f.params, true);
            assert(!p.Swapped());
        }
        assert(f.device.allocations == 0 && f.cmd.barriers == 0 && trackingCalls == 0 && DlssNr_Dx12::calls == 0);
        assert(g_compose.get() == original);
        ++checks;
    }
    {
        ID3D12Device other;
        Fixture f;
        assert(DlssNr::EnsureCompose(&other));
        auto* original = g_compose.get();
        f.cfg.DlssNrStage = 0;
        DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params, nullptr, false, false);
        assert(f.cmd.barriers == 0 && DlssNr_Dx12::calls == 0 && g_compose.get() == original);
        ++checks;
    }
    for (unsigned mismatch = 0; mismatch < 3; ++mismatch)
    {
        ID3D12Device other;
        Fixture f;
        if (mismatch == 0)
            f.cmd.device = &other;
        if (mismatch == 1)
            f.depth.device = &other;
        if (mismatch == 2)
            f.motion.device = &other;
        {
            ScopedPreUpscale p(&f.cmd, &f.params, true);
            assert(!p.Swapped());
        }
        assert(f.device.allocations == 0 && f.cmd.barriers == 0 && trackingCalls == 0 && DlssNr_Dx12::calls == 0);
        ++checks;
    }
    for (bool enabled : { false, true })
        for (unsigned stage : { 0u, 1u })
        {
            Fixture f;
            f.cfg.DlssNrEnabled = enabled;
            f.cfg.DlssNrStage = stage;
            {
                ScopedPreUpscale p(&f.cmd, &f.params, true);
                assert(p.Swapped() == (enabled && stage == 1));
            }
            if (!enabled || stage == 0)
                assert(f.params.gets == 0 && f.params.sets == 0 && f.device.allocations == 0);
            f.Restored();
            ++checks;
        }
    for (unsigned mode = 0; mode < 4; ++mode)
    {
        Fixture f;
        if (mode == 1)
        {
            f.params.typed.erase("Color");
            f.params.untyped["Color"] = &f.color;
        }
        if (mode == 2)
            f.params.untyped["Color"] = &f.color;
        if (mode == 3)
        {
            f.params.typed["Color"] = nullptr;
            f.params.untyped["Color"] = &f.color;
        }
        auto typed = f.params.typed;
        auto untyped = f.params.untyped;
        try
        {
            ScopedPreUpscale p(&f.cmd, &f.params, true);
            assert(p.Swapped());
            if (typed.count("Color"))
                assert(f.params.typed["Color"] == g_pre.scratch);
            if (untyped.count("Color"))
                assert(f.params.untyped["Color"] == g_pre.scratch);
            throw 1; // The caller failing must not leave its block referring to our scratch.
        }
        catch (int)
        {
        }
        assert(f.params.typed == typed && f.params.untyped == untyped);
        assert(g_pre.scratch->state == 2);
        ++checks;
    }
    {
        Fixture f;
        f.params.untyped["Color"] = &f.output;
        ScopedPreUpscale p(&f.cmd, &f.params, true);
        assert(!p.Swapped() && f.device.allocations == 0);
        ++checks;
    }
    for (bool wrote : { false, true })
    {
        Fixture f;
        DlssNr_Dx12::writes = wrote;
        bool declined;
        {
            ScopedPreUpscale p(&f.cmd, &f.params, true);
            assert(p.Swapped() == wrote);
            declined = p.Declined();
        }
        DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params, nullptr, declined);
        assert(DlssNr_Dx12::calls == 1);
        f.Restored();
        ++checks;
    }
    {
        Fixture f;
        bool declined;
        {
            ScopedPreUpscale p(&f.cmd, &f.params, false);
            assert(!p.Swapped());
            declined = p.Declined();
        }
        DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params, nullptr, declined);
        assert(declined && DlssNr_Dx12::calls == 1 && f.device.allocations == 0);
        ++checks;
    }
    {
        Fixture f;
        f.cfg.ColorResourceBarrier = 4;
        f.color.state = 4;
        f.color.desc.Flags = 2;
        f.cfg.DepthResourceBarrier = 16;
        f.depth.state = 16;
        f.cfg.MVResourceBarrier = 32;
        f.motion.state = 32;
        f.cfg.ExposureResourceBarrier = 8;
        f.exposure.state = 8;
        {
            ScopedPreUpscale p(&f.cmd, &f.params, true);
            assert(p.Swapped());
            assert(g_pre.scratch->state == 4);
        }
        f.Restored();
        ++checks;
    }
    {
        Fixture f;
        ScopedPreUpscale outer(&f.cmd, &f.params, true);
        auto scratch = f.params.typed["Color"];
        {
            ScopedPreUpscale nested(&f.cmd, &f.params, true);
            assert(!nested.Swapped() && !nested.Declined());
        }
        assert(f.params.typed["Color"] == scratch && DlssNr_Dx12::calls == 1);
        ++checks;
    }
    // wilsjo2's padded input (docs/PADDED-PRESR.md in their fork): an origin-zero picture drawn into a
    // larger allocation. The copy is the drawn size, and the upscaler reads it with the subrect it was
    // already given, so nothing is copied back into the game's texture.
    {
        Fixture f;
        f.color.desc.Width = 2560;
        f.color.desc.Height = 1440;
        f.params.numbers = { { "Width", 2558 }, { "Height", 1439 }, { "Flags", 1 } };
        g_preExtent.Reset();
        g_preExtent.Observe(2558, 1439, steady_clock::now() - milliseconds(501), f.color.desc.Format);
        {
            ScopedPreUpscale p(&f.cmd, &f.params, true);
            assert(p.Swapped());
            assert(g_pre.width == 2558 && g_pre.height == 1439 && f.params.typed["Color"] == g_pre.scratch);
        }
        assert(f.device.allocations == 1);
        // The copy is a UAV surface made through the game's device: created inside the scope the exposure scan skips,
        // and the scope is closed again afterwards.
        assert(f.device.unscopedAllocations == 0 && !ScopedInternalResourceCreation::Active());
        f.Restored();
        ++checks;
    }
    for (unsigned invalid = 0; invalid < 11; ++invalid)
    {
        Fixture f;
        switch (invalid)
        {
        case 0:
            f.color.desc.Format = 10;
            break;
        case 1:
            f.color.desc.SampleDesc.Count = 4;
            break;
        case 2:
            f.color.desc.DepthOrArraySize = 2;
            break;
        case 3:
            f.params.numbers["X"] = 1;
            break;
        case 4:
            f.params.numbers = { { "Width", 2000 }, { "Height", 720 } };
            break;
        case 5:
            f.params.numbers["Width"] = 1280;
            break;
        case 6:
            f.color.desc.Format = 99;
            break;
        case 7:
            f.color.desc.Flags = 4;
            break;
        case 8:
            f.cfg.DlssNrHoldFrame = true;
            break;
        case 9:
            f.cfg.DlssNrUseProxy = true;
            break;
        case 10:
            f.device.formatSupported = false;
            break;
        }
        ScopedPreUpscale p(&f.cmd, &f.params, true);
        assert(!p.Swapped() && p.Declined() && f.device.allocations == 0 && f.cmd.barriers == 0);
        ++checks;
    }
    {
        Fixture f;
        f.device.allocationFails = true;
        for (int i = 0; i < 1000; ++i)
        {
            ScopedPreUpscale p(&f.cmd, &f.params, true);
            assert(!p.Swapped());
        }
        assert(f.device.allocations == 1 && f.params.sets == 0);
        // A refused allocation was asked for inside the scope as well, and does not leave it open.
        assert(f.device.unscopedAllocations == 0 && !ScopedInternalResourceCreation::Active());
        ++checks;
    }
    {
        ID3D12Device other;
        Fixture f;
        g_preDevice = &other;
        ScopedPreUpscale p(&f.cmd, &f.params, true);
        assert(!p.Swapped() && !p.Declined() && f.device.allocations == 0);
        ++checks;
    }
    {
        Fixture f;
        g_preExtent.Reset();
        for (unsigned i = 0; i < 1000; ++i)
        {
            f.params.numbers = { { "Width", 1000 + i % 2 }, { "Height", 600 }, { "Flags", 1 } };
            ScopedPreUpscale p(&f.cmd, &f.params, true);
            assert(!p.Swapped() && !p.Declined());
        }
        assert(f.device.allocations == 0 && DlssNr_Dx12::calls == 0);
        ++checks;
    }
    {
        DlssNr::Detail::StableExtent e;
        auto t = steady_clock::now();
        assert(!e.Observe(1280, 720, t));
        assert(!e.Observe(1280, 720, t + milliseconds(499)));
        assert(e.Observe(1280, 720, t + milliseconds(500)));
        assert(!e.Observe(1280, 720, t + milliseconds(501), 1));
        assert(!e.Observe(1920, 1080, t + milliseconds(502), 1));
        ++checks;
    }
    {
        Fixture f;
        State::Instance().frameCount = 0;
        ScopedPreUpscale p(&f.cmd, &f.params, true);
        assert(!p.Swapped() && p.Declined() && f.device.allocations == 0);
        ++checks;
    }
    {
        DlssNr::Detail::CreationFrameGate gate;
        gate.Created(100);
        for (int i = 0; i < 1000; ++i)
            assert(!gate.Ready(100));
        assert(!gate.Ready(0));
        assert(!gate.Ready(99));
        assert(gate.Ready(101));
        gate.Created(101);
        assert(!gate.Ready(101));
        assert(gate.Ready(102));
        ++checks;
    }
    // Coverage must survive the exact failure that invalidated the earlier manual game test:
    // repeated entries without applying any composition are explicitly ZERO_APPLIED, not success.
    {
        Fixture f;
        g_preExtent.Reset();
        for (int i = 0; i < 1000; ++i)
        {
            ScopedPreUpscale p(&f.cmd, &f.params, true);
        }
        const auto& t = g_coverage[1].totals;
        assert(t.calls == 1000 && t.skipped == 1000 && t.applied == 0 && t.modelOk == 0);
        assert(t.skippedPresents == 1 && t.appliedPresents == 0);
        assert(infoLogs.back().find("coverage=ZERO_APPLIED_IN_WINDOW") != std::string::npos);
        assert(infoLogs.back().find("stable render resolution") != std::string::npos);
        ++checks;
    }
    {
        Fixture f;
        DlssNr_Dx12::writes = false;
        {
            ScopedPreUpscale p(&f.cmd, &f.params, true);
            assert(!p.Swapped());
        }
        assert(g_coverage[1].totals.modelOk == 1 && g_coverage[1].totals.applied == 0);
        assert(infoLogs.back().find("model_ok=1 model_failed=0 applied_recorded=0") != std::string::npos);
        ++checks;
    }
    {
        Fixture f;
        {
            ScopedPreUpscale p(&f.cmd, &f.params, true);
            assert(p.Swapped());
        }
        DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params, nullptr, false);
        assert(g_coverage[1].totals.applied == 1 && g_coverage[0].totals.calls == 0 && g_coverage[2].totals.calls == 0);
        assert(infoLogs.back().find("coverage=APPLIED_IN_WINDOW") != std::string::npos);
        std::puts(infoLogs.back().c_str());
        ++checks;
    }
    {
        Fixture f;
        f.cfg.DlssNrStage = 0;
        DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params, nullptr, false);
        assert(g_coverage[0].totals.applied == 1 && g_coverage[0].totals.modelOk == 1);
        assert(infoLogs.back().find("stage=after calls=1") != std::string::npos);
        ++checks;
    }
    // Each route names its own recording (chain-in-flight.md, "Live opt-in from the upscaler's output"): the
    // after-upscale entry marks the frame it hands the pass, after Ray Reconstruction too; the before-upscale scope
    // never does, so an untracked history it took part in stays a restart.
    {
        Fixture f;
        f.cfg.DlssNrStage = 0;
        DlssNr_Dx12::lastFrame = {};
        DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params, nullptr, false);
        assert(DlssNr_Dx12::lastFrame.AfterUpscaleRecording && !DlssNr_Dx12::lastFrame.AfterRayReconstruction);
        ++checks;
    }
    {
        Fixture f;
        f.cfg.DlssNrStage = 0;
        f.cfg.DlssNrApplyAfterRR = true;
        DlssNr_Dx12::lastFrame = {};
        DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params, nullptr, false, true);
        assert(DlssNr_Dx12::lastFrame.AfterUpscaleRecording && DlssNr_Dx12::lastFrame.AfterRayReconstruction);
        ++checks;
    }
    {
        Fixture f;
        DlssNr_Dx12::lastFrame = {};
        const unsigned before = DlssNr_Dx12::calls;
        ScopedPreUpscale p(&f.cmd, &f.params, true);
        assert(p.Swapped() && DlssNr_Dx12::calls == before + 1 && !DlssNr_Dx12::lastFrame.AfterUpscaleRecording);
        ++checks;
    }
    // Auto with guides captured but no present hook running (the D3D11 bridge, Vulkan): the pass must
    // run here, not be deferred to a hook that never comes.
    {
        Fixture f;
        f.cfg.DlssNrStage = 0;
        f.cfg.DlssNrHookMethod = 0u;
        DlssNr::g_temporalValid = true;
        DlssNr::presentHookLive = false;
        DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params, nullptr, false);
        assert(g_coverage[0].totals.applied == 1);
        DlssNr::g_temporalValid = false;
        ++checks;
    }
    // The same with the D3D12 present hook live: deferred, the present pass owns the frame.
    {
        Fixture f;
        f.cfg.DlssNrStage = 0;
        f.cfg.DlssNrHookMethod = 0u;
        DlssNr::g_temporalValid = true;
        DlssNr::presentHookLive = true;
        DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params, nullptr, false);
        assert(g_coverage[0].totals.applied == 0);
        DlssNr::g_temporalValid = false;
        DlssNr::presentHookLive = false;
        ++checks;
    }
    {
        Fixture f;
        bool declined;
        {
            ScopedPreUpscale p(&f.cmd, &f.params, false);
            declined = p.Declined();
        }
        DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params, nullptr, declined);
        assert(g_coverage[1].totals.fallback == 1 && g_coverage[1].totals.applied == 0);
        assert(g_coverage[2].totals.applied == 1 && g_coverage[0].totals.calls == 0);
        assert(infoLogs.back().find("stage=after-fallback calls=1") != std::string::npos);
        ++checks;
    }
    {
        Fixture f;
        DlssNr_Dx12::writes = false;
        DlssNr_Dx12::modelResult = -1;
        const auto passesBefore = DlssNr::g_passesRecorded.load();
        {
            ScopedPreUpscale p(&f.cmd, &f.params, true);
        }
        assert(DlssNr::g_passesRecorded.load() == passesBefore); // a failed pass is not a recorded one
        assert(g_coverage[1].totals.modelFailed == 1 && g_coverage[1].totals.applied == 0);
        assert(infoLogs.back().find("model_ok=0 model_failed=1 applied_recorded=0") != std::string::npos);
        ++checks;
    }
    {
        Fixture f;
        f.cfg.DlssNrStage = 1;
        f.cfg.DlssNrHookMethod = 2u;
        {
            ScopedPreUpscale p(&f.cmd, &f.params, true);
            assert(!p.Swapped() && p.Declined());
        } // Present owns the frame: no second run before the upscaler
        assert(f.params.gets == 0 && f.params.sets == 0 && f.device.allocations == 0);
        f.Restored();
        ++checks;
    }
    {
        Fixture f;
        f.cfg.DlssNrEnabled = false;
        DlssNr::g_resetOnReturn = false;
        {
            ScopedPreUpscale p(&f.cmd, &f.params, true);
        }
        assert(DlssNr::g_resetOnReturn.exchange(false)); // off, seen by the pre-upscale scope
        DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params, nullptr, false);
        assert(DlssNr::g_resetOnReturn.exchange(false)); // off, seen by the after-upscale entry
        assert(infoLogs.empty() && g_coverage[0].totals.calls == 0 && g_coverage[1].totals.calls == 0);
        ++checks;
    }
    {
        Fixture f;
        const auto passesBefore = DlssNr::g_passesRecorded.load();
        {
            ScopedPreUpscale p(&f.cmd, &f.params, true);
        }
        assert(g_coverage[1].totals.applied == 1);
        assert(DlssNr::g_passesRecorded.load() == passesBefore + 1); // the status window sees this pass
        assert(!DlssNr::g_resetOnReturn.load());                     // on, so nothing is owed
        ++checks;
    }
    {
        Fixture f;
        {
            ScopedPreUpscale p(&f.cmd, &f.params, true);
        }
        DlssNr_Dx12::writes = false;
        DlssNr_Dx12::modelResult = -1;
        {
            ScopedPreUpscale p(&f.cmd, &f.params, true);
        }
        assert(g_coverage[1].totals.applied == 1 && g_coverage[1].totals.skipped == 1);
        assert(infoLogs.back().find("window_applied=0 window_skipped=1") != std::string::npos);
        assert(infoLogs.back().find("coverage=ZERO_APPLIED_IN_WINDOW") != std::string::npos);
        std::puts(infoLogs.back().c_str());
        ++checks;
    }
    {
        DlssNr::Detail::StageCoverage coverage;
        DlssNr::Detail::CoverageSample sample;
        auto now = steady_clock::now();
        sample.present = 100;
        assert(coverage.Record(sample, now));
        for (int i = 0; i < 1000; ++i)
            assert(!coverage.Record(sample, now + milliseconds(1)));
        assert(coverage.Record(sample, now + seconds(5))); // All-skip heartbeat is mandatory.
        assert(coverage.totals.skippedPresents == 1);
        sample.applied = true;
        sample.ModelResult(1, 1280, 720);
        assert(coverage.Record(sample, now + seconds(5))); // First application logs immediately.
        assert(coverage.totals.appliedPresents == 1);      // Same present can occur in both buckets.
        sample.present = 101;
        coverage.Record(sample, now + seconds(5));
        assert(coverage.totals.appliedPresents == 2);
        ++checks;
    }
    for (bool typeless : { false, true })
    {
        Fixture f;
        f.depth.desc.Format = typeless ? 99 : 1;
        f.depth.state = 32;
        ID3D12Resource* clone = nullptr;
        {
            ReadResourceScope input(&f.cmd, &f.depth, 32);
            auto* readable = ReadableGuide(&f.device, &f.cmd, &f.depth, &clone);
            RestoreResourceState cleanup { &f.cmd, readable != &f.depth ? readable : nullptr, 1, 32 };
            assert(readable->state == 1);
            // Simulate the next guide failing: scope exit still restores the first used clone.
            f.device.allocationFails = true;
            f.motion.desc.Format = 99;
            ID3D12Resource* missing = nullptr;
            assert(ReadableGuide(&f.device, &f.cmd, &f.motion, &missing) == nullptr);
        }
        assert(f.depth.state == 32 && (!clone || clone->state == 32));
        ++checks;
    }
    {
        Fixture f;
        f.output.state = 4;
        f.output.desc.Flags = 2;
        {
            ReadResourceScope exposure(&f.cmd, &f.output, 4);
            assert(f.output.state == 1);
        }
        assert(f.output.state == 4);
        f.output.state = 1;
        {
            RestoreResourceState cleanup { &f.cmd, &f.output, 1, 2 };
            cleanup.Restore();
        }
        assert(f.output.state == 2);
        ++checks;
    }
    // Actual production SRV validation, including hardware load support.
    for (int contract = 0; contract < 10; ++contract)
    {
        Fixture f;
        f.output.desc.Format = DXGI_FORMAT_R32_FLOAT;
        switch (contract)
        {
        case 1:
            f.output.desc.Dimension = 1;
            break;
        case 2:
            f.output.desc.DepthOrArraySize = 2;
            break;
        case 3:
            f.output.desc.SampleDesc.Count = 4;
            break;
        case 4:
            f.output.desc.Flags = D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
            break;
        case 5:
            f.output.desc.Width = 0;
            break;
        case 6:
            f.output.desc.MipLevels = 0;
            break;
        case 7:
            f.output.desc.Format = 999;
            break;
        case 8:
            f.device.formatSupported = false;
            break;
        case 9:
            f.output.desc.Format = DXGI_FORMAT_R32_TYPELESS;
            break;
        }
        assert(ExposureTextureUsable(&f.device, &f.output) == (contract == 0 || contract == 9));
        assert(!ExposureTextureUsable(&f.device, nullptr));
        ++checks;
    }
    {
        using namespace DlssNr::Exposure;
        const float nan = std::numeric_limits<float>::quiet_NaN();
        const float inf = std::numeric_limits<float>::infinity();
        for (float invalid : { nan, inf, -inf, 0.0f, -1.0f, 1e-6f, 1e6f })
        {
            assert(!ValidSample(invalid));
            assert(WhitePoint(1, true, 8, 1, invalid, 2, 0) == 8);
        }
        assert(ValidSample(0.5f));
        assert(PreExposure(inf) == 1 && PreExposure(nan) == 1);
        assert(Trim(nan) == 1);
        assert(WhitePoint(0, true, nan, 1, 0, 1, 0) == 1);
        for (unsigned source : { 0u, 1u, 2u, 3u })
        {
            assert(WhitePoint(source, false, 8, 1.5f, 0.5f, 2, 20) == 8);
            assert(!LiveWanted(source, false, true, false));
            assert(!LiveWanted(source, true, true, true));
            assert(!MeterWanted(source, true, true));
            assert(!LiveWanted(source, true, false, false));
            assert(LiveWanted(source, true, true, false) == (source == 1));
        }
        assert(WhitePoint(0, true, 8, 1.5f, 0.5f, 2, 20) == 8);
        assert(WhitePoint(1, true, 8, 1.5f, 0.5f, 2, 20) == 6);
        assert(WhitePoint(2, true, 8, 1.5f, 0.5f, 2, 20) == 20);
        assert(WhitePoint(2, true, 8, 1.5f, 0.5f, 2, inf) == 8);
        assert(WhitePoint(1, true, 8, 1.5f, 0.5f, inf, 20) == 3);
        assert(WhitePoint(1, true, 8, 1.5f, 0.5f, 2, 20, true) == 8);
        assert(!LiveWanted(1, true, true, false, true));
        bool wasGame = false;
        for (unsigned source : { 0u, 1u, 1u, 2u, 1u, 0u })
        {
            assert(InvalidateOnSourceChange(wasGame, source) == (source == 1 && !wasGame));
            wasGame = source == 1;
        }
        ++checks;
    }
    {
        Fixture f;
        trackingAccepted = false;
        {
            ScopedPreUpscale p(&f.cmd, &f.params, true);
            assert(!p.Swapped());
        }
        assert(trackingCalls == 1 && f.params.sets == 0 && f.device.allocations == 0 && f.cmd.barriers == 0);
        assert(DlssNr_Dx12::calls == 0);
        f.Restored();
        ++checks;
    }
    {
        Fixture f;
        f.output.desc.Width = 2560;
        f.output.desc.Height = 1440;
        infoLogs.clear();
        DlssNr::ReportSpatialContract(&f.params, &f.color, &f.output, true, 1280, 720);
        assert(infoLogs.size() == 1 && infoLogs[0].find("absent/failed") != std::string::npos);
        DlssNr::ReportSpatialContract(&f.params, &f.color, &f.output, true, 1280, 720);
        assert(infoLogs.size() == 1);
        f.params.numbers[NVSDK_NGX_Parameter_DLSS_Render_Subrect_Dimensions_Width] = 1280;
        f.params.numbers[NVSDK_NGX_Parameter_DLSS_Render_Subrect_Dimensions_Height] = 720;
        DlssNr::ReportSpatialContract(&f.params, &f.color, &f.output, true, 1280, 720);
        assert(infoLogs.size() == 2 && infoLogs.back().find("width-query=success") != std::string::npos);
        f.cfg.DlssNrWorkingScale = 2.0f;
        DlssNr::ReportSpatialContract(&f.params, &f.color, &f.output, true, 1280, 720);
        assert(infoLogs.size() == 4 && infoLogs.back().find("no spatial reduction") != std::string::npos);
        assert(f.params.sets == 0 && f.cmd.barriers == 0 && f.device.allocations == 0);
        ++checks;
    }
    {
        Fixture f;
        f.params.numbers.clear();
        ScopedPreUpscale p(&f.cmd, &f.params, true);
        assert(!p.Swapped() && p.Declined() && f.device.allocations == 0 && f.cmd.barriers == 0);
        f.Restored();
        ++checks;
    }
    {
        Fixture f;
        f.params.numbers["Flags"] = 0;
        f.motion.desc.Width = 1920;
        f.motion.desc.Height = 1080;
        ScopedPreUpscale p(&f.cmd, &f.params, true);
        assert(p.Swapped() && !DlssNr_Dx12::lastFrame.MotionVectorsLowResolution);
        assert(DlssNr_Dx12::lastFrame.DisplayWidth == 1920 && DlssNr_Dx12::lastFrame.DisplayHeight == 1080);
        assert(g_pre.width == 1280 && g_pre.height == 720);
        ++checks;
    }
    {
        Fixture f;
        f.params.numbers["Flags"] = 0;
        f.params.numbers.erase("OutWidth");
        f.params.numbers.erase("OutHeight");
        ScopedPreUpscale p(&f.cmd, &f.params, true);
        assert(!p.Swapped() && p.Declined() && f.device.allocations == 0 && f.cmd.barriers == 0);
        f.Restored();
        ++checks;
    }
    {
        Fixture f;
        f.params.numbers.erase("OutWidth");
        f.params.numbers.erase("OutHeight");
        ScopedPreUpscale p(&f.cmd, &f.params, true);
        assert(p.Swapped() && DlssNr_Dx12::lastFrame.MotionVectorsLowResolution);
        assert(DlssNr_Dx12::lastFrame.DisplayWidth == 0 && g_pre.width == 1280);
        ++checks;
    }
    // 2026-10-30, docs/dlssnr/design/dx12-robustness.md. A wrapper layer (ReShade through [Plugins] LoadReShade) hands
    // the pass a command list whose device is the wrapper while every resource reports the device underneath. The
    // pass follows the list: the model, the scratch and the cache owner are the list's device.
    {
        Fixture f;
        ID3D12Device wrapper;
        wrapper.luid = f.device.luid;
        wrapper.wraps = &f.device;
        f.cmd.device = &wrapper;
        {
            ScopedPreUpscale p(&f.cmd, &f.params, true);
            assert(p.Swapped() && !p.Declined());
        }
        assert(DlssNr_Dx12::createdOn == &wrapper && g_preDevice == &wrapper && g_nrDeviceOwner.device == &wrapper);
        assert(wrapper.allocations == 1 && f.device.allocations == 0 && DlssNr_Dx12::calls == 1);
        f.Restored();
        ++checks;
    }
    {
        Fixture f;
        ID3D12Device wrapper;
        wrapper.luid = f.device.luid;
        wrapper.wraps = &f.device;
        f.cmd.device = &wrapper;
        f.cfg.DlssNrStage = 0;
        DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params, nullptr, false, false);
        assert(DlssNr_Dx12::calls == 1 && DlssNr_Dx12::createdOn == &wrapper && g_nrDeviceOwner.device == &wrapper);
        ++checks;
    }
    // A list on the right adapter does not let a resource from another adapter in, in either route.
    for (unsigned stage : { 0u, 1u })
    {
        Fixture f;
        ID3D12Device wrapper, elsewhere;
        wrapper.luid = f.device.luid;
        wrapper.wraps = &f.device;
        f.cmd.device = &wrapper;
        f.cfg.DlssNrStage = stage;
        (stage == 0 ? f.output : f.color).device = &elsewhere;
        if (stage == 1)
        {
            ScopedPreUpscale p(&f.cmd, &f.params, true);
            assert(!p.Swapped());
        }
        else
            DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params, nullptr, false, false);
        assert(DlssNr_Dx12::calls == 0 && f.cmd.barriers == 0 && trackingCalls == 0);
        assert(wrapper.allocations == 0 && f.device.allocations == 0 && elsewhere.allocations == 0);
        assert(g_compose == nullptr && g_nrDeviceOwner.device == nullptr);
        ++checks;
    }

    // Colour with a mip chain before the upscaler: the pass would transition every subresource from the one state the
    // game declared for the texture, and its views and copies are of one mip. Declined, said, counted as a fallback,
    // and nothing is touched; the after-upscale pass serves the evaluate.
    for (unsigned mips : { 2u, 11u })
    {
        Fixture f;
        f.color.desc.MipLevels = mips;
        bool declined = false;
        {
            ScopedPreUpscale p(&f.cmd, &f.params, true);
            assert(!p.Swapped() && p.Declined());
            declined = p.Declined();
        }
        assert(f.device.allocations == 0 && f.cmd.barriers == 0 && trackingCalls == 0 && DlssNr_Dx12::calls == 0);
        assert(f.params.sets == 0 && g_coverage[1].totals.fallback == 1);
        assert(std::string(g_preStatus.load()).find("mip levels") != std::string::npos);
        f.Restored();
        DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params, nullptr, declined, false);
        assert(DlssNr_Dx12::calls == 1 && g_coverage[2].totals.calls == 1);
        ++checks;
    }

    // Several views drawn into one colour allocation (DlssNr_MultiView.h): two screens and the combined picture,
    // through the production seams, in both stages. Once the layout is found (the second frame's second view), no
    // evaluate reaches the pass, borrows the scratch or hands the frame to the other seam; each is counted and the
    // history is owed a reset for when the layout ends.
    for (unsigned stage : { 0u, 1u })
    {
        Fixture f;
        f.cfg.DlssNrStage = stage;
        const unsigned views[3][4] = { { 0, 0, 640, 720 }, { 640, 0, 640, 720 }, { 0, 0, 1280, 720 } };
        unsigned stoodDown = 0;
        for (uint64_t present = 200; present < 260; ++present)
        {
            State::Instance().frameCount = present;
            for (unsigned v = 0; v < 3; ++v)
            {
                f.params.numbers["Width"] = views[v][2];
                f.params.numbers["Height"] = views[v][3];
                f.params.numbers["X"] = views[v][0];
                f.params.numbers["Y"] = views[v][1];
                const bool found = present > 201 || (present == 201 && v > 0);
                const auto calls = DlssNr_Dx12::calls;
                const auto barriers = f.cmd.barriers;
                const auto sets = f.params.sets;
                DlssNr::g_resetOnReturn = false;
                bool declined = false;
                if (stage == 1)
                {
                    ScopedPreUpscale p(&f.cmd, &f.params, true);
                    declined = p.Declined();
                    if (found)
                        assert(!p.Swapped() && !declined);
                }
                DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params, nullptr, declined, false);
                if (found)
                {
                    ++stoodDown;
                    assert(DlssNr_Dx12::calls == calls && f.cmd.barriers == barriers && f.params.sets == sets);
                    assert(DlssNr::g_resetOnReturn.load());
                    assert(std::string(DlssNr::g_upscaleReason.load()).find("several views") != std::string::npos);
                }
                f.Restored();
            }
        }
        assert(stoodDown == 3 * 58 + 2);
        // One stand-down per evaluate: the first seam to ask stands it down and the other never runs the pass.
        assert(DlssNr::s_multiViews.StandDowns() == stoodDown);
        assert(warnLogs.size() == 1 && warnLogs[0].find("several views") != std::string::npos);
        ++checks;
    }
    // One view per frame, its size moving every frame: never a layout, every evaluate reaches the pass.
    {
        Fixture f;
        f.cfg.DlssNrStage = 0;
        for (uint64_t present = 300; present < 400; ++present)
        {
            State::Instance().frameCount = present;
            f.params.numbers["Width"] = 1000 + static_cast<unsigned>(present % 200);
            f.params.numbers["Height"] = 600 + static_cast<unsigned>(present % 100);
            DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params, nullptr, false, false);
        }
        assert(DlssNr_Dx12::calls == 100 && DlssNr::s_multiViews.StandDowns() == 0 && warnLogs.empty());
        ++checks;
    }

    // Two of the game's DLSS features in each frame (DlssNr_Pictures.h): the world and a smaller preview on its own
    // colour allocation, through the production seams in both stages and in either order. The world runs every frame;
    // the preview reaches no pass, borrows no scratch, is never declined to the other seam, and leaves the world's
    // status, coverage and history flag as they were. Releasing the preview changes nothing for the world.
    for (unsigned stage : { 0u, 1u })
        for (bool previewFirst : { false, true })
        {
            Fixture f;
            f.cfg.DlssNrStage = stage;
            ID3D12Resource previewColor { {}, &f.device }, previewOutput { {}, &f.device };
            NVSDK_NGX_Parameter preview = f.params;
            preview.typed["Color"] = &previewColor;
            preview.typed["Output"] = &previewOutput;
            preview.numbers["NVSDK_Width"] = 512;
            preview.numbers["NVSDK_Height"] = 512;
            preview.numbers["OutWidth"] = 1024;
            preview.numbers["OutHeight"] = 1024;
            using namespace DlssNr::RenderGeometry;
            const auto worldKey = Key(Api::D3D12, 41), previewKey = Key(Api::D3D12, 42);
            Remember(worldKey, ReadCreation(&f.params));
            Remember(previewKey, ReadCreation(&preview));
            auto evaluate = [&](uint64_t key, NVSDK_NGX_Parameter& params)
            {
                Scope geometry(true, key, &params);
                bool declined = false;
                if (stage == 1)
                {
                    ScopedPreUpscale p(&f.cmd, &params, true);
                    declined = p.Declined();
                    if (key == previewKey)
                        assert(!p.Swapped() && !declined);
                }
                DlssNr::EvaluateAfterUpscale(&f.cmd, &params, nullptr, declined, false);
            };
            const auto asideBefore = DlssNr::Pictures::g_asideEvaluates.load();
            unsigned previewRan = 0;
            const auto previewState = previewColor.state;
            for (uint64_t present = 500; present < 550; ++present)
            {
                State::Instance().frameCount = present;
                if (previewFirst && present == 500)
                {
                    // The preview evaluates first from the start: it is main until the clearly larger world takes over
                    // on its first evaluate, and is left aside from then on.
                    const auto before = DlssNr_Dx12::calls;
                    evaluate(previewKey, preview);
                    previewRan = DlssNr_Dx12::calls - before; // stage 1 may still be settling on its size
                    assert(DlssNr::Pictures::Instance().Main() == previewKey);
                    f.Stable(); // the world's size has been seen for 500 ms, as after a real takeover
                    evaluate(worldKey, f.params);
                    assert(DlssNr::Pictures::Instance().Main() == worldKey);
                }
                else if (previewFirst)
                {
                    const auto calls = DlssNr_Dx12::calls;
                    const auto barriers = f.cmd.barriers;
                    const auto reason = DlssNr::g_upscaleReason.load();
                    const auto sets = preview.sets;
                    DlssNr::g_resetOnReturn = false;
                    evaluate(previewKey, preview);
                    assert(DlssNr_Dx12::calls == calls && f.cmd.barriers == barriers && preview.sets == sets);
                    assert(!DlssNr::g_resetOnReturn.load() && DlssNr::g_upscaleReason.load() == reason);
                    evaluate(worldKey, f.params);
                }
                else
                {
                    evaluate(worldKey, f.params);
                    const auto calls = DlssNr_Dx12::calls;
                    const auto barriers = f.cmd.barriers;
                    const auto coverage = g_coverage[stage == 1 ? 1 : 0].totals.calls;
                    const auto reason = DlssNr::g_upscaleReason.load();
                    DlssNr::g_resetOnReturn = false;
                    evaluate(previewKey, preview);
                    assert(DlssNr_Dx12::calls == calls && f.cmd.barriers == barriers);
                    assert(g_coverage[stage == 1 ? 1 : 0].totals.calls == coverage);
                    assert(!DlssNr::g_resetOnReturn.load() && DlssNr::g_upscaleReason.load() == reason);
                }
                assert(preview.typed["Color"] == &previewColor && previewColor.state == previewState);
            }
            assert(DlssNr_Dx12::calls == 50 + previewRan);
            assert(DlssNr::Pictures::g_asideEvaluates.load() - asideBefore == (previewFirst ? 49 : 50));
            Forget(previewKey);
            evaluate(worldKey, f.params);
            assert(DlssNr_Dx12::calls == 51 + previewRan);
            Forget(worldKey);
            ++checks;
        }

    // The engagement funnel (DlssNr_Funnel.h) over every evaluate above, through the real EvaluateAfterUpscale: each one
    // with NR on ended exactly one way -- ran, or one named decline -- so the ladder balances.
    {
        const auto ladder = DlssNr::Funnel::Read(DlssNr::Funnel::Route::D3d12AfterUpscale);
        assert(ladder.eligible > 0 && ladder.ran > 0 && ladder.Declined() > 0);
        assert(ladder.Balanced() && "an evaluate left EvaluateAfterUpscale without a named outcome");
        ++checks;
    }

    // The present depth observer's scope (DlssNr_PresentDepthDx12.h) around the after-upscale entry: one is open while
    // the pass records on the game's list, and every evaluate above closed its own, whichever way it left.
    {
        Fixture f;
        f.cfg.DlssNrStage = 0;
        DlssNr_Dx12::observerScopes = 0;
        DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params, nullptr, false);
        assert(DlssNr_Dx12::calls == 1 && DlssNr_Dx12::observerScopes == 1);
        assert(DlssNr::PresentDepthDx12::InternalScope::open == 0 && "an evaluate left the observer's scope open");
        ++checks;
    }

    // A cut on a missing-guide frame survives before capture admission; after-upscale-only stays inert.
    {
        Fixture f;
        f.cfg.DlssNrStage = 0;
        f.cfg.DlssNrHookMethod = 2u;
        f.params.typed.erase("Depth");
        f.params.numbers["Reset"] = 1;
        auto& pending = DlssNr::PresentReset::Instance();
        assert(pending.Snapshot() == 0);
        DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params, nullptr, false);
        const auto ticket = pending.Snapshot();
        assert(ticket != 0 && DlssNr_Dx12::calls == 0);
        f.params.numbers["Reset"] = 0;
        DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params, nullptr, false);
        assert(pending.Snapshot() == ticket);
        pending.Confirm(ticket, true, true);
        f.params.numbers["Reset"] = 1;
        DlssNr::EvaluateAfterUpscale(nullptr, &f.params, nullptr, false);
        assert(pending.Snapshot() != 0);
        pending.Confirm(pending.Snapshot(), true, true);
        f.cfg.DlssNrStage = 1;
        DlssNr::EvaluateAfterUpscale(nullptr, &f.params, nullptr, false);
        assert(pending.Snapshot() == 0); // stage 1 owns this frame, even when its list is absent
        f.cfg.DlssNrStage = 0;
        f.cfg.DlssNrHookMethod = 1u;
        f.params.numbers["Reset"] = 1;
        DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params, nullptr, false);
        assert(pending.Snapshot() == 0);
        f.cfg.DlssNrHookMethod = 2u;
        f.cfg.DlssNrEnabled = false;
        DlssNr::EvaluateAfterUpscale(&f.cmd, &f.params, nullptr, false);
        assert(pending.Snapshot() == 0);
        ++checks;
    }

    assert(checks >= 56 && "ZERO COVERAGE");
    std::printf("PASS: %u boundary cases; allocation-failure and DRS loops: 1000 each\n", checks);
}
