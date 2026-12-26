static void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

static void unchanged()
{
    DLSSG_Common output;
    require(output.SetOptions(true), "first frame must dispatch");
    require(output.SetOptions(true), "unchanged frame must dispatch");
    require(StreamlineProxy::dlssgCalls.size() == 1, "identical successful DLSSG options were resent");
    require(StreamlineProxy::reflexCalls.size() == 1, "identical successful Reflex options were resent");
    require(StreamlineProxy::dlssgCalls.back().mode == sl::DLSSGMode::eOn, "DLSSG was not enabled");
    require(StreamlineProxy::reflexCalls.back().mode == sl::ReflexMode::eLowLatency,
            "default Reflex mode must keep low latency enabled");
}

static void retry(bool dlssg, bool invalidateGeneration)
{
    DLSSG_Common output;
    if (invalidateGeneration)
    {
        output.SetOptions(true);
        if (dlssg)
            ++StreamlineHooks::dlssgGeneration;
        else
            ++StreamlineHooks::reflexGeneration;
    }
    auto& result = dlssg ? StreamlineProxy::dlssgResult : StreamlineProxy::reflexResult;
    result = sl::Result::eErrorNotInitialized;
    output.SetOptions(true);
    result = sl::Result::eOk;
    output.SetOptions(true);
    const size_t expected = invalidateGeneration ? 3 : 2;
    require((dlssg ? StreamlineProxy::dlssgCalls.size() : StreamlineProxy::reflexCalls.size()) == expected,
            dlssg ? "failed DLSSG options must retry on the next frame"
                  : "failed Reflex options must retry on the next frame");
    output.SetOptions(true);
    require((dlssg ? StreamlineProxy::dlssgCalls.size() : StreamlineProxy::reflexCalls.size()) == expected,
            "retry success must populate the cache");
    require((dlssg ? StreamlineProxy::reflexCalls.size() : StreamlineProxy::dlssgCalls.size()) == 1,
            "one API failing must not invalidate the other API's successful cache");
}

static void generations()
{
    DLSSG_Common output;
    output.SetOptions(true);
    ++StreamlineHooks::dlssgGeneration;
    output.SetOptions(true);
    require(StreamlineProxy::dlssgCalls.size() == 2, "game DLSSG override must force a resend");
    require(StreamlineProxy::reflexCalls.size() == 1, "DLSSG override must not resend Reflex");
    ++StreamlineHooks::reflexGeneration;
    output.SetOptions(true);
    require(StreamlineProxy::dlssgCalls.size() == 2, "Reflex override must not resend DLSSG");
    require(StreamlineProxy::reflexCalls.size() == 2, "game Reflex override must force a resend");
}

// The Vulkan output drops back to the blocking mode while FG stays on, with nothing else changed (upstream 8dd0d6c3).
static void queueParallelism()
{
    using Mode = sl::DLSSGQueueParallelismMode;
    DLSSG_Common output;
    output.setQueueParallelism(Mode::eBlockNoClientQueues);
    output.SetOptions(true);
    output.SetOptions(true);
    require(StreamlineProxy::dlssgCalls.size() == 1, "an applied queue mode must not be resent");
    require(StreamlineProxy::dlssgCalls.back().queueParallelismMode == Mode::eBlockNoClientQueues,
            "the queue mode was not sent");
    Config::Instance()->FGDLSSGInterpolationCount = 3;
    output.SetOptions(true);
    require(StreamlineProxy::dlssgCalls.back().mode == sl::DLSSGMode::eOff &&
                StreamlineProxy::dlssgCalls.back().queueParallelismMode == Mode::eBlockNoClientQueues,
            "the MFG eOff must keep the queue mode of the eOn before it");
    output.SetOptions(true);
    output.setQueueParallelism(Mode::eBlockPresentingClientQueue);
    StreamlineProxy::dlssgResult = sl::Result::eErrorNotInitialized;
    output.SetOptions(true);
    StreamlineProxy::dlssgResult = sl::Result::eOk;
    output.SetOptions(true);
    require(StreamlineProxy::dlssgCalls.size() == 5, "a refused queue mode must retry on the next frame");
    require(StreamlineProxy::dlssgCalls.back().queueParallelismMode == Mode::eBlockPresentingClientQueue,
            "the fallback queue mode was not sent");
    output.SetOptions(true);
    require(StreamlineProxy::dlssgCalls.size() == 5, "the fallback queue mode must be cached");
}

