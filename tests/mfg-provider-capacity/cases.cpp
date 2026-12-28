
void require(bool yes, const char* why)
{
    if (!yes)
        throw std::runtime_error(why);
}
void roundTrip()
{
    auto* cfg = Config::Instance();
    cfg->Save();
    std::string saved;
    require(cfg->ini.Save(saved) >= 0, "INI save failed");
    Config reloaded;
    require(reloaded.ini.LoadData(saved) >= 0, "INI load failed");
    reloaded.Read();
    require(reloaded.FGDLSSGOverrideInterpolationCount.value() == 3, "saved 4x preference was lost");
}
int main(int argc, char** argv)
{
    assert(argc == 2);
    const std::string name = argv[1];
    auto* cfg = Config::Instance();
    cfg->ini.SetValue("DLSSG", "OverrideInterpolationCount", "3");
    cfg->Read();
    auto& state = State::Instance();
    const sl::ViewportHandle viewport { 0 };
    sl::DLSSGOptions options {};
    options.mode = sl::DLSSGMode::eOn;
    options.numFramesToGenerate = 1;
    auto set = [&] { return StreamlineHooks::hkslDLSSGSetOptions(viewport, options); };
    auto get = [&]
    {
        sl::DLSSGState response {};
        return StreamlineHooks::hkslDLSSGGetState(viewport, response, &options);
    };
    if (name == "setter-preference" || name == "getter-preference")
    {
        if (name == "setter-preference")
        {
            require(set() == sl::Result::eOk, "setter failed");
            require(Provider::sent.numFramesToGenerate == 1, "limited provider received unsupported count");
        }
        else
            require(get() == sl::Result::eOk, "getter failed");
        roundTrip();
    }
    else if (name == "setter-refresh" || name == "getter-refresh")
    {
        if (name == "setter-refresh")
            set();
        else
            get();
        require(state.dlssgMfgMax == 1, "first provider capacity missing");
        // The original 4x preference must recover without another user/config write.
        Provider::max = 3;
        ++MfgUnlock::generation; // Load/patch event, including patching at the same entry point.
        if (name == "getter-refresh")
            StreamlineHooks::RebindGetter(Provider::NewGet);
        if (name == "setter-refresh")
            set();
        else
            get();
        require(state.dlssgMfgMax == 3, "new/patched provider capacity stayed latched at 1");
        set();
        require(Provider::sent.numFramesToGenerate == 3, "4x preference did not recover");
        roundTrip();
    }
    else if (name == "downgrade")
    {
        Provider::max = 3;
        set();
        Provider::max = 1;
        ++MfgUnlock::generation;
        set();
        require(state.dlssgMfgMax == 1 && Provider::sent.numFramesToGenerate == 1, "provider downgrade ignored");
        roundTrip();
    }
    else if (name == "query-failure")
    {
        Provider::max = 3;
        get();
        Provider::max = 1;
        Provider::result = sl::Result::eErrorNotInitialized;
        require(get() != sl::Result::eOk, "failed query claimed success");
        require(state.dlssgMfgMax == 3, "failed query replaced last valid capacity");
        Provider::result = sl::Result::eOk;
        Provider::max = 0;
        get();
        require(state.dlssgMfgMax == 3, "zero capacity accepted");
        Provider::max = 6;
        get();
        require(state.dlssgMfgMax == 3, "out-of-range capacity accepted");
        roundTrip();
    }
    else if (name == "old-structs")
    {
        for (unsigned version : { 1u, 2u, 3u, 4u })
        {
            Provider::max = version < 3 ? 1 : 3;
            sl::DLSSGState response {};
            response.structVersion = version;
            StreamlineHooks::hkslDLSSGGetState(viewport, response, &options);
            require(response.structVersion == version, "caller struct version overwritten");
            require(state.dlssgMfgMax == static_cast<int>(Provider::max), "old caller missed new capacity");
        }
        roundTrip();
    }
    else if (name == "menu-transitions")
    {
        set(); // A limited provider must not replace the preference the hotkey remembers.
        auto& ratio = cfg->FGDLSSGOverrideInterpolationCount;
        const int saved = ratio.has_value() ? ratio.value() : -1;
        ratio = 0;
        set();
        require(Provider::sent.mode == sl::DLSSGMode::eOff, "hotkey off ignored");
        ratio = saved;
        set();
        roundTrip();
        ratio.reset(); // The menu's Default action, after a capacity clamp.
        get();
        set();
        require(!ratio.has_value() && !ratio.value_for_config().has_value(), "Default revived the old override");
        require(Provider::sent.numFramesToGenerate == 1, "Default did not use the game's count");
    }
    else if (name == "stable-queries")
    {
        for (unsigned i = 0; i < 64; ++i)
            set();
        require(Provider::gets == 1, "stable SetOptions queried the provider more than once");
        require(MfgUnlock::tries == 1, "stable SetOptions retried the patcher");
        Provider::max = 3;
        ++MfgUnlock::generation;
        for (unsigned i = 0; i < 64; ++i)
            set();
        require(Provider::gets == 2 && MfgUnlock::tries == 2, "new generation did not query exactly once");
        require(Provider::sent.numFramesToGenerate == 3, "new generation did not recover 4x");
        roundTrip();
    }
    else if (name == "setter-rebind")
    {
        set();
        Provider::max = 3;
        StreamlineHooks::RebindGetter(Provider::NewGet); // Wrapper-only rebind, no snippet generation event.
        for (unsigned i = 0; i < 64; ++i)
            set();
        require(Provider::gets == 2 && MfgUnlock::tries == 2, "getter rebind did not query exactly once");
        require(Provider::sent.numFramesToGenerate == 3, "getter rebind kept the previous wrapper's cap");
        roundTrip();
    }
    else if (name == "game-get-free")
    {
        for (unsigned i = 0; i < 16; ++i)
            get();
        require(Provider::gets == 16 && MfgUnlock::tries == 0, "game GetState invoked the patcher or extra queries");
        for (unsigned i = 0; i < 16; ++i)
            set();
        require(Provider::gets == 16 && MfgUnlock::tries == 0, "setter ignored the game's cached response");
        ++MfgUnlock::generation;
        Provider::max = 3;
        get();
        set();
        require(Provider::gets == 17 && MfgUnlock::tries == 0, "new game response did not refresh the generation");
        require(Provider::sent.numFramesToGenerate == 3, "game response did not recover 4x");
    }
    else if (name == "patch-during-probe")
    {
        MfgUnlock::patchOnTry = true;
        set();
        set();
        require(Provider::gets == 1 && MfgUnlock::tries == 1, "patcher's own generation caused a second query");
        ++MfgUnlock::generation;
        Provider::duringGet = [] { ++MfgUnlock::generation; };
        set();
        set();
        set();
        require(Provider::gets == 3 && MfgUnlock::tries == 3, "generation arriving during a query was lost");
    }
    else if (name == "game-count-held")
    {
        cfg->FGDLSSGOverrideInterpolationCount.reset();
        options.numFramesToGenerate = 2;
        set();
        require(Provider::sent.numFramesToGenerate == 2, "the game's count changed with the unlock out of the way");
        MfgUnlock::withoutGates = true;
        set();
        require(Provider::sent.numFramesToGenerate == 1, "a count over a closed provider's maximum went out");
        require(Provider::sent.mode == sl::DLSSGMode::eOn, "frame generation went off instead of down to 2x");
        // A provider that reports more takes what it reports.
        Provider::max = 3;
        ++MfgUnlock::generation;
        set();
        require(Provider::sent.numFramesToGenerate == 2, "a count within the maximum changed");
        options.numFramesToGenerate = 5;
        set();
        require(Provider::sent.numFramesToGenerate == 3, "a count over the maximum went out");
        // An answer from an earlier provider holds nothing.
        ++MfgUnlock::generation;
        Provider::result = sl::Result::eErrorNotInitialized;
        set();
        require(Provider::sent.numFramesToGenerate == 5, "a stale maximum held the new provider");
        // Off stays off.
        Provider::result = sl::Result::eOk;
        options.mode = sl::DLSSGMode::eOff;
        set();
        require(Provider::sent.mode == sl::DLSSGMode::eOff, "off was turned on");
    }
    else if (name == "auto-off")
    {
        cfg->FGDLSSGOverrideInterpolationCount.reset();
        set();
        require(!cfg->FGDLSSGOverrideInterpolationCount.has_value(), "auto preference materialized");
        cfg->FGDLSSGOverrideInterpolationCount = 0;
        set();
        require(Provider::sent.mode == sl::DLSSGMode::eOff, "explicit off overridden");
    }
    else if (name == "ampere-create-refused" || name == "ampere-options-refused")
    {
        MfgUnlock::ampere.Finish(true);
        options.flags = sl::DLSSGFlags::eRetainResourcesWhenOff;
        if (name == "ampere-options-refused")
        {
            // Over the VRAM budget is a warning, not the refusal that ends the unlock
            Provider::setResult = sl::Result::eWarnOutOfVRAM;
            set();
            StreamlineHooks::followDlssgProviderLimit();
            require(Provider::sent.mode == sl::DLSSGMode::eOn, "a VRAM warning ended the unlock");
            Provider::setResult = sl::Result::eErrorInvalidParameter;
        }
        require(set() == Provider::setResult && Provider::sent.mode == sl::DLSSGMode::eOn, "first request changed");
        Provider::setResult = sl::Result::eOk;
        if (name == "ampere-create-refused")
            MfgUnlock::RefuseBelowAda("CreateFeature(11)", 1);
        StreamlineHooks::followDlssgProviderLimit();
        require(Provider::sent.mode == sl::DLSSGMode::eOff, "refusal did not replay off");
        require(std::to_underlying(Provider::sent.flags) == 0, "resources retained after refusal");
        options.mode = sl::DLSSGMode::eAuto;
        cfg->FGDLSSGOverrideForceDMFG = true;
        set();
        require(Provider::sent.mode == sl::DLSSGMode::eOff, "auto/dynamic defeated refusal");
    }
    else if (name == "own-fg-replaces")
    {
        // OptiScaler makes the FG swapchain (OptiFG + XeFG), so the game's DLSS-G hooks were cleared at plugin load
        // (retoque/hooks/Streamline_OwnFgSwapchain.h): its DLSS-G goes out off, without retained resources, whatever it
        // or the ratio override asks, and its own request is still what PauseWithoutFrameGen reads
        const auto retain = []
        {
            return (std::to_underlying(Provider::sent.flags) &
                    std::to_underlying(sl::DLSSGFlags::eRetainResourcesWhenOff)) != 0;
        };
        options.flags = sl::DLSSGFlags::eRetainResourcesWhenOff;
        state.activeFgInput = FGInput::Upscaler;
        state.activeFgOutput = FGOutput::XeFG;
        require(set() == sl::Result::eOk && Provider::sent.mode == sl::DLSSGMode::eOn && retain(),
                "not replaced yet: the game's DLSS-G changed");
        state.gameDlssgReplacedByOwnFg = true;
        require(set() == sl::Result::eOk && Provider::sent.mode == sl::DLSSGMode::eOff, "replaced DLSS-G not off");
        require(!retain(), "replaced DLSS-G kept its resources");
        require(state.dlssgGameRequestsFg, "the game's own request was lost");
        options.mode = sl::DLSSGMode::eAuto;
        set();
        require(Provider::sent.mode == sl::DLSSGMode::eOff, "auto turned the replaced DLSS-G on");
        options.mode = sl::DLSSGMode::eOn;
        Provider::setResult = sl::Result::eErrorInvalidParameter;
        require(set() == sl::Result::eErrorInvalidParameter, "the refusal was not returned to the game");
        Provider::setResult = sl::Result::eOk;
        state.activeFgInput = FGInput::DLSSG; // feeding the game's DLSS-G is not replacing it
        set();
        require(Provider::sent.mode == sl::DLSSGMode::eOn && retain(), "FG Input DLSSG forced the game's DLSS-G off");
    }
    else if (name.starts_with("reflex-status-"))
    {
        // [DLSSG] HideTransientReflexStatus through the production getter (dlssg-transient-reflex-status.md): only the
        // Reflex bit, only while the game asks for DLSS-G, on unless the INI turns it off.
        constexpr auto reflex = sl::DLSSGStatus::eFailReflexNotDetectedAtRuntime;
        constexpr auto hdr = sl::DLSSGStatus::eFailHDRFormatNotSupported;
        Provider::status = reflex | hdr;
        if (name == "reflex-status-option-off")
        {
            cfg->ini.SetValue("DLSSG", "HideTransientReflexStatus", "false");
            cfg->FGDLSSGHideTransientReflexStatus.set_from_config(std::optional<bool>(false));
        }
        if (name != "reflex-status-fg-off")
            require(set() == sl::Result::eOk && state.dlssgGameRequestsFg, "the game's FG request was not recorded");
        sl::DLSSGState response {};
        if (name == "reflex-status-old-struct")
            response.structVersion = sl::kStructVersion1;
        require(StreamlineHooks::hkslDLSSGGetState(viewport, response, &options) == sl::Result::eOk, "get failed");
        const auto expected = name == "reflex-status-hidden" || name == "reflex-status-old-struct" ? hdr : reflex | hdr;
        require(response.status == expected, "wrong status shown to the game");
    }
    else if (name == "pause-request-failed")
    {
        // PauseWithoutFrameGen's signal: a call Streamline refused changed nothing (kkyleeb21's D18, 3f61eb29)
        require(set() == sl::Result::eOk && state.dlssgGameRequestsFg, "accepted FG on not recorded");
        options.mode = sl::DLSSGMode::eOff;
        Provider::setResult = sl::Result::eErrorInvalidParameter;
        require(set() == sl::Result::eErrorInvalidParameter, "the refusal was not returned to the game");
        require(state.dlssgGameRequestsFg, "a refused FG off was recorded as the game's request");
        Provider::setResult = sl::Result::eOk;
        set();
        require(!state.dlssgGameRequestsFg, "accepted FG off not recorded");
        options.mode = sl::DLSSGMode::eOn;
        Provider::setResult = sl::Result::eWarnOutOfVRAM; // applied, over the VRAM budget
        require(set() == sl::Result::eWarnOutOfVRAM, "the warning was not returned to the game");
        require(state.dlssgGameRequestsFg, "FG on applied with a VRAM warning was not recorded");
        options.mode = sl::DLSSGMode::eOff;
        set();
        require(!state.dlssgGameRequestsFg, "FG off applied with a VRAM warning was not recorded");
        options.mode = sl::DLSSGMode::eOn;
        state.activeFgOutput = FGOutput::DLSSG; // our own DLSS-G: the game's call goes out as off
        Provider::setResult = sl::Result::eErrorNotInitialized;
        set();
        require(!state.dlssgGameRequestsFg, "a refused call on the own-DLSS-G path was recorded");
        Provider::setResult = sl::Result::eOk;
        set();
        require(Provider::sent.mode == sl::DLSSGMode::eOff && state.dlssgGameRequestsFg,
                "the own-DLSS-G path lost the game's accepted request");
    }
    else if (name == "pause-request-viewports")
    {
        // A second DLSS-G viewport stands the pause down: one signal can't follow two (kkyleeb21's D18, 3f61eb29)
        const sl::ViewportHandle second { 1 };
        auto setOn = [&](const sl::ViewportHandle& v, sl::DLSSGMode mode)
        {
            options.mode = mode;
            return StreamlineHooks::hkslDLSSGSetOptions(v, options);
        };
        setOn(viewport, sl::DLSSGMode::eOn);
        require(state.dlssgGameRequestsFg, "first viewport's FG on not recorded");
        Provider::setResult = sl::Result::eErrorInvalidParameter;
        setOn(second, sl::DLSSGMode::eOff);
        require(!StreamlineDlssgRequest::MultipleViewports(state.dlssgGameViewports),
                "a refused call from another viewport counted as a second viewport");
        Provider::setResult = sl::Result::eOk;
        setOn(second, sl::DLSSGMode::eOff);
        require(StreamlineDlssgRequest::MultipleViewports(state.dlssgGameViewports), "second viewport not seen");
        require(state.dlssgGameRequestsFg, "a second viewport's FG off was recorded");
        require(Provider::sent.mode == sl::DLSSGMode::eOff, "the second viewport's call did not reach Streamline");
        setOn(viewport, sl::DLSSGMode::eOff);
        require(state.dlssgGameRequestsFg, "after two viewports, no viewport sets the signal");
    }
    else if (name == "pause-request-replay")
    {
        // The menu's replay of the game's last request is ours, not the game's: before the game's first call it goes
        // out on viewport 0 and must not make the game's own viewport look like a second one
        StreamlineHooks::updateDlssgOptions();
        require(Provider::sent.mode == sl::DLSSGMode::eOff, "the replay did not reach Streamline");
        const sl::ViewportHandle game { 3 };
        options.mode = sl::DLSSGMode::eOn;
        StreamlineHooks::hkslDLSSGSetOptions(game, options);
        require(!StreamlineDlssgRequest::MultipleViewports(state.dlssgGameViewports),
                "our replay before the game's first call counted as a viewport");
        require(state.dlssgGameRequestsFg, "the game's FG on not recorded after our replay");
        StreamlineHooks::updateDlssgOptions();
        require(Provider::sent.mode == sl::DLSSGMode::eOn, "the replay did not repeat the game's request");
        options.mode = sl::DLSSGMode::eOff;
        StreamlineHooks::hkslDLSSGSetOptions(game, options);
        require(!state.dlssgGameRequestsFg && !StreamlineDlssgRequest::MultipleViewports(state.dlssgGameViewports),
                "the game's FG off after a replay not recorded");
    }
    else
        throw std::runtime_error("unknown case");
    std::cout << "PASS: " << name << "\n";
}
