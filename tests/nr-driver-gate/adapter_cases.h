int main()
{
    using namespace DlssNr;
    IdentifyGpu::gpus = {
        { { 7, 0 }, 0x1002, 0x163f, "AMD Custom GPU", {} },
        { { 7, 1 }, 0x10de, 0x2504, "NVIDIA GeForce RTX 3060", { 0x190, 0 } },
    };
    const auto ampere = ResolveAdapter(LUID { 7, 1 });
    assert(!ampere.Activate());
    assert(WorkingScale() == 0.5f && RRWorkingScale() == 0.5f);
    assert(!ResolveAdapter(LUID { 7, 1 }).Activate() && IdentifyGpu::reads == 1);
    assert(ResolveAdapter(LUID { 7, 2 }).Activate());
    assert(WorkingScale() == 1.0f && "an unknown LUID must not borrow the sole NVIDIA adapter");
    assert(AdapterRefusal() && ResolveAdapter(LUID { 7, 0 }).Activate());
    assert(ResolveAdapter(LUID {}).Activate());
    assert(!DriverGate::Refuses());

    // DXVK and vkd3d-proton can assign different LUIDs to the same hardware.
    State::Instance().isRunningOnLinux = true;
    assert(ResolveAdapter(LUID { 8, 2 }).Activate() && "one NVIDIA among two GPUs is ambiguous even on Proton");
    assert(ResolveAdapter(LUID { 7, 0 }).Activate() && "an exact non-NVIDIA match wins");
    const auto hybrid = IdentifyGpu::gpus;
    IdentifyGpu::gpus = {
        { { 12, 0 }, 0x10de, 0x2684, "NVIDIA GeForce RTX 4090", { 0x190, 0 }, 57688 },
        { { 13, 0 }, 0x1414, 0x8c, "Software adapter", {}, 0, true },
    };
    const auto translated = ResolveAdapter(LUID { 12, 1 });
    assert(!translated.Activate() && translated.automatic == 1.0f);
    assert(ResolveAdapter(LUID { 13, 0 }).Activate() && "never replace a matched software adapter");
    assert(ResolveAdapter(LUID {}).Activate() && "a null LUID is not a translated identity");
    IdentifyGpu::gpus.push_back(hybrid[1]);
    assert(ResolveAdapter(LUID { 14, 0 }).Activate() && "two hardware NVIDIA adapters are ambiguous");
    IdentifyGpu::gpus = { hybrid[1] };
    assert(!ResolveAdapter(LUID { 15, 0 }).Activate() && AutoWorkingScale() == 0.5f);
    State::Instance().isRunningOnLinux = false;
    assert(ResolveAdapter(LUID { 16, 0 }).Activate() && "native Windows requires the exact LUID");
    State::Instance().isRunningOnLinux = true;
    IdentifyGpu::gpus = { { { 17, 0 }, 0x10de, 0x2184, "NVIDIA GeForce GTX 1660", { 0x160, 8 } } };
    assert(ResolveAdapter(LUID { 17, 1 }).Activate() && "inference must not bypass the hardware check");
    IdentifyGpu::gpus = hybrid;
    State::Instance().isRunningOnLinux = false;

    // Present and dispatch share the cache, not each other's eligibility or scale.
    std::atomic<int> ready { 0 };
    auto exercise = [&](LUID luid, bool refuse, float scale)
    {
        ++ready;
        while (ready.load() < 2)
            std::this_thread::yield();
        for (int i = 0; i < 512; ++i)
        {
            const auto decision = ResolveAdapter(luid);
            assert((decision.Activate() != nullptr) == refuse);
            assert(WorkingScale(decision.automatic) == scale && RRWorkingScale(decision.automatic) == scale);
        }
    };
    std::thread dispatch(exercise, LUID { 7, 1 }, false, 0.5f);
    exercise(LUID { 7, 0 }, true, 1.0f);
    dispatch.join();

    const int reads = IdentifyGpu::reads;
    for (const auto name : { "AMD Radeon RX 6800", "AMD Radeon RX 7800 XT", "AMD Radeon RX 9070 XT", "Steam Deck" })
        assert(ResolveAdapter(0x1002, 0x2504, name).Activate());
    assert(ResolveAdapter(0x8086, 0x2504, "Intel Arc A770").Activate());
    assert(ResolveAdapter(0x1002, 0x2504, "NVIDIA GeForce RTX 3060").Activate());
    assert(IdentifyGpu::reads == reads && "a non-NVIDIA Vulkan device needs no DXGI lookup");

    // An unmatched PCI pair has the physical device's identity, not the desktop's.
    const auto ada = ResolveAdapter(0x10de, 0x2782, "NVIDIA GeForce RTX 4070 Ti");
    assert(!ada.Activate() && !AdapterRefusal() && WorkingScale() == 1.0f);
    assert(WorkingScale(ampere.automatic) == 0.5f && RRWorkingScale(ampere.automatic) == 0.5f);
    for (const auto name : { "NVIDIA GeForce RTX 2070 SUPER", "GeForce RTX 3080 Laptop GPU" })
    {
        assert(!ResolveAdapter(0x10de, 1, name).Activate());
        assert(WorkingScale() == 0.5f);
    }
    assert(!ResolveAdapter(0x10de, 2, "NVIDIA GeForce RTX 5090").Activate() && WorkingScale() == 1.0f);
    assert(ResolveAdapter(0x10de, 3, "NVIDIA GeForce GTX 1660 Ti").Activate());
    assert(ResolveAdapter(0x10de, 4, "unknown").Activate());
    assert(ResolveAdapter(0x10de, 0x2504, "NVIDIA GeForce GTX 1650").Activate());

    VkRenderAdapter native, present;
    assert(native.For(1, 1).Activate() && !skipSpoofing);
    assert(!present.For(2, 2).Activate() && WorkingScale() == 0.5f);
    assert(native.For(1, 1).Activate() && propertyReads == 2);
    assert(!native.For(2, 1).Activate() && !AdapterRefusal());
    assert(!native.For(2, 3).Activate() && propertyReads == 4);
    assert(native.For(0, 3).Activate() && propertyReads == 4);

    IdentifyGpu::gpus = {
        { { 1, 0 }, 0x10de, 1, "NVIDIA GPU", { 0x160, 7 } },
        { { 2, 0 }, 0x10de, 2, "NVIDIA GPU", { 0x160, 8 } },
        { { 3, 0 }, 0x10de, 3, "NVIDIA GPU", { 0x130, 2 } },
        { { 4, 0 }, 0x10de, 4, "NVIDIA GeForce RTX 2080", { 0x160, 4 } },
        { { 5, 0 }, 0x10de, 5, "NVIDIA GeForce RTX 3070", { 0, 0 } },
        { { 6, 0 }, 0x10de, 6, "NVIDIA GeForce RTX 4080", { 0x190, 8 } },
        { { 7, 0 }, 0x10de, 7, "NVIDIA GeForce RTX 5080", { 0x1b0, 7 } },
        { { 8, 0 }, 0x10de, 8, "NVIDIA GeForce RTX 2080", { 0x190, 0 }, 61664, true },
        { { 9, 0 }, 0x10de, 1, "NVIDIA GPU", { 0x160, 7 } },
        { { 11, 0 }, 0x10de, 11, "NVIDIA GeForce RTX 2080", { 0x190, 7 } },
    };
    for (unsigned id : { 1u, 2u, 3u, 8u })
        assert(ResolveAdapter({ id, 0 }).Activate());
    assert(!ResolveAdapter({ 11, 0 }).Activate() && WorkingScale() == 0.5f);
    for (unsigned id : { 4u, 5u, 6u, 7u })
    {
        assert(!ResolveAdapter({ id, 0 }).Activate());
        assert(!AdapterRefusal() && WorkingScale() == (id < 6 ? 0.5f : 1.0f));
    }
    // Neither duplicate PCI record may dictate the physical device's architecture.
    assert(!ResolveAdapter(0x10de, 1, "NVIDIA GeForce RTX 4050 Laptop GPU").Activate());
    assert(WorkingScale() == 1.0f);

    auto& cfg = *Config::Instance();
    cfg.DlssNrWorkingScale = 1.0f;
    cfg.DlssNrRRWorkingScale = 0.75f;
    assert(!ampere.Activate() && WorkingScale() == 1.0f && RRWorkingScale() == 0.75f);
    cfg.DlssNrWorkingScale.reset();
    assert(WorkingScale() == 0.5f && RRWorkingScale() == 0.75f);

    IdentifyGpu::gpus.clear();
    assert(ResolveAdapter({ 10, 0 }).Activate());
    IdentifyGpu::gpus.push_back({ { 10, 0 }, 0x10de, 1, "NVIDIA GeForce RTX 2060", { 0x160, 6 }, 57688 });
    assert(ResolveAdapter({ 10, 0 }).Activate() == DriverGate::kTooOldReason);
    State::Instance().isRunningOnLinux = true;
    assert(!ResolveAdapter(0x10de, 1, "NVIDIA GeForce RTX 2060").Activate());
    assert(WorkingScale() == 0.5f);
    assert(VkCreateFailure() && !DriverGate::Refuses());
    const int oldDriver = static_cast<int>(DriverGate::kNgxResultOutOfDate);
    g_fwd.lastCreate = &oldDriver;
    assert(VkCreateFailure() == DriverGate::kOutOfDateReason);
    assert(ampere.Activate() == DriverGate::kOutOfDateReason && "a cached adapter still sees driver refusal");
    assert(present.For(2, 2).Activate() == DriverGate::kOutOfDateReason);

    // Only the native probe's selection loop, never a real loader, device or model.
    skipSpoofing = true;
    assert(!SelectDevice({}, nullptr));
    assert(!SelectDevice({ 1, 3 }, nullptr));
    assert(SelectDevice({ 1, 2, 3 }, nullptr) == 2);
    assert(!SelectDevice({ 2, 4 }, nullptr));
    assert(SelectDevice({ 1, 2, 3, 4 }, "3") == 4);
    assert(!SelectDevice({ 1, 2, 3, 4 }, "2"));
    assert(!SelectDevice({ 2 }, "12"));
}