static void mfgTransition()
{
    DLSSG_Common output;
    output.SetOptions(true);
    Config::Instance()->FGDLSSGInterpolationCount = 3;
    require(!output.SetOptions(true), "MFG count change must skip one dispatch");
    require(StreamlineProxy::dlssgCalls.size() == 2, "MFG count change must send eOff immediately");
    require(StreamlineProxy::dlssgCalls.back().mode == sl::DLSSGMode::eOff, "MFG transition omitted eOff");
    require(output.SetOptions(true), "MFG must resume on the next frame");
    require(StreamlineProxy::dlssgCalls.size() == 3, "MFG transition must resend eOn");
    require(StreamlineProxy::dlssgCalls.back().mode == sl::DLSSGMode::eOn, "MFG did not resume eOn");
    require(StreamlineProxy::dlssgCalls.back().numFramesToGenerate == 3, "MFG resumed with the wrong count");
    output.SetOptions(true);
    require(StreamlineProxy::dlssgCalls.size() == 3, "successful MFG restart was not cached");
}

static void mfgOffRetry()
{
    DLSSG_Common output;
    output.SetOptions(true);
    Config::Instance()->FGDLSSGInterpolationCount = 3;
    StreamlineProxy::dlssgResult = sl::Result::eErrorNotInitialized;
    for (int attempt = 0; attempt < 2; ++attempt)
    {
        require(!output.SetOptions(true), "failed MFG disable must keep dispatch paused");
        require(StreamlineProxy::dlssgCalls.back().mode == sl::DLSSGMode::eOff,
                "failed MFG disable must retry eOff, not resume eOn");
    }
    StreamlineProxy::dlssgResult = sl::Result::eOk;
    require(!output.SetOptions(true), "successful disable still needs one off frame");
    require(StreamlineProxy::dlssgCalls.size() == 4 && StreamlineProxy::dlssgCalls.back().mode == sl::DLSSGMode::eOff,
            "MFG disable was not retried until accepted");
    require(output.SetOptions(true), "MFG must resume after accepted disable");
    require(StreamlineProxy::dlssgCalls.size() == 5 && StreamlineProxy::dlssgCalls.back().mode == sl::DLSSGMode::eOn &&
                StreamlineProxy::dlssgCalls.back().numFramesToGenerate == 3,
            "MFG resume must send the requested count");
    output.SetOptions(true);
    require(StreamlineProxy::dlssgCalls.size() == 5, "resumed options must stay cached");
}

static void mfgCountReversal()
{
    DLSSG_Common output;
    output.SetOptions(true);
    Config::Instance()->FGDLSSGInterpolationCount = 3;
    require(!output.SetOptions(true), "count change must disable MFG");
    Config::Instance()->FGDLSSGInterpolationCount = 1;
    require(!output.SetOptions(true), "second count change must complete its disable");
    require(output.SetOptions(true), "MFG must resume at the latest count");
    require(StreamlineProxy::dlssgCalls.size() == 4 && StreamlineProxy::dlssgCalls.back().mode == sl::DLSSGMode::eOn &&
                StreamlineProxy::dlssgCalls.back().numFramesToGenerate == 1,
            "returning to the cached count must re-enable MFG after forced eOff");
}

static void mfgLatestCountRetry()
{
    DLSSG_Common output;
    output.SetOptions(true);
    Config::Instance()->FGDLSSGInterpolationCount = 3;
    StreamlineProxy::dlssgResult = sl::Result::eErrorNotInitialized;
    require(!output.SetOptions(true), "failed disable must pause dispatch");
    Config::Instance()->FGDLSSGInterpolationCount = 2;
    StreamlineProxy::dlssgResult = sl::Result::eOk;
    require(!output.SetOptions(true), "new count must still finish the pending disable");
    require(StreamlineProxy::dlssgCalls.back().mode == sl::DLSSGMode::eOff, "latest count must not skip the disable");
    StreamlineProxy::dlssgResult = sl::Result::eErrorNotInitialized;
    output.SetOptions(true);
    StreamlineProxy::dlssgResult = sl::Result::eOk;
    output.SetOptions(true);
    require(StreamlineProxy::dlssgCalls.size() == 5 && StreamlineProxy::dlssgCalls.back().mode == sl::DLSSGMode::eOn &&
                StreamlineProxy::dlssgCalls.back().numFramesToGenerate == 2,
            "failed resume must retry the latest requested count");
    output.SetOptions(true);
    require(StreamlineProxy::dlssgCalls.size() == 5, "successful latest-count resume must be cached");
}

