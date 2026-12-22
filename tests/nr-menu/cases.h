int main()
{
    Config c;
    ImGui::Reset();
    ImGui::actions["Minimum brightness"] = .75;
    DlssNr::RenderDarkeningFloor(&c, false);
    assert(c.DlssNrMinRatio.value == .75f && ImGui::actions.empty());
    ImGui::Reset();
    ImGui::actions["Reset##minRatio"] = true;
    DlssNr::RenderDarkeningFloor(&c, false);
    assert(c.DlssNrMinRatio.value == 0 && ImGui::actions.empty());
    c.DlssNrUseProxy = true;
    ImGui::Reset();
    DlssNr::RenderDarkeningFloor(&c, false);
    assert(!ImGui::Saw("Minimum brightness"));
    ImGui::Reset();
    DlssNr::RenderDarkeningFloor(&c, true);
    assert(ImGui::Saw("Minimum brightness"));
    c.DlssNrUseProxy = false;
    auto run = [&](bool vulkan = false)
    {
        DlssNr::RenderPassControls(&c, vulkan);
        assert(ImGui::stack.empty());
        assert(ImGui::actions.empty());
    };
    ImGui::Reset();
    run(true);
    assert(!ImGui::Saw("Requested passes###nrPassCount"));
    assert(c.writes == 0);
    // The Vulkan chain's first slice is portable decisions only. Even saved D3D12 pass settings
    // must not expose unavailable controls, rewrite the request or discard the saved overrides.
    for (unsigned count = 1; count <= DlssNr::PassConfig::MaxPasses; ++count)
    {
        c.snapshot.Count = count;
        c.snapshot.Individual = true;
        c.overrides[9].Intensity = 0.25f;
        ImGui::Reset();
        run(true);
        assert(!ImGui::Saw("Requested passes###nrPassCount"));
        assert(!ImGui::Saw("Individual pass settings###nrIndividualPassSettings"));
        assert(!ImGui::Saw("Edit pass###nrEditPass"));
        assert(c.snapshot.Count == count && c.snapshot.Individual);
        assert(c.overrides.at(9).Intensity == 0.25f && c.writes == 0);
    }
    c.snapshot = {};
    c.overrides.clear();
    ImGui::Reset();
    c.DlssNrUseProxy.value = true;
    run();
    assert(!ImGui::Saw("Individual pass settings###nrIndividualPassSettings"));
    assert(c.writes == 0);
    ImGui::Reset();
    c.DlssNrUseProxy.value = false;
    run();
    assert(ImGui::Saw("Requested passes###nrPassCount"));
    assert(!ImGui::Saw("Interpass clamp###nrPassClamp"));
    assert(!ImGui::Saw("Pass feedback###nrPassFeedback"));
    assert(!ImGui::Saw("Edit pass###nrEditPass"));
    assert(c.writes == 0);
    ImGui::Reset();
    ImGui::actions["Individual pass settings###nrIndividualPassSettings"] = true;
    run();
    assert(c.snapshot.Individual);
    assert(!ImGui::Saw("1/Inherit all master settings###nrClearPass"));
    assert(c.overrides.empty());
    ImGui::Reset();
    ImGui::actions["1/Intensity/Override###override"] = true;
    run();
    assert(c.overrides.at(0).Intensity == 1.0f);
    assert(ImGui::Saw("1/Intensity/Intensity"));
    ImGui::Reset();
    ImGui::actions["1/Intensity/Intensity"] = 0.5;
    run();
    assert(c.overrides.at(0).Intensity == 0.5f);
    ImGui::Reset();
    ImGui::actions["1/Intensity/Override###override"] = false;
    run();
    assert(c.overrides.empty());
    assert(!ImGui::Saw("1/Intensity/Intensity"));
    c.master.Intensity = 1.7f;
    ImGui::Reset();
    ImGui::actions["1/Intensity/Override###override"] = true;
    run();
    assert(c.overrides.at(0).Intensity == 1.7f);
    ImGui::Reset();
    ImGui::actions["1/Inherit all master settings###nrClearPass"] = true;
    run();
    assert(c.overrides.empty());
    ImGui::Reset();
    ImGui::actions["Requested passes###nrPassCount"] = 3;
    ImGui::actions["Edit pass###nrEditPass"] = 3;
    run();
    assert(c.snapshot.Count == 3);
    assert(ImGui::Saw("Interpass clamp###nrPassClamp"));
    assert(ImGui::Saw("Pass feedback###nrPassFeedback"));
    ImGui::Reset();
    ImGui::actions["Interpass clamp###nrPassClamp"] = true;
    ImGui::actions["Pass feedback###nrPassFeedback"] = 0.65;
    run();
    assert(c.DlssNrPassClamp.value);
    assert(std::abs(c.DlssNrPassFeedback.value - 0.65f) < 1e-5f);
    ImGui::Reset();
    ImGui::actions["Reset##passFeedback"] = true;
    run();
    assert(c.DlssNrPassFeedback.value == 1.0f);
    DlssNr::passClampAvailable = false;
    ImGui::Reset();
    run();
    assert(!ImGui::Saw("Interpass clamp###nrPassClamp"));
    assert(!ImGui::Saw("Pass feedback###nrPassFeedback"));
    DlssNr::passClampAvailable = true;
    // Re-apply: offered from the second pass on, never written as an explicit false, and not without its shader.
    ImGui::Reset();
    ImGui::actions["3/Re-apply previous change###nrPassReapply"] = true;
    run();
    assert(c.overrides.at(2).Reapply == true);
    assert(ImGui::Saw("3/Re-apply gain###nrReapplyGain"));
    ImGui::Reset();
    ImGui::actions["3/Re-apply gain###nrReapplyGain"] = 1.25;
    run();
    assert(c.DlssNrReapplyGain.value == 1.25f);
    ImGui::Reset();
    ImGui::actions["3/Reset##reapplyGain"] = true;
    run();
    assert(c.DlssNrReapplyGain.value == 0.81f);
    ImGui::Reset();
    ImGui::actions["3/Re-apply previous change###nrPassReapply"] = false;
    run();
    assert(c.overrides.empty());
    assert(!ImGui::Saw("3/Re-apply gain###nrReapplyGain"));
    DlssNr::reapplyAvailable = false;
    ImGui::Reset();
    run();
    assert(!ImGui::Saw("3/Re-apply previous change###nrPassReapply"));
    DlssNr::reapplyAvailable = true;
    ImGui::Reset();
    ImGui::actions["Edit pass###nrEditPass"] = 1;
    run();
    assert(!ImGui::Saw("1/Re-apply previous change###nrPassReapply"));
    ImGui::Reset();
    ImGui::actions["Edit pass###nrEditPass"] = 3;
    run();
    ImGui::Reset();
    ImGui::actions["3/Local structure/Override###override"] = true;
    ImGui::actions["3/Local tone/Override###override"] = true;
    ImGui::actions["3/Skin structure/Override###override"] = true;
    ImGui::actions["3/Model preset/Override###override"] = true;
    ImGui::actions["3/Model preset/Model preset"] = 2;
    ImGui::actions["3/Style/Override###override"] = true;
    ImGui::actions["3/Style/Style"] = 1;
    ImGui::actions["3/autoMask/Override auto skin mask###nrMaskOverride"] = true;
    ImGui::actions["3/autoMask/Auto skin mask###nrPassMask"] = false;
    run();
    auto third = c.overrides.at(2);
    assert(third.LocalStructure == 1.0f && third.LocalTone == 1.0f && third.SkinStructure == -1.0f &&
           third.Preset == 2 && third.Style == 1 && third.AutoMask == false);
    ImGui::Reset();
    ImGui::actions["Requested passes###nrPassCount"] = 1;
    run();
    assert(!ImGui::Saw("Edit pass###nrEditPass"));
    assert(c.overrides.at(2) == third);
    ImGui::Reset();
    ImGui::actions["Individual pass settings###nrIndividualPassSettings"] = false;
    run();
    assert(c.overrides.at(2) == third);
    assert(!ImGui::Saw("1/Intensity/Override###override"));
    ImGui::Reset();
    ImGui::actions["Requested passes###nrPassCount"] = 3;
    ImGui::actions["Individual pass settings###nrIndividualPassSettings"] = true;
    ImGui::actions["Edit pass###nrEditPass"] = 3;
    run();
    assert(c.overrides.at(2) == third);
    ImGui::Reset();
    ImGui::actions["3/Inherit all master settings###nrClearPass"] = true;
    run();
    assert(c.overrides.empty());
    // Ten passes (bounded-chain.md, "Ten passes"): the count goes to ten, one pass selector edits any of them, and
    // the cost is said under the count from two passes up.
    const std::string cost = "Cost: %ux the model's GPU time and %u model instances in video memory.";
    assert(ImGui::sliderRanges.at("Requested passes###nrPassCount") == std::pair(1, 10));
    assert(std::count(ImGui::texts.begin(), ImGui::texts.end(), cost + "|3|3") == 1);
    ImGui::Reset();
    ImGui::actions["Requested passes###nrPassCount"] = 10;
    ImGui::actions["Edit pass###nrEditPass"] = 10;
    run();
    assert(c.snapshot.Count == 10);
    assert(ImGui::sliderRanges.at("Edit pass###nrEditPass") == std::pair(1, 10));
    assert(std::count(ImGui::texts.begin(), ImGui::texts.end(), cost + "|10|10") == 1);
    ImGui::Reset();
    ImGui::actions["10/Intensity/Override###override"] = true;
    ImGui::actions["10/Style/Override###override"] = true;
    ImGui::actions["10/Style/Style"] = 2;
    run();
    assert(c.overrides.size() == 1 && c.overrides.at(9).Intensity == c.master.Intensity &&
           c.overrides.at(9).Style == 2u);
    assert(!ImGui::Saw("9/Intensity/Override###override") && !ImGui::Saw("1/Intensity/Override###override"));
    ImGui::Reset();
    ImGui::actions["Requested passes###nrPassCount"] = 11;
    run();
    assert(c.snapshot.Count == 10);
    ImGui::Reset();
    ImGui::actions["Requested passes###nrPassCount"] = -4;
    run();
    assert(c.snapshot.Count == 1);
    assert(std::none_of(ImGui::texts.begin(), ImGui::texts.end(),
                        [&](const std::string& t) { return t.starts_with(cost); }));
    assert(c.overrides.at(9).Style == 2u); // reducing the count keeps the tenth pass's edits
    ImGui::Reset();
    ImGui::actions["Requested passes###nrPassCount"] = 10;
    ImGui::actions["Edit pass###nrEditPass"] = 10;
    run();
    ImGui::Reset();
    ImGui::actions["10/Inherit all master settings###nrClearPass"] = true;
    run();
    assert(c.overrides.empty());
    ImGui::Reset();
    ImGui::actions["Requested passes###nrPassCount"] = 3;
    ImGui::actions["Edit pass###nrEditPass"] = 3;
    run();
    assert(c.snapshot.Count == 3);
    // One weight set: the per-pass preset override is not drawn at all (DEVELOPMENT.md rule 2).
    DlssNr::ModelLog::configCount = 1;
    ImGui::Reset();
    run();
    assert(!ImGui::Saw("3/Model preset/Override###override"));
    assert(ImGui::Saw("3/Style/Override###override"));
    DlssNr::ModelLog::configCount = -1;
    ImGui::Reset();
    run();
    assert(ImGui::Saw("3/Model preset/Override###override"));
    // Auto mask off: skin is drawn but inert, so a click on its override writes nothing.
    c.master.AutoMask = false;
    ImGui::Reset();
    ImGui::actions["3/Skin structure/Override###override"] = true;
    run();
    assert(ImGui::shownDisabled.count("3/Skin structure/Override###override"));
    assert(c.overrides.empty());
    c.master.AutoMask = true;
    ImGui::Reset();
    ImGui::actions["3/Skin structure/Override###override"] = true;
    run();
    assert(c.overrides.at(2).SkinStructure == -1.0f);
    // Model cadence (docs/dlssnr/design/model-cadence.md, DEVELOPMENT.md rule 2): nothing on native Vulkan; with the
    // driver proxy or without the shader, no control and one line only when a cadence is configured; the
    // frame-generation opt-in, smoothing (cadence-smoothing.md) and the status line only above a cadence of 1; a
    // hand-edited out-of-range value reads as off.
    const std::string combo = "Model cadence###nrCadence", optIn = "Allow with frame generation###nrCadenceFrameGen";
    const std::string smooth = "Smooth the model's frames###nrCadenceSmoothing";
    const std::string adaptive = "Adapt cadence to motion###nrCadenceAdaptive";
    auto cadence = [&](bool vulkan = false)
    {
        DlssNr::RenderCadenceControls(&c, vulkan);
        assert(ImGui::stack.empty());
        assert(ImGui::actions.empty());
    };
    auto said = [](const char* text)
    {
        return std::any_of(ImGui::texts.begin(), ImGui::texts.end(),
                           [&](const std::string& s) { return s.find(text) != std::string::npos; });
    };
    c.DlssNrCadence.value = 2;
    ImGui::Reset();
    cadence(true);
    assert(!ImGui::Saw(combo) && !ImGui::Saw(optIn) && !ImGui::Saw(smooth) && !ImGui::Saw(adaptive) &&
           ImGui::texts.empty());
    c.DlssNrUseProxy.value = true;
    c.DlssNrCadence.value = 1;
    ImGui::Reset();
    cadence();
    assert(!ImGui::Saw(combo) && ImGui::texts.empty());
    c.DlssNrCadence.value = 2;
    ImGui::Reset();
    cadence();
    assert(!ImGui::Saw(combo) && !ImGui::Saw(optIn) && !ImGui::Saw(smooth) && !ImGui::Saw(adaptive) &&
           ImGui::texts.size() == 1 && said("driver proxy"));
    c.DlssNrUseProxy.value = false;
    DlssNr::cadenceAvailable = false;
    ImGui::Reset();
    cadence();
    assert(!ImGui::Saw(combo) && ImGui::texts.size() == 1 && said("no model cadence shader"));
    DlssNr::cadenceAvailable = true;
    c.DlssNrCadence.value = 1;
    ImGui::Reset();
    cadence();
    assert(ImGui::Saw(combo) && !ImGui::Saw(optIn) && !ImGui::Saw(smooth) && !ImGui::Saw(adaptive));
    ImGui::Reset();
    ImGui::actions[combo] = 1;
    cadence();
    assert(c.DlssNrCadence.value == 2);
    ImGui::Reset();
    cadence();
    assert(ImGui::Saw(combo) && ImGui::Saw(optIn) && ImGui::Saw(smooth) && !c.DlssNrCadenceWithFrameGen.value);
    ImGui::Reset();
    ImGui::actions[adaptive] = true;
    cadence();
    assert(c.DlssNrCadenceAdaptive.value);
    ImGui::Reset();
    ImGui::actions[optIn] = true;
    cadence();
    assert(c.DlssNrCadenceWithFrameGen.value);
    ImGui::Reset();
    ImGui::actions[smooth] = true;
    cadence();
    assert(c.DlssNrCadenceSmoothing.value);
    ImGui::Reset();
    ImGui::actions[smooth] = false;
    cadence();
    assert(!c.DlssNrCadenceSmoothing.value);
    ImGui::Reset();
    ImGui::actions[combo] = 3;
    cadence();
    assert(c.DlssNrCadence.value == 4);
    ImGui::Reset();
    ImGui::actions[combo] = 0;
    cadence();
    assert(c.DlssNrCadence.value == 1);
    ImGui::Reset();
    cadence();
    assert(ImGui::Saw(combo) && !ImGui::Saw(optIn));
    c.DlssNrCadence.value = 9;
    ImGui::Reset();
    cadence();
    assert(ImGui::Saw(combo) && !ImGui::Saw(optIn) && !ImGui::Saw(smooth) && !ImGui::Saw(adaptive));
    // The light limiter at any cadence (docs/dlssnr/design/light-limiter.md, DEVELOPMENT.md rule 2): nothing on native Vulkan,
    // under the driver proxy or without the cadence shader (its bytecode); a three-way choice that writes only its key; a
    // hand-edited out-of-range value reads as off.
    const std::string limiterCombo = "Light limiter###nrLightLimiter";
    auto limiter = [&](bool vulkan = false)
    {
        DlssNr::RenderLightLimiter(&c, vulkan);
        assert(ImGui::stack.empty());
        assert(ImGui::actions.empty());
    };
    c.DlssNrLightLimiter.value = 0;
    c.DlssNrUseProxy.value = false;
    DlssNr::cadenceAvailable = true;
    ImGui::Reset();
    limiter(true);
    assert(!ImGui::Saw(limiterCombo) && ImGui::sections.empty());
    c.DlssNrUseProxy.value = true;
    ImGui::Reset();
    limiter();
    assert(!ImGui::Saw(limiterCombo));
    c.DlssNrUseProxy.value = false;
    DlssNr::cadenceAvailable = false;
    ImGui::Reset();
    limiter();
    assert(!ImGui::Saw(limiterCombo));
    DlssNr::cadenceAvailable = true;
    ImGui::Reset();
    limiter();
    assert(ImGui::Saw(limiterCombo) && c.DlssNrLightLimiter.value == 0);
    ImGui::Reset();
    ImGui::actions[limiterCombo] = 1;
    limiter();
    assert(c.DlssNrLightLimiter.value == 1);
    ImGui::Reset();
    ImGui::actions[limiterCombo] = 2;
    limiter();
    assert(c.DlssNrLightLimiter.value == 2);
    ImGui::Reset();
    ImGui::actions[limiterCombo] = 0;
    limiter();
    assert(c.DlssNrLightLimiter.value == 0);
    c.DlssNrLightLimiter.value = 7;
    ImGui::Reset();
    limiter();
    assert(ImGui::Saw(limiterCombo) && c.DlssNrLightLimiter.value == 7);
    c.DlssNrLightLimiter.value = 0;
    // Detail stability (docs/dlssnr/design/detail-stability.md): nothing on native Vulkan or under the proxy; the blend and the
    // repeat hold only once it is on; each writes only its key.
    const std::string stabilityBox = "Detail stability###nrDetailStability";
    const std::string stabilityBlend = "Detail stability blend###nrDetailStabilityBlend";
    const std::string stabilityHold = "Hold repeated frames###nrDetailStabilityHold";
    auto stability = [&](bool vulkan = false)
    {
        DlssNr::RenderDetailStability(&c, vulkan);
        assert(ImGui::stack.empty());
        assert(ImGui::actions.empty());
    };
    c.DlssNrDetailStability.value = false;
    c.DlssNrUseProxy.value = false;
    ImGui::Reset();
    stability(true);
    assert(!ImGui::Saw(stabilityBox));
    c.DlssNrUseProxy.value = true;
    ImGui::Reset();
    stability();
    assert(!ImGui::Saw(stabilityBox));
    c.DlssNrUseProxy.value = false;
    ImGui::Reset();
    stability();
    assert(ImGui::Saw(stabilityBox) && !ImGui::Saw(stabilityBlend) && !ImGui::Saw(stabilityHold));
    ImGui::Reset();
    ImGui::actions[stabilityBox] = true;
    stability();
    assert(c.DlssNrDetailStability.value);
    ImGui::Reset();
    stability();
    assert(ImGui::Saw(stabilityBox) && ImGui::Saw(stabilityBlend) && ImGui::Saw(stabilityHold));
    ImGui::Reset();
    ImGui::actions[stabilityHold] = true;
    stability();
    assert(c.DlssNrDetailStabilityHold.value);
    ImGui::Reset();
    ImGui::actions[stabilityBox] = false;
    stability();
    assert(!c.DlssNrDetailStability.value);
    // Frame breaks (docs/dlssnr/design/frame-breaks.md): nothing on native Vulkan or under the proxy; one checkbox that writes only
    // its key.
    const std::string standDownBox = "Hold NR off when it alternates###nrSkipStandDown";
    auto standDown = [&](bool vulkan = false)
    {
        DlssNr::RenderSkipStandDown(&c, vulkan);
        assert(ImGui::stack.empty());
        assert(ImGui::actions.empty());
    };
    c.DlssNrSkipStandDown.value = false;
    c.DlssNrUseProxy.value = false;
    ImGui::Reset();
    standDown(true);
    assert(!ImGui::Saw(standDownBox));
    c.DlssNrUseProxy.value = true;
    ImGui::Reset();
    standDown();
    assert(!ImGui::Saw(standDownBox));
    c.DlssNrUseProxy.value = false;
    ImGui::Reset();
    standDown();
    assert(ImGui::Saw(standDownBox) && !c.DlssNrSkipStandDown.value);
    ImGui::Reset();
    ImGui::actions[standDownBox] = true;
    standDown();
    assert(c.DlssNrSkipStandDown.value);
    ImGui::Reset();
    ImGui::actions[standDownBox] = false;
    standDown();
    assert(!c.DlssNrSkipStandDown.value);
    // The player view exposes appearance and capture; full-only settings remain untouched.
    Config simple;
    simple.master.Preset = 1;
    simple.snapshot.Count = 3;
    simple.snapshot.Individual = true;
    simple.overrides[0].Intensity = 0.4f;
    const auto saved = simple.overrides;
    auto view = [&](bool vk = false) { return DlssNr::RenderSimpleView(&simple, vk, 1.0f); };
    ImGui::Reset();
    assert(view());
    assert(ImGui::Saw("Show all settings") && ImGui::Saw("Detail strength"));
    assert(!ImGui::Saw("Model preset") && !ImGui::Saw("Requested passes###nrPassCount"));
    assert(DlssNr::pairCaptureCalls == 1 && simple.writes == 0 &&
           ImGui::sections == std::vector<std::string> { "Compare" });
    ImGui::Reset();
    ImGui::actions["Detail strength"] = 0.65;
    assert(view() && simple.DlssNrTransferStrength.value == 0.65f);
    assert(simple.master.Preset == 1 && simple.snapshot.Count == 3 && simple.overrides == saved);
    ImGui::Reset();
    ImGui::actions["Show all settings"] = true;
    assert(view() && simple.DlssNrShowAllSettings.value); // one view per frame
    ImGui::Reset();
    assert(!view() && ImGui::shown == std::vector<std::string> { "Show all settings" });
    ImGui::Reset();
    ImGui::actions["Show all settings"] = false;
    assert(view());
    ImGui::Reset();
    simple.timing.Enabled = true;
    assert(view() && DlssNr::GpuTiming::reads == 0);
    assert(!ImGui::Saw("Model preset") && simple.overrides == saved);
    ImGui::Reset();
    assert(view(true) && !ImGui::Saw("Requested passes###nrPassCount"));
    simple.DlssNrUseProxy = true;
    ImGui::Reset();
    assert(view() && !ImGui::Saw("Requested passes###nrPassCount"));
    ImGui::Reset();
    ImGui::actions["Reset##detail"] = true;
    assert(view() && simple.DlssNrTransferStrength.value == 1.0f);
    simple.DlssNrUseProxy = false;
    ImGui::Reset();
    ImGui::actions["Apply the model"] = false;
    ImGui::actions["Hold frame"] = true;
    ImGui::actions["Compare"] = 2;
    ImGui::actions["Split"] = 0.4;
    assert(view() && !simple.DlssNrApplyModel.value && simple.DlssNrHoldFrame.value);
    assert(simple.DlssNrCompare.value == 2 && simple.DlssNrCompareSplit.value == 0.4f);
    assert(ImGui::Saw("Split") && !ImGui::Saw("Zoom"));
    ImGui::Reset();
    ImGui::actions["Compare"] = 1;
    ImGui::actions["Zoom"] = 1.6;
    assert(view() && simple.DlssNrCompareZoom.value == 1.6f && !ImGui::Saw("Split"));
    ImGui::Reset();
    ImGui::actions["Compare"] = 0;
    assert(view() && !ImGui::Saw("Split") && !ImGui::Saw("Zoom"));
    // The look table itself: every value inside its control's range, every look distinct and found as itself.
    for (size_t i = 0; i < DlssNr::Looks::kLooks.size(); ++i)
    {
        const auto& v = DlssNr::Looks::kLooks[i].Value;
        assert(v.Intensity >= 0.0f && v.Intensity <= 2.0f && v.Style <= 2);
        assert(v.LocalStructure >= 0.0f && v.LocalStructure <= 2.0f && v.LocalTone >= 0.0f && v.LocalTone <= 2.0f);
        assert(v.SkinStructure >= -1.0f && v.SkinStructure <= 2.0f);
        assert(v.ColourStrength >= 0.0f && v.ColourStrength <= 4.0f && v.DetailStrength >= 0.0f &&
               v.DetailStrength <= 2.0f);
        assert(DlssNr::Looks::Find(v) == static_cast<int>(i));
        auto nearMiss = v;
        nearMiss.Intensity += 0.01f;
        assert(DlssNr::Looks::Find(nearMiss) != static_cast<int>(i));
    }
    // Looks (docs/dlssnr/design/looks.md): named from the current values; a pick writes the master settings through the
    // locked setter and colour/detail directly; anything else reads Custom.
    simple.DlssNrUseProxy = false;
    ImGui::Reset();
    assert(view());
    assert(ImGui::Saw("Look###nrLook=Default"));
    ImGui::Reset();
    ImGui::actions["Look###nrLook/Subtle"] = 1;
    assert(view());
    assert(simple.master.LocalStructure == 0.7f && simple.master.LocalTone == 0.3f && !simple.master.AutoMask);
    ImGui::Reset();
    assert(view());
    assert(ImGui::Saw("Look###nrLook=Subtle"));
    ImGui::Reset();
    ImGui::actions["Look###nrLook/Gentle"] = 1;
    assert(view());
    assert(simple.master.Intensity == 0.5f && simple.master.AutoMask && simple.DlssNrColourStrength.value == 0.5f &&
           simple.DlssNrTransferStrength.value == 0.85f);
    simple.master.Intensity = 0.42f;
    ImGui::Reset();
    assert(view());
    assert(ImGui::Saw("Look###nrLook=Custom"));
    ImGui::Reset();
    ImGui::actions["Look###nrLook/Cinematic"] = 1;
    assert(view());
    assert(simple.master.Style == 2 && simple.master.Intensity == 1.0f && simple.DlssNrColourStrength.value == 1.0f);
    ImGui::Reset();
    ImGui::actions["Look###nrLook/Default"] = 1;
    assert(view());
    {
        auto expected = DlssNrResolvedPassSettings {};
        expected.Preset = simple.master.Preset; // looks never touch the weight set
        assert(simple.master == expected && simple.DlssNrTransferStrength.value == 1.0f);
    }
    // De-jitter motion vectors: D3D12 only, hidden on native Vulkan or without shader bytecode.
    {
        Config dj {};
        ImGui::Reset();
        DlssNr::RenderDejitterControl(&dj, true);
        assert(!ImGui::Saw("De-jitter motion vectors###nrDejitterMvs"));
        DlssNr::dejitterAvailable = false;
        ImGui::Reset();
        DlssNr::RenderDejitterControl(&dj, false);
        assert(!ImGui::Saw("De-jitter motion vectors###nrDejitterMvs"));
        DlssNr::dejitterAvailable = true;
        ImGui::Reset();
        ImGui::actions["De-jitter motion vectors###nrDejitterMvs"] = true;
        DlssNr::RenderDejitterControl(&dj, false);
        assert(ImGui::Saw("De-jitter motion vectors###nrDejitterMvs") && dj.DlssNrDejitterMotionVectors.value);
    }
    std::cout << "PASS: simple/full visibility, same Config writes, retained hidden settings, preset and backend "
                 "gates, read-only timing and balanced item widths\n";
    std::cout << "PASS: 33 scripted menu frames: unsupported paths, inheritance, seven fields, clear, retained "
                 "inactive passes, preset hidden at one weight set, skin inert with the mask off; model cadence hidden "
                 "on native Vulkan, a line only under the proxy or without its shader, the frame-generation opt-in and "
                 "smoothing only above a cadence of 1\n";
}