static void mfgMenuTransition()
{
    DLSSG_Common output;
    output.SetOptions(true);
    MenuOverlayBase::visible = true;
    Config::Instance()->FGDLSSGInterpolationCount = 3;
    require(!output.SetOptions(true), "count change under the menu must disable MFG");
    output.SetOptions(true);
    require(StreamlineProxy::dlssgCalls.back().mode == sl::DLSSGMode::eOff &&
                (StreamlineProxy::dlssgCalls.back().flags & sl::DLSSGFlags::eRetainResourcesWhenOff),
            "menu must apply retain-resources after the forced count-change disable");
    MenuOverlayBase::visible = false;
    output.SetOptions(true);
    require(StreamlineProxy::dlssgCalls.back().mode == sl::DLSSGMode::eOn &&
                StreamlineProxy::dlssgCalls.back().numFramesToGenerate == 3 &&
                StreamlineProxy::dlssgCalls.back().flags == sl::DLSSGFlags {},
            "closing the menu must enable the latest count and clear retain-resources");
}

static void menu()
{
    DLSSG_Common output;
    output.SetOptions(true);
    MenuOverlayBase::visible = true;
    output.SetOptions(true);
    require(StreamlineProxy::dlssgCalls.size() == 2, "menu opening must resend DLSSG options");
    require(StreamlineProxy::dlssgCalls.back().mode == sl::DLSSGMode::eOff, "menu opening must disable DLSSG");
    require(StreamlineProxy::dlssgCalls.back().flags & sl::DLSSGFlags::eRetainResourcesWhenOff,
            "menu must retain DLSSG resources while disabled");
    require(ReflexHooks::frameCount == 0, "menu interlock must clear interpolated frame telemetry");
    output.SetOptions(true);
    require(StreamlineProxy::dlssgCalls.size() == 2, "unchanged menu state must stay cached");
    MenuOverlayBase::visible = false;
    output.SetOptions(true);
    require(StreamlineProxy::dlssgCalls.size() == 3, "closing menu must resend DLSSG options");
    require(StreamlineProxy::dlssgCalls.back().mode == sl::DLSSGMode::eOn, "closing menu must resume DLSSG");
    require(StreamlineProxy::dlssgCalls.back().flags == sl::DLSSGFlags {}, "closing menu must clear retain flag");
}

static void menuDetection()
{
    constexpr auto detection = sl::DLSSGFlags::eEnableFullscreenMenuDetection;
    DLSSG_Common output;
    output.SetOptions(true);
    require(!(StreamlineProxy::dlssgCalls.back().flags & detection), "menu detection must be off by default");
    Config::Instance()->FGDLSSGFullscreenMenuDetection = true;
    output.SetOptions(true);
    output.SetOptions(true);
    require(StreamlineProxy::dlssgCalls.size() == 2 && (StreamlineProxy::dlssgCalls.back().flags & detection),
            "turning menu detection on must resend DLSSG options once");
    State::Instance().activeFgNvngx = FGNvngxReplacement::Nukem;
    output.SetOptions(true);
    require(!(StreamlineProxy::dlssgCalls.back().flags & detection), "an nvngx replacement has no menu detection");
}

static void dynamicReflex()
{
    DLSSG_Common output;
    ReflexHooks::markers = true;
    Config::Instance()->FGDLSSGForceDMFG = true;
    Config::Instance()->FGDLSSGReflexBoost = true;
    output.SetOptions(false);
    require(StreamlineProxy::dlssgCalls.back().mode == sl::DLSSGMode::eDynamic, "DMFG mode was ignored");
    require(StreamlineProxy::dlssgCalls.back().dynamicTargetFrameRate == 120.0f, "DMFG target was ignored");
    require(StreamlineProxy::reflexCalls.back().mode == sl::ReflexMode::eLowLatencyWithBoost,
            "Reflex boost was ignored");
    require(!StreamlineProxy::reflexCalls.back().useMarkersToOptimize,
            "Vulkan must not optimize with markers that do not reach its Streamline");
    output.SetOptions(true);
    require(StreamlineProxy::reflexCalls.size() == 2 && StreamlineProxy::reflexCalls.back().useMarkersToOptimize,
            "D3D12 marker change must resend Reflex options");
    Config::Instance()->FGDLSSGFramerateTargetDMFG = 144.0f;
    output.SetOptions(true);
    require(StreamlineProxy::dlssgCalls.size() == 2 &&
                StreamlineProxy::dlssgCalls.back().dynamicTargetFrameRate == 144.0f,
            "changed DMFG target must resend options");
}

static void fgEnabledMatrix()
{
    // Literal expectations: non-DLSSG input, SL1, SL2/game off, SL2/game on.
    struct Case
    {
        bool force;
        std::optional<bool> enabled;
        FGOutput output;
        bool expected[4];
    };
    const Case cases[] = {
        { false, false, FGOutput::DLSSG, { false, false, false, false } },
        { false, true, FGOutput::DLSSG, { true, true, true, true } },
        { false, std::nullopt, FGOutput::DLSSG, { false, false, false, true } },
        { true, false, FGOutput::DLSSG, { false, false, false, false } },
        { true, true, FGOutput::DLSSG, { true, true, true, true } },
        { true, std::nullopt, FGOutput::DLSSG, { true, true, true, true } },
        { false, false, FGOutput::FSRFG, { false, false, false, false } },
        { false, true, FGOutput::FSRFG, { true, true, true, true } },
        { false, std::nullopt, FGOutput::FSRFG, { false, false, false, true } },
        { true, false, FGOutput::FSRFG, { false, false, false, false } },
        { true, true, FGOutput::FSRFG, { true, true, true, true } },
        { true, std::nullopt, FGOutput::FSRFG, { false, false, false, true } },
    };
    int failures = 0;
    for (const auto& row : cases)
    {
        for (int route = 0; route < 4; ++route)
        {
            Config config;
            config.FGEnabled.set_from_config(row.enabled);
            config.FGDLSSGForceDMFG.set_from_config(row.force);
            auto& state = State::Instance();
            state.activeFgOutput = row.output;
            state.activeFgInput = route == 0 ? FGInput::FSRFG : FGInput::DLSSG;
            state.streamlineVersion.major = route == 1 ? 1 : 2;
            state.dlssgInputGameEnabled = route != 2;
            if (config.IsFGEnabled() != row.expected[route])
            {
                ++failures;
                std::cerr << "FG policy mismatch: force=" << row.force
                          << " enabled=" << (row.enabled ? (*row.enabled ? "on" : "off") : "auto")
                          << " output=" << static_cast<int>(row.output) << " route=" << route << '\n';
            }
        }
    }
    require(failures == 0, "IsFGEnabled matrix violated explicit-off or auto policy");
    std::cout << "PASS 48 FG enabled combinations\n";
}

static void fgEnabledToggles()
{
    Config config;
    auto& state = State::Instance();
    state.activeFgOutput = FGOutput::DLSSG;
    state.activeFgInput = FGInput::DLSSG;
    state.streamlineVersion.major = 2;
    state.dlssgInputGameEnabled = false;
    config.FGDLSSGForceDMFG = true;
    require(config.IsFGEnabled(), "auto must preserve ForceDMFG even when the game is off");
    // The follow-game hotkey uses a volatile override, then returns to auto.
    config.FGEnabled.set_volatile_value(!config.IsFGEnabled());
    require(!config.IsFGEnabled(), "volatile hotkey off must win over ForceDMFG");
    require(!config.FGEnabled.value_for_config().has_value(), "volatile off must keep auto on disk");
    config.FGEnabled = std::optional<bool> {};
    require(config.IsFGEnabled(), "returning to auto must restore ForceDMFG");
    // The menu and explicit hotkey mode persist the new value.
    config.FGEnabled = true;
    config.FGEnabled = !config.IsFGEnabled();
    require(!config.IsFGEnabled(), "explicit hotkey off must win over ForceDMFG");
    require(config.FGEnabled.value_for_config() == false, "explicit off must survive saving");
    config.FGEnabled = !config.IsFGEnabled();
    require(config.IsFGEnabled(), "second explicit hotkey press must enable FG again");
    require(config.FGDLSSGForceDMFG.value_or_default(), "off/on must preserve dynamic mode preference");
}

static void liveCount()
{
    DLSSG_Common output;
    output.liveCountChange = true;
    require(output.SetOptions(true), "first frame must dispatch");
    Config::Instance()->FGDLSSGInterpolationCount = 3;
    require(output.SetOptions(true), "a custom Vulkan provider must take the live count without an off frame");
    require(StreamlineProxy::dlssgCalls.size() == 2 && StreamlineProxy::dlssgCalls.back().mode == sl::DLSSGMode::eOn &&
                StreamlineProxy::dlssgCalls.back().numFramesToGenerate == 3,
            "live count must be sent directly as eOn with the new multiplier");
    Config::Instance()->FGDLSSGInterpolationCount = 2;
    StreamlineProxy::dlssgResult = sl::Result::eErrorNotInitialized;
    require(!output.SetOptions(true), "a refused live count must report the failed options write");
    require(StreamlineProxy::dlssgCalls.back().mode == sl::DLSSGMode::eOn,
            "a refused live count must not turn into the legacy eOff restart");
    StreamlineProxy::dlssgResult = sl::Result::eOk;
    require(output.SetOptions(true), "the refused live count must retry successfully");
    require(StreamlineProxy::dlssgCalls.size() == 4 && StreamlineProxy::dlssgCalls.back().numFramesToGenerate == 2,
            "live count retry must use the latest multiplier");
}

static void outOfVramNote()
{
    // eWarnOutOfVRAM is only a warning: Streamline applied the options. It is noted for [DlssNr] ReleaseWhenOff's
    // release decision (docs/dlssnr/design/release-when-off.md), and the options are sent again on every frame until
    // the warning ends, so the note stays recent.
    DLSSG_Common output;
    require(output.SetOptions(true), "first frame must dispatch");
    const auto before = DlssNr::MemoryRelease::lastOutOfVramMs.load(std::memory_order_relaxed);
    ++StreamlineHooks::dlssgGeneration; // an identical write is cached out; a game override forces the resend
    StreamlineProxy::dlssgResult = sl::Result::eWarnOutOfVRAM;
    require(output.SetOptions(true), "options applied with a warning must not stop the frame");
    const auto noted = DlssNr::MemoryRelease::lastOutOfVramMs.load(std::memory_order_relaxed);
    require(noted != 0 && noted != before, "an eWarnOutOfVRAM result must be noted");
    require(DlssNr::MemoryRelease::SinceOutOfVram(DlssNr::MemoryRelease::NowMs()).has_value(),
            "the note must read as recent on the same clock");
    require(output.SetOptions(true), "still over the budget, still applied");
    require(StreamlineProxy::dlssgCalls.size() == 3, "the warning must be polled while it lasts");
    StreamlineProxy::dlssgResult = sl::Result::eOk;
    require(output.SetOptions(true), "back under the budget");
    require(output.SetOptions(true), "unchanged options");
    require(StreamlineProxy::dlssgCalls.size() == 4, "the cache must work again once the warning ends");
}

int main(int argc, char** argv)
{
    try
    {
        require(argc == 2, "expected a case name");
        const std::string name = argv[1];
        if (name == "unchanged")
            unchanged();
        else if (name == "dlssg-retry")
            retry(true, false);
        else if (name == "reflex-retry")
            retry(false, false);
        else if (name == "queue-parallelism")
            queueParallelism();
        else if (name == "generations")
            generations();
        else if (name == "dlssg-generation-retry")
            retry(true, true);
        else if (name == "reflex-generation-retry")
            retry(false, true);
        else if (name == "mfg-transition")
            mfgTransition();
        else if (name == "mfg-off-retry")
            mfgOffRetry();
        else if (name == "mfg-count-reversal")
            mfgCountReversal();
        else if (name == "mfg-latest-count-retry")
            mfgLatestCountRetry();
        else if (name == "mfg-menu-transition")
            mfgMenuTransition();
        else if (name == "menu")
            menu();
        else if (name == "menu-detection")
            menuDetection();
        else if (name == "dynamic-reflex")
            dynamicReflex();
        else if (name == "fg-enabled-matrix")
            fgEnabledMatrix();
        else if (name == "fg-enabled-toggles")
            fgEnabledToggles();
        else if (name == "live-count")
            liveCount();
        else if (name == "out-of-vram-note")
            outOfVramNote();
        else
            throw std::runtime_error("unknown case");
        std::cout << "PASS " << name << '\n';
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "FAIL " << (argc > 1 ? argv[1] : "unknown") << ": " << error.what() << '\n';
        return 1;
    }
}
