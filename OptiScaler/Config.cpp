#include "pch.h"

#include "Config.h"
#include <framegen/dlssg/DlssgPresetPolicy.h>

#include "Util.h"
#include "dlssnr/DlssNr_ModelFile.h"

#include "nvapi/fakenvapi.h"
#include <misc/IdentifyGpu.h>

#include <SimpleIni.h>

#include <charconv>
#include <cmath>

static CSimpleIniA ini;

// Plugins can read and write the ini from their own threads
static std::recursive_mutex iniMutex;

static inline int64_t GetTicks()
{
    LARGE_INTEGER ticks;

    if (!QueryPerformanceCounter(&ticks))
        return 0;

    return ticks.QuadPart;
}

static inline bool isInteger(const std::string& str, int& value)
{
    std::istringstream iss(str);
    return (iss >> value) && iss.eof();
}

static inline bool isUInt(const std::string& str, uint32_t& value)
{
    std::istringstream iss(str);
    return (iss >> value) && iss.eof();
}

static inline bool isFloat(std::string_view str, float& value)
{
    while (!str.empty() && (str.front() == ' ' || str.front() == '\t' || str.front() == '\n' || str.front() == '\r' ||
                            str.front() == '\f' || str.front() == '\v'))
        str.remove_prefix(1);

    const bool hadPlus = str.starts_with('+');
    if (hadPlus)
        str.remove_prefix(1);

    if (str.empty() || (hadPlus && str.starts_with('-')))
        return false;

    std::string normalized;
    if (str.find('.') == std::string_view::npos)
    {
        const size_t comma = str.find(',');
        if (comma != std::string_view::npos && str.find(',', comma + 1) == std::string_view::npos)
        {
            normalized.assign(str);
            normalized[comma] = '.';
            str = normalized;
        }
    }

    float parsed = 0.0f;
    const auto [end, error] = std::from_chars(str.data(), str.data() + str.size(), parsed);
    if (error != std::errc() || end != str.data() + str.size() || !std::isfinite(parsed))
        return false;

    value = parsed;
    return true;
}

// [DlssNr] ModelFile: nullopt for auto (also empty or blank), the value as written otherwise.
static std::optional<std::string> NamedModelFile(const char* value)
{
    const std::string text = value != nullptr ? value : "";
    if (DlssNr::ModelFile::IsAuto(text))
        return std::nullopt;
    return text;
}

Config::Config()
{
    absoluteFileName = Util::DllPath().parent_path() / fileName;
    Reload(absoluteFileName);
    _belowAdaUnlockAtStart = FGDLSSGBelowAdaUnlock.value_or_default();

    // [DlssNr] Dx11SceneStage is a startup choice: the native D3D11 scene route is admitted or not for the process.
    _dlssNrDx11SceneStageAtStart = DlssNrDx11SceneStage.value_or_default();
    // [DlssNr] ModelFile as the first load left it, the default when that load failed; never changed after, so no
    // later reload or menu save makes a loader use another file in this process (retoque/dlssnr/DlssNr_ModelFile.h).
    _dlssNrModelFileAtStart = DlssNrModelFile.value_or_default();
}

Config::DlssNrGpuTimingSettings Config::GetDlssNrGpuTimingSettings() const
{
    const std::lock_guard lock(_dlssNrPassSettingsMutex);
    return { DlssNrGpuTiming.value_or_default(), std::clamp(DlssNrGpuTimingInterval.value_or_default(), 1u, 10000u) };
}

void Config::SetDlssNrGpuTimingEnabled(bool enabled)
{
    const std::lock_guard lock(_dlssNrPassSettingsMutex);
    DlssNrGpuTiming = enabled;
    _dlssNrGpuTimingRequested.store(DlssNrGpuTiming.value_or_default(), std::memory_order_relaxed);
}

void Config::SetDlssNrGpuTimingInterval(uint32_t interval)
{
    const std::lock_guard lock(_dlssNrPassSettingsMutex);
    DlssNrGpuTimingInterval = std::clamp(interval, 1u, 10000u);
}

DlssNrResolvedPassSettings Config::DlssNrMasterSettingsUnlocked() const
{
    return { DlssNrIntensity.value_or_default(), DlssNrLocalStructure.value_or_default(),
             DlssNrLocalTone.value_or_default(), DlssNrSkinStructure.value_or_default(),
             DlssNrStyle.value_or_default(),     DlssNrPreset.value_or_default(),
             DlssNrAutoMask.value_or_default() };
}

DlssNrResolvedPassSettings Config::GetDlssNrMasterSettings() const
{
    const std::lock_guard lock(_dlssNrPassSettingsMutex);
    return DlssNrMasterSettingsUnlocked();
}

DlssNrPassSnapshot Config::GetDlssNrPassSnapshot() const
{
    const std::lock_guard lock(_dlssNrPassSettingsMutex);
    DlssNrPassSnapshot result;
    result.Count = DlssNr::PassConfig::BoundCount(DlssNrPasses.value_or_default());
    result.Individual = DlssNrIndividualPassSettings.value_or_default();
    const auto master = DlssNrMasterSettingsUnlocked();
    for (uint32_t i = 0; i < result.Settings.size(); ++i)
        result.Settings[i] =
            DlssNr::PassConfig::Resolve(master, DlssNr::PassConfig::Get(_dlssNrPassOverrides, i), result.Individual);
    return result;
}

DlssNrResolvedPassSettings Config::GetDlssNrPassSettings(uint32_t passIndex) const
{
    const std::lock_guard lock(_dlssNrPassSettingsMutex);
    return DlssNr::PassConfig::Resolve(DlssNrMasterSettingsUnlocked(),
                                       DlssNr::PassConfig::Get(_dlssNrPassOverrides, passIndex),
                                       DlssNrIndividualPassSettings.value_or_default());
}

DlssNrPassSettings Config::GetDlssNrPassOverrides(uint32_t passIndex) const
{
    const std::lock_guard lock(_dlssNrPassSettingsMutex);
    return DlssNr::PassConfig::Get(_dlssNrPassOverrides, passIndex);
}

void Config::SetDlssNrPassOverrides(uint32_t passIndex, DlssNrPassSettings settings)
{
    const std::lock_guard lock(_dlssNrPassSettingsMutex);
    DlssNr::PassConfig::Set(_dlssNrPassOverrides, passIndex, settings);
}

void Config::ClearDlssNrPassOverrides(uint32_t passIndex) { SetDlssNrPassOverrides(passIndex, {}); }

uint32_t Config::GetDlssNrPassCount() const
{
    const std::lock_guard lock(_dlssNrPassSettingsMutex);
    return DlssNr::PassConfig::BoundCount(DlssNrPasses.value_or_default());
}

void Config::SetDlssNrPassCount(uint32_t count)
{
    const std::lock_guard lock(_dlssNrPassSettingsMutex);
    DlssNrPasses = DlssNr::PassConfig::BoundCount(count);
}

void Config::SetDlssNrIndividualPassSettings(bool enabled)
{
    const std::lock_guard lock(_dlssNrPassSettingsMutex);
    DlssNrIndividualPassSettings = enabled;
}

bool Config::Reload(std::filesystem::path iniPath)
{
    std::lock_guard<std::recursive_mutex> lock(iniMutex);

    auto pathWStr = iniPath.wstring();

    LOG_INFO("Trying to load ini from: {0}", wstring_to_string(pathWStr));
    if (ini.LoadFile(iniPath.c_str()) == SI_OK)
    {
        State::Instance().nvngxIniDetected = exists(iniPath.parent_path() / "nvngx.ini");
        _log.clear();

        // Upscalers
        {
            // Any value other than an upscaler is the name of a custom upscaler, the upscaler it runs as is set by
            // CustomProviders::ResolveUpscaler once the Opti folder is known
            auto readUpscaler = [&](const char* key, auto codeToUpscaler, auto& upscaler, auto& custom)
            {
                // transform converts only when optional has a value
                auto value = readString("Upscalers", key, true).transform(codeToUpscaler);

                if (value == Upscaler::Reset)
                    custom.set_from_config(std::string(ini.GetValue("Upscalers", key)));
                else
                    upscaler.set_from_config(value);
            };

            readUpscaler("Dx11Upscaler", CodeToEnum<Upscaler>, Dx11Upscaler, CustomUpscalerDx11);
            readUpscaler("Dx12Upscaler", CodeToUpscalerFfx, Dx12Upscaler, CustomUpscaler);
            readUpscaler("VulkanUpscaler", CodeToUpscalerFfx, VulkanUpscaler, CustomUpscalerVk);

            // A regular upscaler or a custom name for ray reconstruction, dlssd is the same as auto, custom names
            // are checked by CustomProviders::ResolveAll
            if (auto rrUpscaler = readString("Upscalers", "RRUpscaler", true); rrUpscaler.value_or("dlssd") != "dlssd")
            {
                if (auto upscaler = CodeToUpscalerFfx(rrUpscaler.value()); IsRRRegularUpscaler(upscaler))
                    RRRegularUpscaler.set_from_config(upscaler);
                else
                    CustomRRUpscaler.set_from_config(std::string(ini.GetValue("Upscalers", "RRUpscaler")));
            }

            RRAllowRegularUpscalers.set_from_config(readBool("Upscalers", "RRAllowRegularUpscalers"));
        }

        // Frame Generation
        {
            FGEnabled.set_from_config(readBool("FrameGen", "Enabled"));
            FGDebugView.set_from_config(readBool("FrameGen", "DebugView"));

            FGInput.set_from_config(readString("FrameGen", "FGInput").transform(CodeToEnum<enum FGInput>));
            FGOutput.set_from_config(readString("FrameGen", "FGOutput").transform(CodeToEnum<enum FGOutput>));

            const bool canUseNvngxReplacement = FGInput.value_or_default() == FGInput::NvngxFG ||
                                                FGOutput.value_or_default() == FGOutput::DLSSG ||
                                                FGOutput.value_or_default() == FGOutput::FlipMeter;

            if (auto FGNvngxReplacementString = readString("FrameGen", "FGNvngxReplacement");
                canUseNvngxReplacement && FGNvngxReplacementString.has_value())
            {
                auto replacement = CodeToEnum<enum FGNvngxReplacement>(FGNvngxReplacementString.value());
                FGNvngxReplacement.set_from_config(replacement);

                if (replacement == FGNvngxReplacement::Custom)
                    State::Instance().fgNvngxCustom = FGNvngxReplacementString.value();
            }

            auto ftInput = readInt("FrameGen", "FTInput");
            if (ftInput.has_value() && ftInput.value() >= 0 &&
                ftInput.value() <= (FGOutput.value_or_default() == FGOutput::XeFG ? 2 : 1))
            {
                FTInput.set_from_config(static_cast<FrameTimeSource>(ftInput.value()));
            }

            FGDrawUIOverFG.set_from_config(readBool("FrameGen", "DrawUIOverFG"));
            FGUIPremultipliedAlpha.set_from_config(readBool("FrameGen", "UIPremultipliedAlpha"));
            FGDisableHudless.set_from_config(readBool("FrameGen", "DisableHudless"));
            FGDisableUI.set_from_config(readBool("FrameGen", "DisableUI"));
            FGSkipReset.set_from_config(readBool("FrameGen", "SkipReset"));
            FGSynthesizedMotion.set_from_config(readBool("FrameGen", "SynthesizedMotion"));
            FGSynthesizedFastMotion.set_from_config(readFloat("FrameGen", "SynthesizedFastMotion"));
            FGSynthesizedIncoherence.set_from_config(readFloat("FrameGen", "SynthesizedIncoherence"));
            FGSynthesizedMinFps.set_from_config(readFloat("FrameGen", "SynthesizedMinFps"));
            FGSynthesizedHudDepth.set_from_config(readBool("FrameGen", "SynthesizedHudDepth"));
            FGSynthesizedHudLayer.set_from_config(readBool("FrameGen", "SynthesizedHudLayer"));
            FGSynthesizedHudMargin.set_from_config(readInt("FrameGen", "SynthesizedHudMargin"));
            if (FGSynthesizedHudMargin.has_value() &&
                (FGSynthesizedHudMargin.value() < 0 || FGSynthesizedHudMargin.value() > 24))
                FGSynthesizedHudMargin.reset();
            FGRectLeft.set_from_config(readInt("FrameGen", "RectLeft"));
            FGRectTop.set_from_config(readInt("FrameGen", "RectTop"));
            FGRectWidth.set_from_config(readInt("FrameGen", "RectWidth"));
            FGRectHeight.set_from_config(readInt("FrameGen", "RectHeight"));

            FGAllowedFrameAhead.set_from_config(readInt("FrameGen", "AllowedFrameAhead"));
            if (FGAllowedFrameAhead.has_value() && (FGAllowedFrameAhead.value() < 1 || FGAllowedFrameAhead.value() > 3))
                FGAllowedFrameAhead.reset();

            FGDepthValidNow.set_from_config(readBool("FrameGen", "DepthValidNow"));
            FGVelocityValidNow.set_from_config(readBool("FrameGen", "VelocityValidNow"));
            FGHudlessValidNow.set_from_config(readBool("FrameGen", "HudlessValidNow"));
            FGOnlyAcceptFirstHudless.set_from_config(readBool("FrameGen", "OnlyAcceptFirstHudless"));
            FGPreserveSwapChain.set_from_config(readBool("FrameGen", "PreserveSwapChain"));
            FGSkipResizeBuffers.set_from_config(readBool("FrameGen", "SkipResizeBuffers"));
            FGModifyBufferState.set_from_config(readBool("FrameGen", "ModifyBufferState"));
            FGModifySCIndex.set_from_config(readBool("FrameGen", "ModifySCIndex"));
            FGHudCutoff.set_from_config(readFloat("FrameGen", "HudCutoff"));

            FGOverlap.set_from_config(readString("FrameGen", "Overlap", true).transform(CodeToEnum<FGOverlapMode>));
            FGOverlapMaxFrames.set_from_config(readInt("FrameGen", "OverlapMaxFrames"));
            if (FGOverlapMaxFrames.has_value() && (FGOverlapMaxFrames.value() < 0 || FGOverlapMaxFrames.value() > 8))
                FGOverlapMaxFrames.reset();
        }

        // FSR FG
        {
            FGDebugTearLines.set_from_config(readBool("FSRFG", "DebugTearLines"));
            FGDebugResetLines.set_from_config(readBool("FSRFG", "DebugResetLines"));
            FGDebugPacingLines.set_from_config(readBool("FSRFG", "DebugPacingLines"));
            FGAsync.set_from_config(readBool("FSRFG", "AllowAsync"));
            FGUseMutexForSwapchain.set_from_config(readBool("FSRFG", "UseMutexForSwapchain"));
            FGFramePacingTuning.set_from_config(readBool("FSRFG", "FramePacingTuning"));
            FGFPTSafetyMarginInMs.set_from_config(readFloat("FSRFG", "FPTSafetyMarginInMs"));
            FGFPTVarianceFactor.set_from_config(readFloat("FSRFG", "FPTVarianceFactor"));
            FGFPTAllowHybridSpin.set_from_config(readBool("FSRFG", "FPTHybridSpin"));
            FGFPTHybridSpinTime.set_from_config(readInt("FSRFG", "FPTHybridSpinTime"));
            FGFPTAllowWaitForSingleObjectOnFence.set_from_config(readBool("FSRFG", "FPTWaitForSingleObjectOnFence"));
            FSRFGEnableWatermark.set_from_config(readBool("FSRFG", "EnableWatermark"));
            FSRFGDisableFlipMetering.set_from_config(readBool("FSRFG", "DisableFlipMetering"));
            FSRFGProvider.set_from_config(readString("FSRFG", "Provider"));
        }

        // OptiFG
        {
            FGDisableHUDFix.set_from_config(readBool("OptiFG", "DisableHUDFix"));
            FGHUDFix.set_from_config(readBool("OptiFG", "HUDFix"));
            FGHUDLimit.set_from_config(readInt("OptiFG", "HUDLimit"));
            FGHUDFixExtended.set_from_config(readBool("OptiFG", "HUDFixExtended"));
            FGHUDFixUITexture.set_from_config(readBool("OptiFG", "HUDFixUITexture"));
            FGHUDFixUIUnblend.set_from_config(readBool("OptiFG", "HUDFixUIUnblend"));
            FGImmediateCapture.set_from_config(readBool("OptiFG", "HUDFixImmediate"));
            FGHudfixPersistentBindings.set_from_config(readBool("OptiFG", "HUDFixPersistentBindings"));
            FGUseShards.set_from_config(readBool("OptiFG", "UseShards"));
            FGAlwaysTrackHeaps.set_from_config(readBool("OptiFG", "AlwaysTrackHeaps"));
            FGResourceBlocking.set_from_config(readBool("OptiFG", "ResourceBlocking"));
            FGHudfixDisableRTV.set_from_config(readBool("OptiFG", "HudfixDisableRTV"));
            FGHudfixDisableSRV.set_from_config(readBool("OptiFG", "HudfixDisableSRV"));
            FGHudfixDisableUAV.set_from_config(readBool("OptiFG", "HudfixDisableUAV"));
            FGHudfixDisableOM.set_from_config(readBool("OptiFG", "HudfixDisableOM"));
            FGHudfixDisableDispatch.set_from_config(readBool("OptiFG", "HudfixDisableDispatch"));
            FGHudfixDisableDI.set_from_config(readBool("OptiFG", "HudfixDisableDI"));
            FGHudfixDisableDII.set_from_config(readBool("OptiFG", "HudfixDisableDII"));
            FGHudfixDisableSCR.set_from_config(readBool("OptiFG", "HudfixDisableSCR"));
            FGHudfixDisableSGR.set_from_config(readBool("OptiFG", "HudfixDisableSGR"));

            FGEnableDepthScale.set_from_config(readBool("OptiFG", "EnableDepthScale"));
            FGDepthScaleMax.set_from_config(readFloat("OptiFG", "DepthScaleMax"));

            FGDontUseSwapchainBuffers.set_from_config(readBool("OptiFG", "HUDFixDontUseSwapchainBuffers"));
            FGRelaxedResolutionCheck.set_from_config(readBool("OptiFG", "HUDFixRelaxedResolutionCheck"));

            FGResourceFlip.set_from_config(readBool("OptiFG", "ResourceFlip"));
            FGResourceFlipOffset.set_from_config(readBool("OptiFG", "ResourceFlipOffset"));
            FGHudlessFlip.set_from_config(readBool("OptiFG", "HudlessFlip"));

            FGAlwaysCaptureFSRFGSwapchain.set_from_config(readBool("OptiFG", "AlwaysCaptureFSRFGSwapchain"));
        }

        {
            FGXeFGInterpolationCount.set_from_config(readInt("XeFG", "InterpolationCount"));
            if (FGXeFGInterpolationCount.has_value() && FGXeFGInterpolationCount.value() < 1)
                FGXeFGInterpolationCount.reset();

            FGXeFGDynamicMFG.set_from_config(readBool("XeFG", "DynamicMFG"));
            FGXeFGFramerateTargetDMFG.set_from_config(readFloat("XeFG", "FramerateTargetDMFG"));
            if (FGXeFGFramerateTargetDMFG.has_value() && FGXeFGFramerateTargetDMFG.value() < 10.0f)
                FGXeFGFramerateTargetDMFG.reset();

            FGXeFGRoundingDMFG.set_from_config(readInt("XeFG", "RoundingDMFG"));
            if (FGXeFGRoundingDMFG.has_value() && (FGXeFGRoundingDMFG.value() < 0 || FGXeFGRoundingDMFG.value() > 2))
                FGXeFGRoundingDMFG.reset();

            FGXeFGDynamicAllow1X.set_from_config(readBool("XeFG", "DynamicAllow1X"));
            FGXeFGTargetAsCapDMFG.set_from_config(readBool("XeFG", "TargetAsCapDMFG"));

            FGXeFGOverrideInterpolationCount.set_from_config(readInt("XeFG", "OverrideInterpolationCount"));
            if (FGXeFGOverrideInterpolationCount.has_value() &&
                (FGXeFGOverrideInterpolationCount.value() < 0 || FGXeFGOverrideInterpolationCount.value() > 5))
                FGXeFGOverrideInterpolationCount.reset();

            FGXeFGIgnoreInitChecks.set_from_config(readBool("XeFG", "IgnoreInitChecks"));
            FGXeFGUIComposition.set_from_config(readBool("XeFG", "UIComposition"));
            FGXeFGDepthInverted.set_from_config(readBool("XeFG", "DepthInverted"));
            FGXeFGJitteredMV.set_from_config(readBool("XeFG", "JitteredMV"));
            FGXeFGHighResMV.set_from_config(readBool("XeFG", "HighResMV"));
            FGXeFGDebugView.set_from_config(readBool("XeFG", "DebugView"));
            FGXeFGForceBorderless.set_from_config(readBool("XeFG", "ForceBorderless"));
        }

        {
            FGFlipMeterInterpolationCount.set_from_config(readInt("FlipMeter", "InterpolationCount"));
            if (FGFlipMeterInterpolationCount.has_value() &&
                (FGFlipMeterInterpolationCount.value() < 1 || FGFlipMeterInterpolationCount.value() > 5))
                FGFlipMeterInterpolationCount.reset();

            FGFlipMeterTargetFps.set_from_config(readFloat("FlipMeter", "TargetFps"));
            if (FGFlipMeterTargetFps.has_value() && FGFlipMeterTargetFps.value() < 0.0f)
                FGFlipMeterTargetFps.reset();
        }

        {
            FGDLSSGInterpolationCount.set_from_config(readInt("DLSSG", "InterpolationCount"));
            if (FGDLSSGInterpolationCount.has_value() &&
                (FGDLSSGInterpolationCount.value() < 1 || FGDLSSGInterpolationCount.value() > 6))
                FGDLSSGInterpolationCount.reset();

            FGDLSSGUseGamesReflexMarkers.set_from_config(readBool("DLSSG", "UseGamesReflexMarkers"));

            FGDLSSGOverrideInterpolationCount.set_from_config(readInt("DLSSG", "OverrideInterpolationCount"));
            if (FGDLSSGOverrideInterpolationCount.has_value() &&
                (FGDLSSGOverrideInterpolationCount.value() < 0 || FGDLSSGOverrideInterpolationCount.value() > 6))
                FGDLSSGOverrideInterpolationCount.reset();

            FGDLSSGFramerateTargetDMFG.set_from_config(readFloat("DLSSG", "FramerateTargetDMFG"));
            FGDLSSGOverrideForceDMFG.set_from_config(readBool("DLSSG", "OverrideForceDMFG"));
            FGDLSSGForceDMFG.set_from_config(readBool("DLSSG", "ForceDMFG"));
            FGDLSSGReflexBoost.set_from_config(readBool("DLSSG", "ReflexBoost"));
            FGDLSSGAdaMfgUnlock.set_from_config(readBool("DLSSG", "AdaMfgUnlock"));
            FGDLSSGBelowAdaUnlock.set_from_config(readBool("DLSSG", "BelowAdaUnlock"));
            FGDLSSGAdaMfgPreset.set_from_config(readString("DLSSG", "AdaMfgPreset", true));
            if (!DlssgPresetPolicy::Parse(FGDLSSGAdaMfgPreset.value_or_default()))
                FGDLSSGAdaMfgPreset.reset();
            FGDLSSGAdaBlackwellKernels.set_from_config(readBool("DLSSG", "AdaBlackwellKernels"));
            FGDLSSGAdaPreferGameProvider.set_from_config(readBool("DLSSG", "AdaPreferGameProvider"));
            FGDLSSGLinuxCuModuleBridge.set_from_config(readBool("DLSSG", "LinuxCuModuleBridge"));
            FGDLSSGHideTransientReflexStatus.set_from_config(readBool("DLSSG", "HideTransientReflexStatus"));
            FGDLSSGFullscreenMenuDetection.set_from_config(readBool("DLSSG", "FullscreenMenuDetection"));
        }

        {
            ReprojectionFillMode.set_from_config(
                readString("Reprojection", "FillMode", true).transform(CodeToEnum<ReprojectionFill>));
            ReprojectionEdgeBlend.set_from_config(
                readString("Reprojection", "EdgeBlend", true).transform(CodeToEnum<ReprojectionBlend>));

            ReprojectionDepthCutoff.set_from_config(readFloat("Reprojection", "DepthCutoff"));
            ReprojectionCutoffExpand.set_from_config(readUInt("Reprojection", "CutoffExpand"));
            ReprojectionLateLatch.set_from_config(readBool("Reprojection", "LateLatch"));
            ReprojectionDirectionCache.set_from_config(readBool("Reprojection", "DirectionCache"));
            ReprojectionParallaxAuto.set_from_config(readBool("Reprojection", "ParallaxAuto"));
            ReprojectionParallaxScale.set_from_config(readFloat("Reprojection", "ParallaxScale"));
            ReprojectionThirdPersonDetection.set_from_config(readBool("Reprojection", "ThirdPersonDetection"));

            ReprojectionSourceMode.set_from_config(
                readString("Reprojection", "Source", true).transform(CodeToEnum<ReprojectionSource>));

            ReprojectionTranslationMode.set_from_config(readString("Reprojection", "CameraTranslation", true)
                                                            .transform(CodeToEnum<ReprojectionCameraTranslation>));

            ReprojectionUeGameThreadCamera.set_from_config(readBool("Reprojection", "UeGameThreadCamera"));
            ReprojectionCameraScan.set_from_config(readBool("Reprojection", "CameraScan"));
            ReprojectionCameraWaitMs.set_from_config(readFloat("Reprojection", "CameraWaitMs"));
        }

        // FSR FG Inputs
        {
            FSRFGSkipConfigForHudless.set_from_config(readBool("FSRFGInputs", "SkipConfigForHudless"));
            FSRFGSkipDispatchForHudless.set_from_config(readBool("FSRFGInputs", "SkipDispatchForHudless"));
        }

        // Framerate
        {
            FramerateLimit.set_from_config(readFloat("Framerate", "FramerateLimit"));
        }

        // FSR Common
        {
            FsrVerticalFov.set_from_config(readFloat("FSR", "VerticalFov"));
            FsrHorizontalFov.set_from_config(readFloat("FSR", "HorizontalFov"));
            FsrCameraNear.set_from_config(readFloat("FSR", "CameraNear"));
            FsrCameraFar.set_from_config(readFloat("FSR", "CameraFar"));
            FsrUseFsrInputValues.set_from_config(readBool("FSR", "UseFsrInputValues"));
        }

        // FSR
        {
            FsrVelocity.set_from_config(readFloat("FSR", "VelocityFactor"));
            FsrReactiveScale.set_from_config(readFloat("FSR", "ReactiveScale"));
            FsrShadingScale.set_from_config(readFloat("FSR", "ShadingScale"));
            FsrAccAddPerFrame.set_from_config(readFloat("FSR", "AccAddPerFrame"));
            FsrMinDisOccAcc.set_from_config(readFloat("FSR", "MinDisOccAcc"));
            FsrDebugView.set_from_config(readBool("FSR", "DebugView"));
            FfxUpscalerIndex.set_from_config(readInt("FSR", "UpscalerIndex"));

            // Custom upscalers have a section named after their folder
            CSimpleIniA::TNamesDepend sections;
            ini.GetAllSections(sections);

            for (auto& section : sections)
            {
                if (_stricmp(section.pItem, "FSR") != 0 && ini.GetValue(section.pItem, "UpscalerIndex") != nullptr)
                    FfxUpscalerIndexFor(section.pItem).set_from_config(readInt(section.pItem, "UpscalerIndex"));
            }
            FfxFGIndex.set_from_config(readInt("FSR", "FGIndex"));
            FsrUseMaskForTransparency.set_from_config(readBool("FSR", "UseReactiveMaskForTransparency"));
            DlssReactiveMaskBias.set_from_config(readFloat("FSR", "DlssReactiveMaskBias"));

            if (auto v = readEnum<FSR4Support>("FSR", "Fsr4GpuSupport"))
                Fsr4GpuSupport.set_from_config(*v);
            else
                Fsr4GpuSupport.reset();

            Fsr4EnableWatermark.set_from_config(readBool("FSR", "Fsr4EnableWatermark"));
            Fsr4DoNotLoadAmdxc64.set_from_config(readBool("FSR", "Fsr4DoNotLoadAmdxc64"));

            if (auto setting = readInt("FSR", "Fsr4Preset"); setting.has_value() && setting >= 0 && setting <= 5)
                Fsr4Preset.set_from_config(setting);

            Fsr4Model.set_from_config(readEnum<FSR4Model>("FSR", "Fsr4Model"));

            FsrNonLinearColorSpace.set_from_config(readBool("FSR", "FsrNonLinearColorSpace"));
            FsrNonLinearPQ.set_from_config(readBool("FSR", "FsrNonLinearPQ"));
            FsrNonLinearSRGB.set_from_config(readBool("FSR", "FsrNonLinearSRGB"));
            FsrAgilitySDKUpgrade.set_from_config(readBool("FSR", "FsrAgilitySDKUpgrade"));

            // Only sRGB or PQ should be enabled
            if (FsrNonLinearPQ.has_value() && FsrNonLinearPQ.value())
                FsrNonLinearSRGB.reset();
            else if (FsrNonLinearSRGB.has_value() && FsrNonLinearSRGB.value())
                FsrNonLinearPQ.reset();

            if (FsrNonLinearPQ.value_or_default() || FsrNonLinearSRGB.value_or_default())
                FsrNonLinearColorSpace.set_volatile_value(true);
        }

        // XeSS
        {
            XeSSUnrealDepth.set_from_config(readBool("XeSS", "UnrealDepth"));
            BuildPipelines.set_from_config(readBool("XeSS", "BuildPipelines"));
            NetworkModel.set_from_config(readInt("XeSS", "NetworkModel"));
            CreateHeaps.set_from_config(readBool("XeSS", "CreateHeaps"));
        }

        // DLSS
        {
            // Don't enable again if set false because of no nvngx found
            DLSSEnabled.set_from_config(readBool("DLSS", "Enabled"));

            // --- DLSS 5 Neural Rendering (retoque/dlssnr) ---
            DlssNrDx11SceneStage.set_from_config(readBool("DlssNr", "Dx11SceneStage"));
            DlssNrEnabled.set_from_config(readBool("DlssNr", "Enabled"));
            DlssNrSessionGuard.set_from_config(readBool("DlssNr", "SessionGuard"));
            DlssNrYieldToAddons.set_from_config(readBool("DlssNr", "YieldToAddons"));
            DlssNrGameProfiles.set_from_config(readBool("DlssNr", "GameProfiles"));
            DlssNrShowAllSettings.set_from_config(readBool("DlssNr", "ShowAllSettings"));
            DlssNrDred.set_from_config(readBool("DlssNr", "Dred"));
            DlssNrApplyAfterRR.set_from_config(readBool("DlssNr", "ApplyAfterRR"));
            DlssNrRRPasses.set_from_config(readUInt("DlssNr", "RRPasses"));
            DlssNrRRWorkingScale.set_from_config(readFloat("DlssNr", "RRWorkingScale"));
            DlssNrPauseWithoutFrameGen.set_from_config(readBool("DlssNr", "PauseWithoutFrameGen"));
            DlssNrReleaseWhenOff.set_from_config(readBool("DlssNr", "ReleaseWhenOff"));
            DlssNrToggleKey.set_from_config(readInt("DlssNr", "ToggleKey"));
            DlssNrHookMethod.set_from_config(readUInt("DlssNr", "HookMethod"));
            DlssNrRequireDlss.set_from_config(readBool("DlssNr", "RequireDlss"));
            DlssNrPresentGuideGrowth.set_from_config(readBool("DlssNr", "PresentGuideGrowth"));
            DlssNrPresentSlGuides.set_from_config(readBool("DlssNr", "PresentSlGuides"));
            DlssNrPresentDepth.set_from_config(readString("DlssNr", "PresentDepth", true));
            DlssNrZeroGuideReset.set_from_config(readBool("DlssNr", "ZeroGuideReset"));
            DlssNrSynthMotion.set_from_config(readBool("DlssNr", "SynthMotion"));
            DlssNrUiProtection.set_from_config(readBool("DlssNr", "UiProtection"));
            DlssNrMaskInspection.set_from_config(readString("DlssNr", "MaskInspection", true));
            DlssNrMatchGuides.set_from_config(readBool("DlssNr", "MatchGuides"));
            DlssNrRenderMotionScale.set_from_config(readBool("DlssNr", "RenderMotionScale"));
            DlssNrSynthMotionSource.set_from_config(readString("DlssNr", "SynthMotionSource", true));
            {
                // Not through readString: that writes the value into the log's parameter list, and this may be a
                // path of the user's own. The loaders read the value frozen by the constructor.
                DlssNrModelFile.set_from_config(NamedModelFile(ini.GetValue("DlssNr", "ModelFile", "auto")));
            }
            DlssNrPresentSync.set_from_config(readBool("DlssNr", "PresentSync"));
            DlssNrHdrPresent.set_from_config(readBool("DlssNr", "HdrPresent"));
            DlssNrTransferStrength.set_from_config(readFloat("DlssNr", "TransferStrength"));
            DlssNrColourStrength.set_from_config(readFloat("DlssNr", "ColourStrength"));
            DlssNrMaxRatio.set_from_config(readFloat("DlssNr", "MaxRatio"));
            DlssNrMinRatio.set_from_config(readFloat("DlssNr", "MinRatio"));
            DlssNrHighlightRecovery.set_from_config(readBool("DlssNr", "HighlightRecovery"));
            DlssNrResidualLimit.set_from_config(readFloat("DlssNr", "ResidualLimit"));
            DlssNrTransfer.set_from_config(readUInt("DlssNr", "Transfer"));

            DlssNrWhitePointFromExposure.set_from_config(readBool("DlssNr", "WhitePointFromExposure"));
            DlssNrProbeD3D11.set_from_config(readBool("DlssNr", "ProbeD3D11"));
            DlssNrDebugView.set_from_config(readUInt("DlssNr", "DebugView"));
            DlssNrCompare.set_from_config(readUInt("DlssNr", "Compare"));
            DlssNrCompareSplit.set_from_config(readFloat("DlssNr", "CompareSplit"));
            DlssNrCompareZoom.set_from_config(readFloat("DlssNr", "CompareZoom"));
            DlssNrCompareSwap.set_from_config(readBool("DlssNr", "CompareSwap"));
            DlssNrCompareTags.set_from_config(readBool("DlssNr", "CompareTags"));
            DlssNrTagScale.set_from_config(readFloat("DlssNr", "TagScale"));
            DlssNrWorkingScale.set_from_config(readFloat("DlssNr", "WorkingScale"));
            DlssNrPeripheryCompression.set_from_config(readBool("DlssNr", "PeripheryCompression"));
            DlssNrPeripheryCenter.set_from_config(readUInt("DlssNr", "PeripheryCenter"));
            DlssNrPeripheryWork.set_from_config(readUInt("DlssNr", "PeripheryWork"));

            if (auto v = readEnum<Scaler>("DlssNr", "ScalingDownscaler"))
                DlssNrScalingDownscaler.set_from_config(SupportedScaler(*v));
            else
                DlssNrScalingDownscaler.reset();

            DlssNrStage.set_from_config(readUInt("DlssNr", "Stage"));
            DlssNrVulkanPresentHost.set_from_config(readBool("DlssNr", "VulkanPresentHost"));
            DlssNrVulkanPresentTrace.set_from_config(readBool("DlssNr", "VulkanPresentTrace"));
            DlssNrVulkanPresentFgTransport.set_from_config(readBool("DlssNr", "VulkanPresentFgTransport"));
            DlssNrProxyProbe.set_from_config(readBool("DlssNr", "ProxyProbe"));
            DlssNrUseProxy.set_from_config(readBool("DlssNr", "UseProxy"));
            DlssNrModelLoader.set_from_config(
                readString("DlssNr", "ModelLoader", true).transform(CodeToEnum<NrModelLoader>));
            DlssNrScanExposure.set_from_config(readBool("DlssNr", "ScanExposure"));
            DlssNrWhitePointSource.set_from_config(readUInt("DlssNr", "WhitePointSource"));

            // Migrate the retired flag only when the new key was genuinely absent, which is why this
            // has to run AFTER the read above -- set_from_config assigns only into an empty optional,
            // so an ini that carries both keys keeps its explicit WhitePointSource.
            if (!DlssNrWhitePointSource.has_value() && DlssNrWhitePointFromExposure.has_value())
                DlssNrWhitePointSource = DlssNrWhitePointFromExposure.value() ? 1u : 0u;
            DlssNrScanMeter.set_from_config(readBool("DlssNr", "ScanMeter"));
            DlssNrScanTrim.set_from_config(readFloat("DlssNr", "ScanTrim"));
            DlssNrScanAnchorValue.set_from_config(readFloat("DlssNr", "ScanAnchorValue"));
            DlssNrScanAnchorWhitePoint.set_from_config(readFloat("DlssNr", "ScanAnchorWhitePoint"));
            DlssNrScanAnchors.set_from_config(readString("DlssNr", "ScanAnchors"));
            DlssNrScanInverted.set_from_config(readBool("DlssNr", "ScanInverted"));
            DlssNrScanMatch.set_from_config(readBool("DlssNr", "ScanMatch"));
            DlssNrWhitePointTrim.set_from_config(readFloat("DlssNr", "WhitePointTrim"));
            DlssNrWhitePointScale.set_from_config(readFloat("DlssNr", "WhitePointScale"));
            DlssNrKernelProfile.set_from_config(readBool("DlssNr", "KernelProfile"));
            {
                const std::lock_guard lock(_dlssNrPassSettingsMutex);
                DlssNrGpuTiming.set_from_config(DlssNr::PassConfig::Bool(ini.GetValue("DlssNr", "GpuTiming")));
                _dlssNrGpuTimingRequested.store(DlssNrGpuTiming.value_or_default(), std::memory_order_relaxed);
                DlssNrGpuTimingInterval.set_from_config(
                    DlssNr::PassConfig::UInt(ini.GetValue("DlssNr", "GpuTimingInterval"), UINT32_MAX)
                        .transform([](uint32_t interval) { return std::clamp(interval, 1u, 10000u); }));
                DlssNrPasses.set_from_config(DlssNr::PassConfig::Count(ini.GetValue("DlssNr", "Passes")));
                DlssNrIndividualPassSettings.set_from_config(readBool("DlssNr", "IndividualPassSettings"));
                DlssNrPassClamp.set_from_config(readBool("DlssNr", "PassClamp"));
                DlssNrPassFeedback.set_from_config(readFloat("DlssNr", "PassFeedback"));
                DlssNrReapplyGain.set_from_config(readFloat("DlssNr", "ReapplyGain"));
                DlssNrDejitterMotionVectors.set_from_config(readBool("DlssNr", "DejitterMotionVectors"));
                DlssNrPostExposure.set_from_config(readFloat("DlssNr", "PostExposure"));
                DlssNrPostBrightness.set_from_config(readFloat("DlssNr", "PostBrightness"));
                DlssNrPostGamma.set_from_config(readFloat("DlssNr", "PostGamma"));
                DlssNrPostBlacks.set_from_config(readFloat("DlssNr", "PostBlacks"));
                DlssNrPostWhites.set_from_config(readFloat("DlssNr", "PostWhites"));
                DlssNrPostContrast.set_from_config(readFloat("DlssNr", "PostContrast"));
                DlssNrPostTemperature.set_from_config(readFloat("DlssNr", "PostTemperature"));
                DlssNrPostSaturation.set_from_config(readFloat("DlssNr", "PostSaturation"));
                // Strict parsing is scoped to NR model settings; unrelated INI readers are unchanged.
                DlssNrPreset.set_from_config(DlssNr::PassConfig::UInt(ini.GetValue("DlssNr", "Preset"), 3));
                DlssNrStyle.set_from_config(DlssNr::PassConfig::UInt(ini.GetValue("DlssNr", "Style"), 2));
                DlssNrIntensity.set_from_config(
                    DlssNr::PassConfig::Float(ini.GetValue("DlssNr", "Intensity"), 0.0f, 2.0f));
                DlssNrLocalStructure.set_from_config(
                    DlssNr::PassConfig::Float(ini.GetValue("DlssNr", "LocalStructure"), 0.0f, 2.0f));
                DlssNrLocalTone.set_from_config(
                    DlssNr::PassConfig::Float(ini.GetValue("DlssNr", "LocalTone"), 0.0f, 2.0f));
                DlssNrSkinStructure.set_from_config(
                    DlssNr::PassConfig::Float(ini.GetValue("DlssNr", "SkinStructure"), -1.0f, 2.0f));
                DlssNrAutoMask.set_from_config(DlssNr::PassConfig::Bool(ini.GetValue("DlssNr", "AutoMask")));
                // SimpleIni::LoadFile merges with existing data. Read the sparse namespace into
                // a fresh instance so removing a section from disk actually removes its override.
                CSimpleIniA passIni;
                if (passIni.LoadFile(iniPath.c_str()) >= 0)
                    _dlssNrPassOverrides = DlssNr::PassConfig::Load(passIni);
            }
            DlssNrReversibleMode.set_from_config(readUInt("DlssNr", "ReversibleMode"));
            DlssNrApplyModel.set_from_config(readBool("DlssNr", "ApplyModel"));
            DlssNrHoldFrame.set_from_config(readBool("DlssNr", "HoldFrame"));
            DlssNrStabilizerStrength.set_from_config(readFloat("DlssNr", "StabilizerStrength"));
            DlssNrStabilizerTolerance.set_from_config(readFloat("DlssNr", "StabilizerTolerance"));
            DlssNrCadence.set_from_config(readUInt("DlssNr", "Cadence"));
            DlssNrCadenceWithFrameGen.set_from_config(readBool("DlssNr", "CadenceWithFrameGen"));
            DlssNrCadenceSmoothing.set_from_config(readBool("DlssNr", "CadenceSmoothing"));
            DlssNrCadenceAdaptive.set_from_config(readBool("DlssNr", "CadenceAdaptive"));
            DlssNrPulseMetric.set_from_config(readBool("DlssNr", "PulseMetric"));
            DlssNrExposureGovernor.set_from_config(readBool("DlssNr", "ExposureGovernor"));
            DlssNrLightLimiter.set_from_config(readUInt("DlssNr", "LightLimiter"));
            DlssNrDetailStability.set_from_config(readBool("DlssNr", "DetailStability"));
            DlssNrDetailStabilityBlend.set_from_config(readFloat("DlssNr", "DetailStabilityBlend"));
            DlssNrDetailStabilityHold.set_from_config(readBool("DlssNr", "DetailStabilityHold"));
            DlssNrSkipStandDown.set_from_config(readBool("DlssNr", "SkipStandDown"));
            DlssNrLeanBarriers.set_from_config(readBool("DlssNr", "LeanBarriers"));
            UseGenericAppIdWithDlss.set_from_config(readBool("DLSS", "UseGenericAppIdWithDlss"));

            RenderPresetOverride.set_from_config(readBool("DLSS", "RenderPresetOverride"));

            constexpr size_t presetCount = 17;

            if (auto setting = readInt("DLSS", "RenderPresetForAll");
                setting.has_value() && setting >= 0 && (setting < presetCount || setting == NV_PRESET_LATEST))
                RenderPresetForAll.set_from_config(setting);

            if (auto setting = readInt("DLSS", "RenderPresetDLAA");
                setting.has_value() && setting >= 0 && (setting < presetCount || setting == NV_PRESET_LATEST))
                RenderPresetDLAA.set_from_config(setting);

            if (auto setting = readInt("DLSS", "RenderPresetUltraQuality");
                setting.has_value() && setting >= 0 && (setting < presetCount || setting == NV_PRESET_LATEST))
                RenderPresetUltraQuality.set_from_config(setting);

            if (auto setting = readInt("DLSS", "RenderPresetQuality");
                setting.has_value() && setting >= 0 && (setting < presetCount || setting == NV_PRESET_LATEST))
                RenderPresetQuality.set_from_config(setting);

            if (auto setting = readInt("DLSS", "RenderPresetBalanced");
                setting.has_value() && setting >= 0 && (setting < presetCount || setting == NV_PRESET_LATEST))
                RenderPresetBalanced.set_from_config(setting);

            if (auto setting = readInt("DLSS", "RenderPresetPerformance");
                setting.has_value() && setting >= 0 && (setting < presetCount || setting == NV_PRESET_LATEST))
                RenderPresetPerformance.set_from_config(setting);

            if (auto setting = readInt("DLSS", "RenderPresetUltraPerformance");
                setting.has_value() && setting >= 0 && (setting < presetCount || setting == NV_PRESET_LATEST))
                RenderPresetUltraPerformance.set_from_config(setting);
        }
        // DLSSD
        {
            DLSSDSm86Passthrough.set_from_config(readBool("DLSSD", "Sm86Passthrough"));

            // Don't enable again if set false because of no nvngx found
            DLSSDRenderPresetOverride.set_from_config(readBool("DLSSD", "RenderPresetOverride"));

            constexpr size_t presetCount = 7;

            if (auto setting = readInt("DLSSD", "RenderPresetForAll");
                setting.has_value() && setting >= 0 && (setting < presetCount || setting == NV_PRESET_LATEST))
                DLSSDRenderPresetForAll.set_from_config(setting);

            if (auto setting = readInt("DLSSD", "RenderPresetDLAA");
                setting.has_value() && setting >= 0 && (setting < presetCount || setting == NV_PRESET_LATEST))
                DLSSDRenderPresetDLAA.set_from_config(setting);

            if (auto setting = readInt("DLSSD", "RenderPresetUltraQuality");
                setting.has_value() && setting >= 0 && (setting < presetCount || setting == NV_PRESET_LATEST))
                DLSSDRenderPresetUltraQuality.set_from_config(setting);

            if (auto setting = readInt("DLSSD", "RenderPresetQuality");
                setting.has_value() && setting >= 0 && (setting < presetCount || setting == NV_PRESET_LATEST))
                DLSSDRenderPresetQuality.set_from_config(setting);

            if (auto setting = readInt("DLSSD", "RenderPresetBalanced");
                setting.has_value() && setting >= 0 && (setting < presetCount || setting == NV_PRESET_LATEST))
                DLSSDRenderPresetBalanced.set_from_config(setting);

            if (auto setting = readInt("DLSSD", "RenderPresetPerformance");
                setting.has_value() && setting >= 0 && (setting < presetCount || setting == NV_PRESET_LATEST))
                DLSSDRenderPresetPerformance.set_from_config(setting);

            if (auto setting = readInt("DLSSD", "RenderPresetUltraPerformance");
                setting.has_value() && setting >= 0 && (setting < presetCount || setting == NV_PRESET_LATEST))
                DLSSDRenderPresetUltraPerformance.set_from_config(setting);
        }

        // Keyboard input fix (frame-dependent input sampling, e.g. Kingdom Come)
        {
            KcdInputFixEnabled.set_from_config(readBool("KcdInputFix", "Enabled"));
            KcdInputFixMode.set_from_config(readInt("KcdInputFix", "Mode"));
            KcdInputFixPollHz.set_from_config(readInt("KcdInputFix", "PollHz"));
            KcdInputFixDebounceMs.set_from_config(readInt("KcdInputFix", "DebounceMs"));
            KcdInputFixHoldMs.set_from_config(readInt("KcdInputFix", "HoldMs"));
            KcdInputFixMaxPendingAgeMs.set_from_config(readInt("KcdInputFix", "MaxPendingAgeMs"));
            KcdInputFixMaxPending.set_from_config(readInt("KcdInputFix", "MaxPending"));
        }

        // NvngxFG
        {
            if (auto setting = readBool("Nukems", "MakeDepthCopy"); setting.has_value() && setting.value())
                NvngxFGMakeDepthCopy.set_from_config(setting); // For compat with older config
            else
                NvngxFGMakeDepthCopy.set_from_config(readBool("NvngxFG", "MakeDepthCopy"));

            NvngxFGDispatchFlags.set_from_config(readUInt("NvngxFG", "DispatchFlags"));
            NvngxFGShowDebug.set_from_config(readBool("NvngxFG", "ShowDebug"));
            NvngxFGUpgradeSwapchain.set_from_config(readBool("NvngxFG", "UpgradeSwapchain"));

            // Older configs keep it in [NvngxFG], it only applied with DLSSG via Nvngx as FG Input
            if (FGInput.value_or_default() == FGInput::NvngxFG)
                FGDisableHudless.set_from_config(readBool("NvngxFG", "DisableHudless"));
        }

        // --- LSFG study (retoque/lsfg) --- removable as one block
        {
            LsfgEnabled.set_from_config(readBool("LSFG", "Enabled"));
            LsfgModel.set_from_config(readInt("LSFG", "Model"));
            if (LsfgModel.has_value() && LsfgModel.value() != 3 && LsfgModel.value() != 4)
                LsfgModel.reset();
            LsfgFlowScale.set_from_config(readFloat("LSFG", "FlowScale"));
            LsfgPerformanceMode.set_from_config(readBool("LSFG", "PerformanceMode"));
            LsfgShaderDir.set_from_config(readWString("LSFG", "ShaderDir"));
            LsfgDllPath.set_from_config(readWString("LSFG", "DllPath"));
            LsfgMultiplier.set_from_config(readInt("LSFG", "Multiplier"));
            if (LsfgMultiplier.has_value() && (LsfgMultiplier.value() < 2 || LsfgMultiplier.value() > 4))
                LsfgMultiplier.reset();
        }

        // Logging
        {
            LogToFile.set_from_config(readBool("Log", "LogToFile"));
            LogD3D12Dred.set_from_config(readBool("Log", "D3D12DRED"));
            LogLevel.set_from_config(readInt("Log", "LogLevel"));
            LogToConsole.set_from_config(readBool("Log", "LogToConsole"));
            LogToDebug.set_from_config(readBool("Log", "LogToDebug"));
            LogToNGX.set_from_config(readBool("Log", "LogToNGX"));
            OpenConsole.set_from_config(readBool("Log", "OpenConsole"));
            DebugWait.set_from_config(readBool("Log", "DebugWait"));
            LogSingleFile.set_from_config(readBool("Log", "SingleFile"));
            LogAsync.set_from_config(readBool("Log", "LogAsync"));
            LogAsyncThreads.set_from_config(readInt("Log", "LogAsyncThreads"));
            CreateDumps.set_from_config(readBool("Log", "CreateDumps"));

            {
                auto setting = readString("Log", "LogFileName", false);

                if (setting.has_value() && setting.value().empty())
                    setting = std::nullopt;

                auto path = std::filesystem::path(setting.value_or(wstring_to_string(LogFileName.value_or_default())));
                auto filenameStem = path.stem();

                auto filename =
                    std::filesystem::path(LogSingleFile.value_or_default()
                                              ? filenameStem.wstring() + L".log"
                                              : filenameStem.wstring() + L"_" + std::to_wstring(GetTicks()) + L".log");

                if (setting.has_value())
                {
                    if (path.has_root_path())
                        LogFileName.set_from_config((path.parent_path() / filename).wstring());
                    else
                        LogFileName.set_from_config((Util::DllPath().parent_path() / filename).wstring());
                }
                else
                {
                    if (path.has_root_path())
                        LogFileName.set_volatile_value((path.parent_path() / filename).wstring());
                    else
                        LogFileName.set_volatile_value((Util::DllPath().parent_path() / filename).wstring());
                }
            }
        }

        // Sharpness
        {
            SharpnessShader.set_from_config(
                readString("Sharpness", "Shader", true).transform(CodeToEnum<SharpenShader>));
            OverrideSharpness.set_from_config(readBool("Sharpness", "OverrideSharpness"));

            if (auto setting = readFloat("Sharpness", "Sharpness"); setting.has_value())
                Sharpness.set_from_config(std::clamp(setting.value(), 0.0f, 1.3f));
        }

        // Menu
        {
            if (auto setting = readFloat("Menu", "Scale"); setting.has_value())
                MenuScale.set_from_config(std::clamp(setting.value(), 0.5f, 2.0f));

            if (auto setting = readFloat("Menu", "Height"); setting.has_value())
                MenuHeight.set_from_config(std::max(setting.value(), 300.0f));

            // Don't enable again if set false because of Linux issue
            OverlayMenu.set_from_config(readBool("Menu", "OverlayMenu"));
            ShortcutKey.set_from_config(readInt("Menu", "ShortcutKey"));
            ExtendedLimits.set_from_config(readBool("Menu", "ExtendedLimits"));
            ShowFps.set_from_config(readBool("Menu", "ShowFps"));
            UseHQFont.set_from_config(readBool("Menu", "UseHQFont"));
            DisableSplash.set_from_config(readBool("Menu", "DisableSplash"));

            ReadOverlaySettings(false);

            FpsShortcutKey.set_from_config(readInt("Menu", "FpsShortcutKey"));
            FpsCycleShortcutKey.set_from_config(readInt("Menu", "FpsCycleShortcutKey"));

            if (auto setting = readFloat("Menu", "Rounding"); setting.has_value())
                MenuRounding.set_from_config(std::clamp(setting.value(), 0.0f, 16.0f));

            FontSize.set_from_config(readFloat("Menu", "FontSize"));
            TTFFontPath.set_from_config(readWString("Menu", "TTFFontPath"));

            FGShortcutKey.set_from_config(readInt("Menu", "FGShortcutKey"));

            Theme.set_from_config(readString("Menu", "Theme", true).transform(CodeToEnum<MenuTheme>));
            MenuAccentColorR.set_from_config(readFloat("Menu", "AccentColorR"));
            MenuAccentColorG.set_from_config(readFloat("Menu", "AccentColorG"));
            MenuAccentColorB.set_from_config(readFloat("Menu", "AccentColorB"));
            MenuBGColorR.set_from_config(readFloat("Menu", "BGColorR"));
            MenuBGColorG.set_from_config(readFloat("Menu", "BGColorG"));
            MenuBGColorB.set_from_config(readFloat("Menu", "BGColorB"));
            MenuBGColorA.set_from_config(readFloat("Menu", "BGColorA"));
            MenuBlur.set_from_config(readBool("Menu", "Blur"));

            if (auto setting = readFloat("Menu", "BlurStrength"); setting.has_value())
                MenuBlurStrength.set_from_config(std::clamp(setting.value(), 0.0f, 4.0f));
            CustomTabEnabled.set_from_config(readBool("Menu", "CustomTabEnabled"));
            CustomTabCards.set_from_config(readString("Menu", "CustomTabCards"));
        }

        // Hooks
        {
            HookOriginalNvngxOnly.set_from_config(readBool("Hooks", "HookOriginalNvngxOnly"));
            EarlyHooking.set_from_config(readBool("Hooks", "EarlyHooking"));
            UseNtdllHooks.set_from_config(readBool("Hooks", "UseNtdllHooks"));
        }

        // RCAS
        {
            RcasEnabled.set_from_config(readBool("CAS", "Enabled"));

            MotionSharpnessEnabled.set_from_config(readBool("CAS", "MotionSharpnessEnabled"));

            if (auto setting = readFloat("CAS", "MotionSharpness"); setting.has_value())
                MotionSharpness.set_from_config(std::clamp(setting.value(), -1.3f, 1.3f));

            if (auto setting = readFloat("CAS", "MotionThreshold"); setting.has_value())
                MotionThreshold.set_from_config(std::clamp(setting.value(), 0.0f, 100.0f));

            if (auto setting = readFloat("CAS", "MotionScaleLimit"); setting.has_value())
                MotionScaleLimit.set_from_config(std::clamp(setting.value(), 0.01f, 100.0f));

            ContrastEnabled.set_from_config(readBool("CAS", "ContrastEnabled"));
            if (auto setting = readFloat("CAS", "Contrast"); setting.has_value())
                Contrast.set_from_config(std::clamp(setting.value(), 0.0f, 2.0f));

            DADepthScale.set_from_config(readFloat("CAS", "DADepthScale"));
            DADepthBias.set_from_config(readFloat("CAS", "DADepthBias"));
            DAClampOutput.set_from_config(readBool("CAS", "DAClampOutput"));

            if (auto setting = readInt("CAS", "BabaModel"); setting.has_value())
                BabaNeuralModel.set_from_config(std::clamp(setting.value(), 0, 1));

            if (auto setting = readFloat("CAS", "BabaEdgeResponse"); setting.has_value())
                BabaNeuralEdgeResponse.set_from_config(std::clamp(setting.value(), -1.0f, 1.0f));

            if (auto setting = readInt("CAS", "BabaDebugView"); setting.has_value())
                BabaNeuralDebugView.set_from_config(std::clamp(setting.value(), 0, 2));

            if (auto setting = readInt("CAS", "OptiSharpenModel"); setting.has_value())
                OptiSharpenModel.set_from_config(std::clamp(setting.value(), 0, 2));

            if (auto setting = readInt("CAS", "OptiSharpenDebugView"); setting.has_value())
                OptiSharpenDebugView.set_from_config(std::clamp(setting.value(), 0, 2));

            if (auto setting = readFloat("CAS", "OptiSharpenTexture"); setting.has_value())
                OptiSharpenTexture.set_from_config(std::clamp(setting.value(), 0.0f, 3.0f));

#ifdef OPTI_LIMITER_TEST
            if (auto setting = readInt("CAS", "LimiterPreset"); setting.has_value())
                LimiterPreset.set_from_config(std::clamp(setting.value(), 0, 2));

            LimiterShowPreset.set_from_config(readBool("CAS", "LimiterShowPreset"));

            for (int i = 0; i < 3; i++)
            {
                if (auto setting = readFloat("CAS", LimiterSharpnessKeys[i]); setting.has_value())
                    LimiterSharpness[i].set_from_config(std::clamp(setting.value(), 0.0f, 1.0f));
            }
#endif

            MotionSharpnessDebug.set_from_config(readBool("CAS", "SharpenerDebug"));
        }

        // Magnifier
        {
            MagnifierEnabled.set_from_config(readBool("Magnifier", "Enabled"));

            if (auto setting = readFloat("Magnifier", "Size"); setting.has_value())
                MagnifierSize.set_from_config(std::clamp(setting.value(), 0.0f, 100.0f));

            if (auto setting = readInt("Magnifier", "ZoomFactor"); setting.has_value())
                MagnifierZoomFactor.set_from_config(std::clamp(setting.value(), 2, 20));

            if (auto setting = readFloat("Magnifier", "BorderSize"); setting.has_value())
                MagnifierBorderSize.set_from_config(std::clamp(setting.value(), 0.0f, 2.0f));

            if (auto setting = readFloat("Magnifier", "CursorOffsetX"); setting.has_value())
                MagnifierCursorOffsetX.set_from_config(std::clamp(setting.value(), -1000.f, 1000.f));
            if (auto setting = readFloat("Magnifier", "CursorOffsetY"); setting.has_value())
                MagnifierCursorOffsetY.set_from_config(std::clamp(setting.value(), -1000.f, 1000.f));

            if (auto setting = readFloat("Magnifier", "StaticPosX"); setting.has_value())
                MagnifierStaticPosX.set_from_config(std::clamp(setting.value(), 0.0f, 100.0f));
            if (auto setting = readFloat("Magnifier", "StaticPosY"); setting.has_value())
                MagnifierStaticPosY.set_from_config(std::clamp(setting.value(), 0.0f, 100.0f));
        }

        // Output Scaling
        {
            OutputScalingEnabled.set_from_config(readBool("OutputScaling", "Enabled"));

            if (auto v = readEnum<Scaler>("OutputScaling", "Downscaler"))
                OutputScalingDownscaler.set_from_config(SupportedScaler(*v));
            else
                OutputScalingDownscaler.reset();

            if (auto setting = readFloat("OutputScaling", "Multiplier"); setting.has_value())
                OutputScalingMultiplier.set_from_config(std::clamp(setting.value(), 0.5f, 3.0f));
        }

        // Init Flags
        {
            AutoExposure.set_from_config(readBool("InitFlags", "AutoExposure"));
            HDR.set_from_config(readBool("InitFlags", "HDR"));
            DepthInverted.set_from_config(readBool("InitFlags", "DepthInverted"));
            JitterCancellation.set_from_config(readBool("InitFlags", "JitterCancellation"));
            DisplayResolution.set_from_config(readBool("InitFlags", "DisplayResolution"));
            DynamicResolution.set_from_config(readBool("InitFlags", "DynamicResolution"));
            DisableReactiveMask.set_from_config(readBool("InitFlags", "DisableReactiveMask"));
        }

        // DRS
        {
            DrsMinOverrideEnabled.set_from_config(readBool("DRS", "DrsMinOverrideEnabled"));
            DrsMaxOverrideEnabled.set_from_config(readBool("DRS", "DrsMaxOverrideEnabled"));
        }

        // Upscale Ratio Override
        {
            UpscaleRatioOverrideEnabled.set_from_config(readBool("UpscaleRatio", "UpscaleRatioOverrideEnabled"));
            UpscaleRatioOverrideValue.set_from_config(readFloat("UpscaleRatio", "UpscaleRatioOverrideValue"));
        }

        // Quality Overrides
        {
            QualityRatioOverrideEnabled.set_from_config(readBool("QualityOverrides", "QualityRatioOverrideEnabled"));
            QualityRatio_DLAA.set_from_config(readFloat("QualityOverrides", "QualityRatioDLAA"));
            QualityRatio_UltraQuality.set_from_config(readFloat("QualityOverrides", "QualityRatioUltraQuality"));
            QualityRatio_Quality.set_from_config(readFloat("QualityOverrides", "QualityRatioQuality"));
            QualityRatio_Balanced.set_from_config(readFloat("QualityOverrides", "QualityRatioBalanced"));
            QualityRatio_Performance.set_from_config(readFloat("QualityOverrides", "QualityRatioPerformance"));
            QualityRatio_UltraPerformance.set_from_config(
                readFloat("QualityOverrides", "QualityRatioUltraPerformance"));
        }

        // Anisotropy
        {
            if (auto setting = readInt("Anisotropy", "AnisotropyOverride");
                setting.has_value() && setting.value() <= 16 && setting.value() >= 1)
                AnisotropyOverride.set_from_config(setting);

            if (AnisotropyOverride.has_value() && (AnisotropyOverride.value() > 16 || AnisotropyOverride.value() < 1))
                AnisotropyOverride.reset();

            AnisotropySkipPointFilter.set_from_config(readBool("Anisotropy", "SkipPointFilter"));
            AnisotropyModifyComp.set_from_config(readBool("Anisotropy", "ModifyComparison"));
            AnisotropyModifyMinMax.set_from_config(readBool("Anisotropy", "ModifyMinMax"));
        }

        // Mipmap
        {
            if (auto setting = readFloat("Mipmap", "MipmapBiasOverride");
                setting.has_value() && setting.value() <= 15.0 && setting.value() >= -15.0)
                MipmapBiasOverride.set_from_config(setting);

            // Unsure if that's needed but it resets invalid MipmapBiasOverride on config reload
            // Unexpected place for it but could be playing a role
            if (MipmapBiasOverride.has_value() &&
                (MipmapBiasOverride.value() > 15.0 || MipmapBiasOverride.value() < -15.0))
                MipmapBiasOverride.reset();

            MipmapBiasFixedOverride.set_from_config(readBool("Mipmap", "MipmapBiasFixedOverride"));
            MipmapBiasScaleOverride.set_from_config(readBool("Mipmap", "MipmapBiasScaleOverride"));
            MipmapBiasOverrideAll.set_from_config(readBool("Mipmap", "MipmapBiasOverrideAll"));
        }

        // Process Filter
        {
            ProcessExclusionList.set_from_config(readWString("ProcessFilter", "ProcessExclusionList", true));
            TargetProcess.set_from_config(readWString("ProcessFilter", "TargetProcessName", true));
        }

        // Hotfixes
        {
            CheckForUpdate.set_from_config(readBool("Hotfix", "CheckForUpdate"));
            DisableOverlays.set_from_config(readBool("Hotfix", "DisableOverlays"));

            SimulateWaitableObject.set_from_config(readBool("Hotfix", "SimulateWaitableObject"));

            if (auto setting = readInt("Hotfix", "RoundInternalResolution"); setting.has_value() && setting > 0)
                RoundInternalResolution.set_from_config(setting);

            RestoreComputeSignature.set_from_config(readBool("Hotfix", "RestoreComputeSignature"));
            RestoreGraphicSignature.set_from_config(readBool("Hotfix", "RestoreGraphicSignature"));
            ExtendedStateRestore.set_from_config(readBool("Hotfix", "ExtendedStateRestore"));
            PreferDedicatedGpu.set_from_config(readBool("Hotfix", "PreferDedicatedGpu"));
            PreferFirstDedicatedGpu.set_from_config(readBool("Hotfix", "PreferFirstDedicatedGpu"));
            SkipFirstFrames.set_from_config(readInt("Hotfix", "SkipFirstFrames"));
            UsePrecompiledShaders.set_from_config(readBool("Hotfix", "UsePrecompiledShaders"));
            ColorResourceBarrier.set_from_config(readInt("Hotfix", "ColorResourceBarrier"));
            MVResourceBarrier.set_from_config(readInt("Hotfix", "MotionVectorResourceBarrier"));
            DepthResourceBarrier.set_from_config(readInt("Hotfix", "DepthResourceBarrier"));
            MaskResourceBarrier.set_from_config(readInt("Hotfix", "ColorMaskResourceBarrier"));
            ExposureResourceBarrier.set_from_config(readInt("Hotfix", "ExposureResourceBarrier"));
            OutputResourceBarrier.set_from_config(readInt("Hotfix", "OutputResourceBarrier"));
            CreateD3D12DeviceForLuma.set_from_config(readBool("Hotfix", "CreateD3D12DeviceForLuma"));
        }

        // Dx11 with Dx12
        {
            Dx11DelayedInit.set_from_config(readBool("Dx11withDx12", "UseDelayedInit"));
            DontUseNTShared.set_from_config(readBool("Dx11withDx12", "DontUseNTShared"));
        }

        // NvApi
        {
            DisableFlipMetering.set_from_config(readBool("NvApi", "DisableFlipMetering"));
            DisableOTA.set_from_config(readBool("NvApi", "DisableOTA"));
        }

        // Spoofing
        {
            DxgiSpoofing.set_from_config(readBool("Spoofing", "Dxgi"));
            DxgiFactoryWrapping.set_from_config(readBool("Spoofing", "DxgiFactoryWrapping"));
            DxgiVRAM.set_from_config(readInt("Spoofing", "DxgiVRAM"));
            VulkanSpoofing.set_from_config(readBool("Spoofing", "Vulkan"));
            VulkanExtensionSpoofing.set_from_config(readBool("Spoofing", "VulkanExtensionSpoofing"));
            VulkanVRAM.set_from_config(readInt("Spoofing", "VulkanVRAM"));
            VulkanSkipHooks.set_from_config(readBool("Vulkan", "SkipHooks"));
            SpoofedGPUName.set_from_config(readWString("Spoofing", "SpoofedGPUName"));
            StreamlineSpoofing.set_from_config(readBool("Spoofing", "StreamlineSpoofing"));
            SpoofHAGS.set_from_config(readBool("Spoofing", "SpoofHAGS"));
            SpoofFeatureLevel.set_from_config(readBool("Spoofing", "D3DFeatureLevel"));
            SpoofedVendorId.set_from_config(readUInt("Spoofing", "SpoofedVendorId"));
            SpoofedDeviceId.set_from_config(readUInt("Spoofing", "SpoofedDeviceId"));
            TargetVendorId.set_from_config(readUInt("Spoofing", "TargetVendorId"));
            TargetDeviceId.set_from_config(readUInt("Spoofing", "TargetDeviceId"));
            UESpoofIntelAtomics64.set_from_config(readBool("Spoofing", "UEIntelAtomics"));
            SpoofRegistry.set_from_config(readBool("Spoofing", "Registry"));
            SpoofedDriver.set_from_config(readWString("Spoofing", "RegistryDriver"));
            SpoofUser32.set_from_config(readBool("Spoofing", "User32"));

            // Enable HAGS when DLSS-G will be used
            if (!SpoofHAGS.has_value())
            {
                SpoofHAGS.set_volatile_value(FGInput.value_or_default() == FGInput::NvngxFG ||
                                             FGInput.value_or_default() == FGInput::DLSSG);
            }
        }

        // fakenvapi
        {
            UseFakenvapi.set_from_config(readBool("fakenvapi", "UseFakenvapi"));

            if (auto v = readEnum<LFX1Mode>("fakenvapi", "LatencyFlex1Mode"))
                FN_LatencyFlex1Mode.set_from_config(*v);
            else
                FN_LatencyFlex1Mode.reset();

            if (auto v = readEnum<ForceReflex>("fakenvapi", "ForceReflex"))
                FN_ForceReflex.set_from_config(*v);
            else
                FN_ForceReflex.reset();

            // 0 was none, it's the default now
            if (auto v = readUInt("fakenvapi", "LowLatencyInput");
                v.has_value() && *v > (uint32_t) ::LowLatencyInput::Auto && *v < (uint32_t) ::LowLatencyInput::_)
                LowLatencyInput.set_from_config((::LowLatencyInput) *v);
            else
                LowLatencyInput.reset();

            if (auto v = readUInt("fakenvapi", "LowLatencyOutput");
                v.has_value() && *v > (uint32_t) LowLatencyMode::Auto && *v < (uint32_t) LowLatencyMode::_)
                LowLatencyOutput.set_from_config((LowLatencyMode) *v);
            else
                LowLatencyOutput.reset();

            LowLatencySleepBeforeInput.set_from_config(readBool("fakenvapi", "SleepBeforeInput"));

            // DMFG is a mess with our reflex implementations, disable by default
            if (FGDLSSGOverrideForceDMFG.value_or_default() && !FN_ForceReflex.has_value())
                FN_ForceReflex.set_volatile_value(ForceReflex::ForceDisable);
        }

        // Inputs
        {
            EnableDlssInputs.set_from_config(readBool("Inputs", "EnableDlssInputs"));
            EnableXeSSInputs.set_from_config(readBool("Inputs", "EnableXeSSInputs"));

            EnableFsr2Inputs.set_from_config(readBool("Inputs", "EnableFsr2Inputs"));
            UseFsr2Inputs.set_from_config(readBool("Inputs", "UseFsr2Inputs"));
            UseFsr2Dx11Inputs.set_from_config(readBool("Inputs", "UseFsr2Dx11Inputs"));
            UseFsr2VulkanInputs.set_from_config(readBool("Inputs", "UseFsr2VulkanInputs"));
            Fsr2Pattern.set_from_config(readBool("Inputs", "Fsr2Pattern"));

            EnableFsr3Inputs.set_from_config(readBool("Inputs", "EnableFsr3Inputs"));
            UseFsr3Inputs.set_from_config(readBool("Inputs", "UseFsr3Inputs"));
            Fsr3Pattern.set_from_config(readBool("Inputs", "Fsr3Pattern"));

            EnableFfxInputs.set_from_config(readBool("Inputs", "EnableFfxInputs"));
            UseFfxInputs.set_from_config(readBool("Inputs", "UseFfxInputs"));
            EnableHotSwapping.set_from_config(readBool("Inputs", "EnableHotSwapping"));
        }

        // Plugins
        {
            PluginPath.set_from_config(readWString("Plugins", "Path"));
            LoadSpecialK.set_from_config(readBool("Plugins", "LoadSpecialK"));
            LoadReShade.set_from_config(readBool("Plugins", "LoadReShade"));
            LoadAsiPlugins.set_from_config(readBool("Plugins", "LoadAsiPlugins"));
            LateAsiPluginsDelay.set_from_config(readInt("Plugins", "LateAsiPluginsDelay"));
        }

        // HDR
        {
            ForceHDR.set_from_config(readBool("HDR", "ForceHDR"));
            UseHDR10.set_from_config(readBool("HDR", "UseHDR10"));
            SkipColorSpace.set_from_config(readBool("HDR", "SkipColorSpace"));
        }

        // V-Sync
        {
            OverrideVsync.set_from_config(readBool("V-Sync", "OverrideVsync"));
            ForceVsync.set_from_config(readBool("V-Sync", "ForceVsync"));
            VsyncInterval.set_from_config(readInt("V-Sync", "SyncInterval"));
            VulkanPresentMode.set_from_config(readInt("V-Sync", "VulkanPresentMode"));
            VsyncThroughVulkan.set_from_config(readBool("V-Sync", "VsyncThroughVulkan"));
        }

        // Libraries
        {
            MainDllPath.set_from_config(readWString("Libraries", "OptiDllPath"));

            NvngxPath.set_from_config(readWString("Libraries", "NvngxPath"));
            NVNGX_DLSS_Library.set_from_config(readWString("Libraries", "NvngxDlssPath"));
            DLSSFeaturePath.set_from_config(readWString("Libraries", "NvngxFeaturePath"));
            NvapiDllPath.set_from_config(readWString("Libraries", "NvapiPath"));

            FfxDx12Path.set_from_config(readWString("Libraries", "FfxDx12Path"));
            FfxDx12SRPath.set_from_config(readWString("Libraries", "FfxDx12SRPath"));
            FfxDx12FGPath.set_from_config(readWString("Libraries", "FfxDx12FGPath"));
            FfxDx12RRPath.set_from_config(readWString("Libraries", "FfxDx12RRPath"));
            FfxDx12RCPath.set_from_config(readWString("Libraries", "FfxDx12RCPath"));
            FfxVkPath.set_from_config(readWString("Libraries", "FfxVkPath"));
            FfxVkSRPath.set_from_config(readWString("Libraries", "FfxVkSRPath"));
            FfxVkFGPath.set_from_config(readWString("Libraries", "FfxVkFGPath"));

            XeSSLibrary.set_from_config(readWString("Libraries", "XeSSPath"));
            XeFGLibrary.set_from_config(readWString("Libraries", "XeFGPath"));
            XeLLLibrary.set_from_config(readWString("Libraries", "XeLLPath"));
            XeSSDx11Library.set_from_config(readWString("Libraries", "XeSSDx11Path"));
        }

        // Relative paths are based on Opti's folder
        for (auto path : { &MainDllPath, &NvngxPath, &NVNGX_DLSS_Library, &DLSSFeaturePath, &NvapiDllPath, &FfxDx12Path,
                           &FfxDx12SRPath, &FfxDx12FGPath, &FfxDx12RRPath, &FfxDx12RCPath, &FfxVkPath, &FfxVkSRPath,
                           &FfxVkFGPath, &XeSSLibrary, &XeFGLibrary, &XeLLLibrary, &XeSSDx11Library, &PluginPath })
        {
            if (path->has_value() && !path->value().empty() && std::filesystem::path(path->value()).is_relative())
                path->set_volatile_value((Util::DllPath().parent_path() / path->value()).wstring());
        }

        // Reading old configs for compatibility reasons
        {
            _DONTUSE_Fsr4ForceEnableInt8.set_from_config(readBool("FSR", "Fsr4ForceEnableInt8"));

            // Named Fsr4ForceModel in older nightlies
            if (!Fsr4GpuSupport.has_value())
            {
                if (auto v = readEnum<FSR4Support>("FSR", "Fsr4ForceModel"))
                    Fsr4GpuSupport.set_from_config(*v);
            }

            // Named LatencyFlexMode before LatencyFleX 2
            if (!FN_LatencyFlex1Mode.has_value())
            {
                if (auto v = readEnum<LFX1Mode>("fakenvapi", "LatencyFlexMode"))
                    FN_LatencyFlex1Mode.set_from_config(*v);
            }

            // Only dark and light before there were more themes
            if (!Theme.has_value())
            {
                if (readBool("Menu", "LightTheme").value_or(false))
                    Theme.set_from_config(MenuTheme::Light);
            }
        }

        return true;
    }

    return false;
}

bool Config::LoadFromPath(const wchar_t* InPath)
{
    std::filesystem::path iniPath(InPath);
    auto newPath = iniPath / fileName;

    std::lock_guard<std::recursive_mutex> lock(iniMutex);

    if (Reload(newPath))
    {
        absoluteFileName = newPath;
        return true;
    }

    return false;
}

std::string GetBoolValue(std::optional<bool> value)
{
    if (!value.has_value())
        return "auto";

    return value.value() ? "true" : "false";
}

template <typename T> std::string GetIntValue(std::optional<T> value, bool getHex = false)
{
    if (!value.has_value())
        return "auto";

    if constexpr (std::is_enum_v<T>)
    {
        using Underlying = std::underlying_type_t<T>;
        Underlying v = static_cast<Underlying>(value.value());

        if (getHex)
            return std::format("{:#x}", v);

        return std::to_string(v);
    }
    else
    {
        if (getHex)
            return std::format("{:#x}", value.value());

        return std::to_string(value.value());
    }
}

std::string GetFloatValue(std::optional<float> value)
{
    if (!value.has_value() || !std::isfinite(*value))
        return "auto";

    char buf[64];
    const auto [end, error] = std::to_chars(buf, buf + sizeof(buf), *value, std::chars_format::fixed, 6);
    return error == std::errc() ? std::string(buf, end) : "auto";
}

// How a key's value is packed in a settings code
enum class OverlayValueType
{
    Bool,
    Index,
    Float,
    Color,
    Text,
};

struct OverlayIniKey
{
    const char* name;
    OverlayValueType type;
};

// FPS overlay settings, in the Menu section. Codes refer to a key by its place here, so new keys go at the end.
static const OverlayIniKey overlayIniKeys[] = {
    { "OverlaysUseTheme", OverlayValueType::Bool },
    { "FpsOverlayPos", OverlayValueType::Index },
    { "FpsOverlayType", OverlayValueType::Index },
    { "FpsOverlayHorizontal", OverlayValueType::Bool },
    { "FpsOverlayShowRatio", OverlayValueType::Bool },
    { "FpsOverlayCompactLabels", OverlayValueType::Bool },
    { "FpsOverlayRows", OverlayValueType::Text },
    { "FpsOverlayFpsRow", OverlayValueType::Index },
    { "FpsOverlayRowSpacing", OverlayValueType::Float },
    { "FpsOverlayUpdateInterval", OverlayValueType::Float },
    { "FpsOverlayAlpha", OverlayValueType::Float },
    { "FpsScale", OverlayValueType::Float },
    { "FpsOverlayGraphHeight", OverlayValueType::Float },
    { "FpsOverlayPosX", OverlayValueType::Float },
    { "FpsOverlayPosY", OverlayValueType::Float },
    { "FpsOverlayFont", OverlayValueType::Text },
    { "FpsOverlayFontSize", OverlayValueType::Float },
    { "FpsOverlayLetterSpacing", OverlayValueType::Float },
    { "FpsOverlayLabelScale", OverlayValueType::Float },
    { "FpsOverlayValueScale", OverlayValueType::Float },
    { "FpsOverlayLabelColor", OverlayValueType::Color },
    { "FpsOverlayValueColor", OverlayValueType::Color },
    { "FpsOverlayGraphColor", OverlayValueType::Color },
    { "FpsOverlayBGColor", OverlayValueType::Color },
    { "FpsOverlayShadow", OverlayValueType::Index },
    { "FpsOverlayShadowStrength", OverlayValueType::Float },
    { "FpsOverlayShadowColor", OverlayValueType::Color },
    { "FpsOverlayRounding", OverlayValueType::Float },
    { "FpsOverlayHideAverages", OverlayValueType::Bool },
    { "FpsOverlayHideApi", OverlayValueType::Bool },
    { "FpsOverlayHideUpscaler", OverlayValueType::Bool },
    // Hardware rows, off by default. New keys stay at the end so existing codes keep their place.
    { "FpsOverlayShowGpuTemp", OverlayValueType::Bool },
    { "FpsOverlayShowGpuHotspot", OverlayValueType::Bool },
    { "FpsOverlayShowGpuPower", OverlayValueType::Bool },
    { "FpsOverlayShowGpuUsage", OverlayValueType::Bool },
    { "FpsOverlayShowCpuTemp", OverlayValueType::Bool },
    { "FpsOverlayShowCpuHotspot", OverlayValueType::Bool },
    { "FpsOverlayShowCpuUsage", OverlayValueType::Bool },
};

void Config::ReadOverlaySettings(bool assign)
{
    // Loading the ini fills only what isn't set yet, applying a code replaces the values
    auto apply = [assign](auto& setting, const auto& value)
    {
        if (assign)
            setting = value;
        else
            setting.set_from_config(value);
    };

    auto readClamped = [&](const char* key, float low, float high)
    { return readFloat("Menu", key).transform([=](float value) { return std::clamp(value, low, high); }); };

    auto readColor = [&](const char* key)
    { return readUInt("Menu", key).transform([](uint32_t value) { return value & 0xFFFFFF; }); };

    auto readIndex = [&](const char* key, uint32_t count)
    { return readUInt("Menu", key).transform([=](uint32_t value) { return std::min(value, count - 1); }); };

    apply(OverlaysUseTheme, readBool("Menu", "OverlaysUseTheme"));
    apply(FpsOverlayPosition, readIndex("FpsOverlayPos", FpsOverlayPos_COUNT)
                                  .transform([](uint32_t value) { return (FpsOverlayPos) value; }));
    apply(FpsOverlayType,
          readIndex("FpsOverlayType", FpsOverlay_COUNT).transform([](uint32_t value) { return (FpsOverlay) value; }));
    apply(FpsOverlayHorizontal, readBool("Menu", "FpsOverlayHorizontal"));
    apply(FpsOverlayShowRatio, readBool("Menu", "FpsOverlayShowRatio"));
    apply(FpsOverlayShowGpuTemp, readBool("Menu", "FpsOverlayShowGpuTemp"));
    apply(FpsOverlayShowGpuHotspot, readBool("Menu", "FpsOverlayShowGpuHotspot"));
    apply(FpsOverlayShowGpuPower, readBool("Menu", "FpsOverlayShowGpuPower"));
    apply(FpsOverlayShowGpuUsage, readBool("Menu", "FpsOverlayShowGpuUsage"));
    apply(FpsOverlayShowCpuTemp, readBool("Menu", "FpsOverlayShowCpuTemp"));
    apply(FpsOverlayShowCpuHotspot, readBool("Menu", "FpsOverlayShowCpuHotspot"));
    apply(FpsOverlayShowCpuUsage, readBool("Menu", "FpsOverlayShowCpuUsage"));
    apply(FpsOverlayCompactLabels, readBool("Menu", "FpsOverlayCompactLabels"));
    apply(FpsOverlayHideAverages, readBool("Menu", "FpsOverlayHideAverages"));
    apply(FpsOverlayHideApi, readBool("Menu", "FpsOverlayHideApi"));
    apply(FpsOverlayHideUpscaler, readBool("Menu", "FpsOverlayHideUpscaler"));
    apply(FpsOverlayRows, readString("Menu", "FpsOverlayRows", true));
    apply(FpsOverlayFpsRowType, readIndex("FpsOverlayFpsRow", FpsOverlayFpsRow_COUNT)
                                    .transform([](uint32_t value) { return (FpsOverlayFpsRow) value; }));
    apply(FpsOverlayRowSpacing, readClamped("FpsOverlayRowSpacing", 0.0f, 32.0f));
    apply(FpsOverlayUpdateInterval, readClamped("FpsOverlayUpdateInterval", 0.0f, 1000.0f));
    apply(FpsOverlayAlpha, readClamped("FpsOverlayAlpha", 0.0f, 1.0f));
    apply(FpsScale, readClamped("FpsScale", 0.5f, 3.0f));
    apply(FpsOverlayGraphHeight, readClamped("FpsOverlayGraphHeight", 0.5f, 3.0f));
    apply(FpsOverlayPosX, readClamped("FpsOverlayPosX", 0.0f, 1.0f));
    apply(FpsOverlayPosY, readClamped("FpsOverlayPosY", 0.0f, 1.0f));
    apply(FpsOverlayFont, readString("Menu", "FpsOverlayFont"));
    apply(FpsOverlayFontSize, readClamped("FpsOverlayFontSize", 8.0f, 48.0f));
    apply(FpsOverlayLetterSpacing, readClamped("FpsOverlayLetterSpacing", -2.0f, 8.0f));
    apply(FpsOverlayLabelScale, readClamped("FpsOverlayLabelScale", 0.5f, 2.0f));
    apply(FpsOverlayValueScale, readClamped("FpsOverlayValueScale", 0.5f, 2.0f));
    apply(FpsOverlayLabelColor, readColor("FpsOverlayLabelColor"));
    apply(FpsOverlayValueColor, readColor("FpsOverlayValueColor"));
    apply(FpsOverlayGraphColor, readColor("FpsOverlayGraphColor"));
    apply(FpsOverlayBGColor, readColor("FpsOverlayBGColor"));
    apply(FpsOverlayShadowType, readIndex("FpsOverlayShadow", FpsOverlayShadow_COUNT)
                                    .transform([](uint32_t value) { return (FpsOverlayShadow) value; }));
    apply(FpsOverlayShadowStrength, readClamped("FpsOverlayShadowStrength", 0.0f, 1.0f));
    apply(FpsOverlayShadowColor, readColor("FpsOverlayShadowColor"));
    apply(FpsOverlayRounding, readClamped("FpsOverlayRounding", 0.0f, 16.0f));
}

void Config::WriteOverlaySettings()
{
    ini.SetValue("Menu", "OverlaysUseTheme", GetBoolValue(OverlaysUseTheme.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayPos", GetIntValue(FpsOverlayPosition.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayType", GetIntValue(FpsOverlayType.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayHorizontal", GetBoolValue(FpsOverlayHorizontal.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayShowRatio", GetBoolValue(FpsOverlayShowRatio.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayShowGpuTemp", GetBoolValue(FpsOverlayShowGpuTemp.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayShowGpuHotspot", GetBoolValue(FpsOverlayShowGpuHotspot.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayShowGpuPower", GetBoolValue(FpsOverlayShowGpuPower.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayShowGpuUsage", GetBoolValue(FpsOverlayShowGpuUsage.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayShowCpuTemp", GetBoolValue(FpsOverlayShowCpuTemp.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayShowCpuHotspot", GetBoolValue(FpsOverlayShowCpuHotspot.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayShowCpuUsage", GetBoolValue(FpsOverlayShowCpuUsage.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayCompactLabels", GetBoolValue(FpsOverlayCompactLabels.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayHideAverages", GetBoolValue(FpsOverlayHideAverages.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayHideApi", GetBoolValue(FpsOverlayHideApi.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayHideUpscaler", GetBoolValue(FpsOverlayHideUpscaler.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayRows", FpsOverlayRows.value_for_config_or("auto").c_str());
    ini.SetValue("Menu", "FpsOverlayFpsRow", GetIntValue(FpsOverlayFpsRowType.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayRowSpacing", GetFloatValue(FpsOverlayRowSpacing.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayUpdateInterval",
                 GetFloatValue(FpsOverlayUpdateInterval.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayAlpha", GetFloatValue(FpsOverlayAlpha.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsScale", GetFloatValue(FpsScale.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayGraphHeight", GetFloatValue(FpsOverlayGraphHeight.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayPosX", GetFloatValue(FpsOverlayPosX.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayPosY", GetFloatValue(FpsOverlayPosY.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayFont", FpsOverlayFont.value_for_config_or("auto").c_str());
    ini.SetValue("Menu", "FpsOverlayFontSize", GetFloatValue(FpsOverlayFontSize.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayLetterSpacing", GetFloatValue(FpsOverlayLetterSpacing.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayLabelScale", GetFloatValue(FpsOverlayLabelScale.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayValueScale", GetFloatValue(FpsOverlayValueScale.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayLabelColor", GetIntValue(FpsOverlayLabelColor.value_for_config(), true).c_str());
    ini.SetValue("Menu", "FpsOverlayValueColor", GetIntValue(FpsOverlayValueColor.value_for_config(), true).c_str());
    ini.SetValue("Menu", "FpsOverlayGraphColor", GetIntValue(FpsOverlayGraphColor.value_for_config(), true).c_str());
    ini.SetValue("Menu", "FpsOverlayBGColor", GetIntValue(FpsOverlayBGColor.value_for_config(), true).c_str());
    ini.SetValue("Menu", "FpsOverlayShadow", GetIntValue(FpsOverlayShadowType.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayShadowStrength",
                 GetFloatValue(FpsOverlayShadowStrength.value_for_config()).c_str());
    ini.SetValue("Menu", "FpsOverlayShadowColor", GetIntValue(FpsOverlayShadowColor.value_for_config(), true).c_str());
    ini.SetValue("Menu", "FpsOverlayRounding", GetFloatValue(FpsOverlayRounding.value_for_config()).c_str());
}

// The code: a versioned prefix and, as base64, the keys that differ from their defaults, each as its place in
// overlayIniKeys and its value packed
static constexpr std::string_view overlayCodePrefix = "OptiOverlay1:";
static constexpr std::string_view overlayKeyPrefix = "FpsOverlay";

static std::string_view OverlayCodeKey(std::string_view key)
{
    if (key.starts_with(overlayKeyPrefix))
        key.remove_prefix(overlayKeyPrefix.size());

    return key;
}

static constexpr std::string_view base64Chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static std::string Base64Encode(std::string_view data)
{
    std::string out;
    uint32_t bits = 0;
    int count = 0;

    for (unsigned char c : data)
    {
        bits = (bits << 8) | c;
        count += 8;

        for (; count >= 6; count -= 6)
            out += base64Chars[(bits >> (count - 6)) & 0x3F];
    }

    // Without the padding, the decoder doesn't need it
    if (count > 0)
        out += base64Chars[(bits << (6 - count)) & 0x3F];

    return out;
}

// Skips whitespace, so a code a chat wrapped over lines still decodes, and the padding
static std::optional<std::string> Base64Decode(std::string_view data)
{
    std::string out;
    uint32_t bits = 0;
    int count = 0;

    for (char c : data)
    {
        if (c == '=' || std::isspace((unsigned char) c))
            continue;

        const auto value = base64Chars.find(c);
        if (value == std::string_view::npos)
            return std::nullopt;

        bits = (bits << 6) | static_cast<uint32_t>(value);
        count += 6;

        if (count >= 8)
        {
            count -= 8;
            out += static_cast<char>((bits >> count) & 0xFF);
        }
    }

    return out;
}

// A value as the ini has it, packed by its type: a byte for a bool or an index, three for a color, four for a float,
// a text as its length and characters
static void PackOverlayValue(std::string& data, OverlayValueType type, const char* value)
{
    switch (type)
    {
    case OverlayValueType::Bool:
        data += static_cast<char>(lstrcmpiA(value, "true") == 0);
        break;

    case OverlayValueType::Index:
        data += static_cast<char>(std::strtoul(value, nullptr, 10));
        break;

    case OverlayValueType::Color:
    {
        const auto rgb = std::strtoul(value, nullptr, 16);
        data += static_cast<char>(rgb >> 16);
        data += static_cast<char>(rgb >> 8);
        data += static_cast<char>(rgb);
        break;
    }

    case OverlayValueType::Float:
    {
        float number = 0.0f;
        if (value != nullptr)
            isFloat(value, number);
        data.append(reinterpret_cast<const char*>(&number), sizeof(number));
        break;
    }

    case OverlayValueType::Text:
    {
        const size_t length = std::min<size_t>(std::strlen(value), 255);
        data += static_cast<char>(length);
        data.append(value, length);
        break;
    }
    }
}

// Packed values back as the Key=Value text, nothing for an unknown key or data that ends inside a value
static std::optional<std::string> UnpackOverlayValues(std::string_view data)
{
    std::string text;

    while (!data.empty())
    {
        const auto index = static_cast<uint8_t>(data.front());
        data.remove_prefix(1);

        if (index >= std::size(overlayIniKeys))
            return std::nullopt;

        const auto& key = overlayIniKeys[index];

        size_t size = 1;
        if (key.type == OverlayValueType::Color)
            size = 3;
        else if (key.type == OverlayValueType::Float)
            size = sizeof(float);
        else if (key.type == OverlayValueType::Text && !data.empty())
            size += static_cast<uint8_t>(data.front());

        if (data.size() < size)
            return std::nullopt;

        const auto bytes = data.substr(0, size);
        data.remove_prefix(size);

        auto byte = [&](size_t i) { return static_cast<uint32_t>(static_cast<uint8_t>(bytes[i])); };

        std::string value;

        switch (key.type)
        {
        case OverlayValueType::Bool:
            value = byte(0) != 0 ? "true" : "false";
            break;

        case OverlayValueType::Index:
            value = std::to_string(byte(0));
            break;

        case OverlayValueType::Color:
            value = std::format("{:#08x}", (byte(0) << 16) | (byte(1) << 8) | byte(2));
            break;

        case OverlayValueType::Float:
        {
            float number;
            std::memcpy(&number, bytes.data(), sizeof(number));
            value = std::format("{}", number);
            break;
        }

        case OverlayValueType::Text:
            value = bytes.substr(1);
            break;
        }

        text += std::format("{}={};", OverlayCodeKey(key.name), value);
    }

    return text;
}

std::string Config::ExportOverlaySettings()
{
    std::lock_guard<std::recursive_mutex> lock(iniMutex);

    WriteOverlaySettings();

    std::string data;

    for (size_t i = 0; i < std::size(overlayIniKeys); i++)
    {
        const char* value = ini.GetValue("Menu", overlayIniKeys[i].name, "auto");

        if (value == nullptr || lstrcmpiA(value, "auto") == 0)
            continue;

        data += static_cast<char>(i);
        PackOverlayValue(data, overlayIniKeys[i].type, value);
    }

    return std::string(overlayCodePrefix) + Base64Encode(data);
}

bool Config::ImportOverlaySettings(std::string_view code)
{
    while (!code.empty() && std::isspace((unsigned char) code.front()))
        code.remove_prefix(1);

    while (!code.empty() && std::isspace((unsigned char) code.back()))
        code.remove_suffix(1);

    if (!code.starts_with(overlayCodePrefix))
        return false;

    code.remove_prefix(overlayCodePrefix.size());

    auto data = Base64Decode(code);
    if (!data.has_value())
        return false;

    auto text = UnpackOverlayValues(data.value());
    if (!text.has_value())
        return false;

    return ApplyOverlaySettings(text.value());
}

bool Config::ApplyOverlaySettings(std::string_view text)
{
    std::lock_guard<std::recursive_mutex> lock(iniMutex);

    // Known keys only, their values are checked as the ini's are
    std::vector<std::pair<const char*, std::string>> values;
    std::istringstream entries { std::string(text) };
    std::string entry;

    while (std::getline(entries, entry, ';'))
    {
        const auto separator = entry.find('=');
        if (separator == std::string::npos)
            continue;

        const std::string_view name = std::string_view(entry).substr(0, separator);
        std::string value = entry.substr(separator + 1);

        // A font by its name in the Windows fonts folder, not a path on the computer it was copied from
        if (name == OverlayCodeKey("FpsOverlayFont") && value.find_first_of("\\/:") != std::string::npos)
            continue;

        for (const auto& key : overlayIniKeys)
        {
            if (OverlayCodeKey(key.name) == name)
            {
                values.emplace_back(key.name, std::move(value));
                break;
            }
        }
    }

    // A code with text but no known key is broken or from a later version
    if (values.empty() && !text.empty())
        return false;

    // What the code doesn't list goes back to its default
    for (const auto& key : overlayIniKeys)
        ini.SetValue("Menu", key.name, "auto");

    for (const auto& [key, value] : values)
        ini.SetValue("Menu", key, value.c_str());

    ReadOverlaySettings(true);
    LOG_INFO("Applied {} FPS overlay settings", values.size());

    return true;
}

bool Config::SaveIni()
{
    std::lock_guard<std::recursive_mutex> lock(iniMutex);

    // Upscalers
    {
        // A custom name is saved in place of the upscaler it runs as
        auto SaveUpscaler = [&](const char* key, auto& upscalerSetting, auto& customSetting)
        {
            auto upscaler = upscalerSetting.value_for_config();
            auto custom = customSetting.value_or("");

            if (!custom.empty() && (upscaler == Upscaler::FFX || upscaler == Upscaler::FFX_on12 ||
                                    upscaler == Upscaler::DLSS || upscaler == Upscaler::DLSS_on12))
            {
                ini.SetValue("Upscalers", key, custom.c_str());
                return;
            }

            std::string value = upscaler
                                    .transform(EnumToCode<Upscaler>) // Turn enum into string
                                    .value_or("auto");

            ini.SetValue("Upscalers", key, value.c_str());
        };

        SaveUpscaler("Dx11Upscaler", Instance()->Dx11Upscaler, Instance()->CustomUpscalerDx11);
        SaveUpscaler("Dx12Upscaler", Instance()->Dx12Upscaler, Instance()->CustomUpscaler);
        SaveUpscaler("VulkanUpscaler", Instance()->VulkanUpscaler, Instance()->CustomUpscalerVk);

        if (auto regular = Instance()->RRRegularUpscaler.value_for_config(); regular.has_value())
            ini.SetValue("Upscalers", "RRUpscaler", EnumToCode(regular.value()).c_str());
        else
            ini.SetValue("Upscalers", "RRUpscaler", Instance()->CustomRRUpscaler.value_for_config_or("auto").c_str());

        ini.SetValue("Upscalers", "RRAllowRegularUpscalers",
                     GetBoolValue(Instance()->RRAllowRegularUpscalers.value_for_config()).c_str());
    }

    // Frame Generation
    {
        ini.SetValue("FrameGen", "Enabled", GetBoolValue(Instance()->FGEnabled.value_for_config()).c_str());
        ini.SetValue("FrameGen", "DebugView", GetBoolValue(Instance()->FGDebugView.value_for_config()).c_str());

        std::string FGInputString =
            Instance()->FGInput.value_for_config().transform(EnumToCode<enum FGInput>).value_or("auto");
        ini.SetValue("FrameGen", "FGInput", FGInputString.c_str());

        std::string FGOutputString =
            Instance()->FGOutput.value_for_config().transform(EnumToCode<enum FGOutput>).value_or("auto");
        ini.SetValue("FrameGen", "FGOutput", FGOutputString.c_str());

        std::string FGNvngxReplacementString = "auto";
        if (auto FGNvngxReplacementHeld = Instance()->FGNvngxReplacement.value_for_config();
            FGNvngxReplacementHeld.has_value())
        {
            if (FGNvngxReplacementHeld.value() == FGNvngxReplacement::Custom)
                FGNvngxReplacementString = State::Instance().fgNvngxCustom;
            else
                FGNvngxReplacementString = EnumToCode(FGNvngxReplacementHeld.value());
        }
        ini.SetValue("FrameGen", "FGNvngxReplacement", FGNvngxReplacementString.c_str());

        std::optional<int> ftInput;
        if (Instance()->FTInput.has_value())
            ftInput = (int) Instance()->FTInput.value();

        ini.SetValue("FrameGen", "FTInput", GetIntValue(ftInput).c_str());
        ini.SetValue("FrameGen", "DrawUIOverFG", GetBoolValue(Instance()->FGDrawUIOverFG.value_for_config()).c_str());
        ini.SetValue("FrameGen", "UIPremultipliedAlpha",
                     GetBoolValue(Instance()->FGUIPremultipliedAlpha.value_for_config()).c_str());
        ini.SetValue("FrameGen", "DisableHudless",
                     GetBoolValue(Instance()->FGDisableHudless.value_for_config()).c_str());
        ini.SetValue("FrameGen", "DisableUI", GetBoolValue(Instance()->FGDisableUI.value_for_config()).c_str());
        ini.SetValue("FrameGen", "SkipReset", GetBoolValue(Instance()->FGSkipReset.value_for_config()).c_str());
        ini.SetValue("FrameGen", "SynthesizedMotion",
                     GetBoolValue(Instance()->FGSynthesizedMotion.value_for_config()).c_str());
        ini.SetValue("FrameGen", "SynthesizedFastMotion",
                     GetFloatValue(Instance()->FGSynthesizedFastMotion.value_for_config()).c_str());
        ini.SetValue("FrameGen", "SynthesizedIncoherence",
                     GetFloatValue(Instance()->FGSynthesizedIncoherence.value_for_config()).c_str());
        ini.SetValue("FrameGen", "SynthesizedMinFps",
                     GetFloatValue(Instance()->FGSynthesizedMinFps.value_for_config()).c_str());
        ini.SetValue("FrameGen", "SynthesizedHudDepth",
                     GetBoolValue(Instance()->FGSynthesizedHudDepth.value_for_config()).c_str());
        ini.SetValue("FrameGen", "SynthesizedHudLayer",
                     GetBoolValue(Instance()->FGSynthesizedHudLayer.value_for_config()).c_str());
        ini.SetValue("FrameGen", "SynthesizedHudMargin",
                     GetIntValue(Instance()->FGSynthesizedHudMargin.value_for_config()).c_str());
        ini.SetValue("FrameGen", "RectLeft", GetIntValue(Instance()->FGRectLeft.value_for_config()).c_str());
        ini.SetValue("FrameGen", "RectTop", GetIntValue(Instance()->FGRectTop.value_for_config()).c_str());
        ini.SetValue("FrameGen", "RectWidth", GetIntValue(Instance()->FGRectWidth.value_for_config()).c_str());
        ini.SetValue("FrameGen", "RectHeight", GetIntValue(Instance()->FGRectHeight.value_for_config()).c_str());
        ini.SetValue("FrameGen", "AllowedFrameAhead",
                     GetIntValue(Instance()->FGAllowedFrameAhead.value_for_config()).c_str());
        ini.SetValue("FrameGen", "DepthValidNow", GetBoolValue(Instance()->FGDepthValidNow.value_for_config()).c_str());
        ini.SetValue("FrameGen", "VelocityValidNow",
                     GetBoolValue(Instance()->FGVelocityValidNow.value_for_config()).c_str());
        ini.SetValue("FrameGen", "HudlessValidNow",
                     GetBoolValue(Instance()->FGHudlessValidNow.value_for_config()).c_str());
        ini.SetValue("FrameGen", "OnlyAcceptFirstHudless",
                     GetBoolValue(Instance()->FGOnlyAcceptFirstHudless.value_for_config()).c_str());
        ini.SetValue("FrameGen", "PreserveSwapChain",
                     GetBoolValue(Instance()->FGPreserveSwapChain.value_for_config()).c_str());
        ini.SetValue("FrameGen", "SkipResizeBuffers",
                     GetBoolValue(Instance()->FGSkipResizeBuffers.value_for_config()).c_str());
        ini.SetValue("FrameGen", "ModifyBufferState",
                     GetBoolValue(Instance()->FGModifyBufferState.value_for_config()).c_str());
        ini.SetValue("FrameGen", "ModifySCIndex", GetBoolValue(Instance()->FGModifySCIndex.value_for_config()).c_str());
        ini.SetValue("FrameGen", "HudCutoff", GetFloatValue(Instance()->FGHudCutoff.value_for_config()).c_str());

        std::string overlap =
            Instance()->FGOverlap.value_for_config().transform(EnumToCode<FGOverlapMode>).value_or("auto");
        ini.SetValue("FrameGen", "Overlap", overlap.c_str());
        ini.SetValue("FrameGen", "OverlapMaxFrames",
                     GetIntValue(Instance()->FGOverlapMaxFrames.value_for_config()).c_str());
    }

    // FSR FG output
    {
        ini.SetValue("FSRFG", "DebugTearLines", GetBoolValue(Instance()->FGDebugTearLines.value_for_config()).c_str());
        ini.SetValue("FSRFG", "DebugResetLines",
                     GetBoolValue(Instance()->FGDebugResetLines.value_for_config()).c_str());
        ini.SetValue("FSRFG", "DebugPacingLines",
                     GetBoolValue(Instance()->FGDebugPacingLines.value_for_config()).c_str());
        ini.SetValue("FSRFG", "AllowAsync", GetBoolValue(Instance()->FGAsync.value_for_config()).c_str());
        ini.SetValue("FSRFG", "UseMutexForSwapchain",
                     GetBoolValue(Instance()->FGUseMutexForSwapchain.value_for_config()).c_str());
        ini.SetValue("FSRFG", "FramePacingTuning",
                     GetBoolValue(Instance()->FGFramePacingTuning.value_for_config()).c_str());
        ini.SetValue("FSRFG", "FPTSafetyMarginInMs",
                     GetFloatValue(Instance()->FGFPTSafetyMarginInMs.value_for_config()).c_str());
        ini.SetValue("FSRFG", "FPTVarianceFactor",
                     GetFloatValue(Instance()->FGFPTVarianceFactor.value_for_config()).c_str());
        ini.SetValue("FSRFG", "FPTHybridSpin",
                     GetBoolValue(Instance()->FGFPTAllowHybridSpin.value_for_config()).c_str());
        ini.SetValue("FSRFG", "FPTHybridSpinTime",
                     GetIntValue(Instance()->FGFPTHybridSpinTime.value_for_config()).c_str());
        ini.SetValue("FSRFG", "FPTWaitForSingleObjectOnFence",
                     GetBoolValue(Instance()->FGFPTAllowWaitForSingleObjectOnFence.value_for_config()).c_str());
        ini.SetValue("FSRFG", "EnableWatermark",
                     GetBoolValue(Instance()->FSRFGEnableWatermark.value_for_config()).c_str());
        ini.SetValue("FSRFG", "DisableFlipMetering",
                     GetBoolValue(Instance()->FSRFGDisableFlipMetering.value_for_config()).c_str());
        ini.SetValue("FSRFG", "Provider", Instance()->FSRFGProvider.value_for_config().value_or("auto").c_str());
    }

    // XeFG output
    {
        ini.SetValue("XeFG", "InterpolationCount",
                     GetIntValue(Instance()->FGXeFGInterpolationCount.value_for_config()).c_str());
        ini.SetValue("XeFG", "DynamicMFG", GetBoolValue(Instance()->FGXeFGDynamicMFG.value_for_config()).c_str());
        ini.SetValue("XeFG", "FramerateTargetDMFG",
                     GetFloatValue(Instance()->FGXeFGFramerateTargetDMFG.value_for_config()).c_str());
        ini.SetValue("XeFG", "RoundingDMFG", GetIntValue(Instance()->FGXeFGRoundingDMFG.value_for_config()).c_str());
        ini.SetValue("XeFG", "DynamicAllow1X",
                     GetBoolValue(Instance()->FGXeFGDynamicAllow1X.value_for_config()).c_str());
        ini.SetValue("XeFG", "TargetAsCapDMFG",
                     GetBoolValue(Instance()->FGXeFGTargetAsCapDMFG.value_for_config()).c_str());
        ini.SetValue("XeFG", "OverrideInterpolationCount",
                     GetIntValue(Instance()->FGXeFGOverrideInterpolationCount.value_for_config()).c_str());
        ini.SetValue("XeFG", "IgnoreInitChecks",
                     GetBoolValue(Instance()->FGXeFGIgnoreInitChecks.value_for_config()).c_str());
        ini.SetValue("XeFG", "UIComposition", GetBoolValue(Instance()->FGXeFGUIComposition.value_for_config()).c_str());
        ini.SetValue("XeFG", "DepthInverted", GetBoolValue(Instance()->FGXeFGDepthInverted.value_for_config()).c_str());
        ini.SetValue("XeFG", "JitteredMV", GetBoolValue(Instance()->FGXeFGJitteredMV.value_for_config()).c_str());
        ini.SetValue("XeFG", "HighResMV", GetBoolValue(Instance()->FGXeFGHighResMV.value_for_config()).c_str());
        ini.SetValue("XeFG", "DebugView", GetBoolValue(Instance()->FGXeFGDebugView.value_for_config()).c_str());
        ini.SetValue("XeFG", "ForceBorderless",
                     GetBoolValue(Instance()->FGXeFGForceBorderless.value_for_config()).c_str());
    }

    {
        ini.SetValue("FlipMeter", "InterpolationCount",
                     GetIntValue(Instance()->FGFlipMeterInterpolationCount.value_for_config()).c_str());
        ini.SetValue("FlipMeter", "TargetFps",
                     GetFloatValue(Instance()->FGFlipMeterTargetFps.value_for_config()).c_str());
    }

    {
        ini.SetValue("DLSSG", "InterpolationCount",
                     GetIntValue(Instance()->FGDLSSGInterpolationCount.value_for_config()).c_str());
        ini.SetValue("DLSSG", "UseGamesReflexMarkers",
                     GetBoolValue(Instance()->FGDLSSGUseGamesReflexMarkers.value_for_config()).c_str());
        ini.SetValue("DLSSG", "OverrideInterpolationCount",
                     GetIntValue(Instance()->FGDLSSGOverrideInterpolationCount.value_for_config()).c_str());
        ini.SetValue("DLSSG", "FramerateTargetDMFG",
                     GetFloatValue(Instance()->FGDLSSGFramerateTargetDMFG.value_for_config()).c_str());
        ini.SetValue("DLSSG", "OverrideForceDMFG",
                     GetBoolValue(Instance()->FGDLSSGOverrideForceDMFG.value_for_config()).c_str());
        ini.SetValue("DLSSG", "ForceDMFG", GetBoolValue(Instance()->FGDLSSGForceDMFG.value_for_config()).c_str());
        ini.SetValue("DLSSG", "ReflexBoost", GetBoolValue(Instance()->FGDLSSGReflexBoost.value_for_config()).c_str());
        ini.SetValue("DLSSG", "AdaMfgUnlock", GetBoolValue(Instance()->FGDLSSGAdaMfgUnlock.value_for_config()).c_str());
        ini.SetValue("DLSSG", "BelowAdaUnlock",
                     GetBoolValue(Instance()->FGDLSSGBelowAdaUnlock.value_for_config()).c_str());
        ini.SetValue("DLSSG", "AdaMfgPreset",
                     Instance()->FGDLSSGAdaMfgPreset.value_for_config().value_or("auto").c_str());
        ini.SetValue("DLSSG", "AdaBlackwellKernels",
                     GetBoolValue(Instance()->FGDLSSGAdaBlackwellKernels.value_for_config()).c_str());
        ini.SetValue("DLSSG", "AdaPreferGameProvider",
                     GetBoolValue(Instance()->FGDLSSGAdaPreferGameProvider.value_for_config()).c_str());
        ini.SetValue("DLSSG", "LinuxCuModuleBridge",
                     GetBoolValue(Instance()->FGDLSSGLinuxCuModuleBridge.value_for_config()).c_str());
        ini.SetValue("DLSSG", "HideTransientReflexStatus",
                     GetBoolValue(Instance()->FGDLSSGHideTransientReflexStatus.value_for_config()).c_str());
        ini.SetValue("DLSSG", "FullscreenMenuDetection",
                     GetBoolValue(Instance()->FGDLSSGFullscreenMenuDetection.value_for_config()).c_str());
    }

    // Reprojection
    {
        std::string fillMode =
            ReprojectionFillMode.value_for_config().transform(EnumToCode<ReprojectionFill>).value_or("auto");

        ini.SetValue("Reprojection", "FillMode", fillMode.c_str());

        std::string edgeBlend =
            ReprojectionEdgeBlend.value_for_config().transform(EnumToCode<ReprojectionBlend>).value_or("auto");

        ini.SetValue("Reprojection", "EdgeBlend", edgeBlend.c_str());
        ini.SetValue("Reprojection", "DepthCutoff",
                     GetFloatValue(Instance()->ReprojectionDepthCutoff.value_for_config()).c_str());
        ini.SetValue("Reprojection", "CutoffExpand",
                     GetIntValue(Instance()->ReprojectionCutoffExpand.value_for_config()).c_str());
        ini.SetValue("Reprojection", "LateLatch",
                     GetBoolValue(Instance()->ReprojectionLateLatch.value_for_config()).c_str());
        ini.SetValue("Reprojection", "DirectionCache",
                     GetBoolValue(Instance()->ReprojectionDirectionCache.value_for_config()).c_str());
        ini.SetValue("Reprojection", "ParallaxAuto",
                     GetBoolValue(Instance()->ReprojectionParallaxAuto.value_for_config()).c_str());
        ini.SetValue("Reprojection", "ParallaxScale",
                     GetFloatValue(Instance()->ReprojectionParallaxScale.value_for_config()).c_str());
        ini.SetValue("Reprojection", "ThirdPersonDetection",
                     GetBoolValue(Instance()->ReprojectionThirdPersonDetection.value_for_config()).c_str());

        std::string source =
            ReprojectionSourceMode.value_for_config().transform(EnumToCode<ReprojectionSource>).value_or("auto");
        ini.SetValue("Reprojection", "Source", source.c_str());

        std::string translation = ReprojectionTranslationMode.value_for_config()
                                      .transform(EnumToCode<ReprojectionCameraTranslation>)
                                      .value_or("auto");
        ini.SetValue("Reprojection", "CameraTranslation", translation.c_str());
        ini.SetValue("Reprojection", "UeGameThreadCamera",
                     GetBoolValue(Instance()->ReprojectionUeGameThreadCamera.value_for_config()).c_str());
        ini.SetValue("Reprojection", "CameraScan",
                     GetBoolValue(Instance()->ReprojectionCameraScan.value_for_config()).c_str());
        ini.SetValue("Reprojection", "CameraWaitMs",
                     GetFloatValue(Instance()->ReprojectionCameraWaitMs.value_for_config()).c_str());
    }

    // OptiFG
    {
        ini.SetValue("OptiFG", "DisableHUDFix", GetBoolValue(Instance()->FGDisableHUDFix.value_for_config()).c_str());
        ini.SetValue("OptiFG", "HUDFix", GetBoolValue(Instance()->FGHUDFix.value_for_config()).c_str());
        ini.SetValue("OptiFG", "HUDLimit", GetIntValue(Instance()->FGHUDLimit.value_for_config()).c_str());
        ini.SetValue("OptiFG", "HUDFixExtended", GetBoolValue(Instance()->FGHUDFixExtended.value_for_config()).c_str());
        ini.SetValue("OptiFG", "HUDFixUITexture",
                     GetBoolValue(Instance()->FGHUDFixUITexture.value_for_config()).c_str());
        ini.SetValue("OptiFG", "HUDFixUIUnblend",
                     GetBoolValue(Instance()->FGHUDFixUIUnblend.value_for_config()).c_str());
        ini.SetValue("OptiFG", "HUDFixImmediate",
                     GetBoolValue(Instance()->FGImmediateCapture.value_for_config()).c_str());
        ini.SetValue("OptiFG", "HUDFixPersistentBindings",
                     GetBoolValue(Instance()->FGHudfixPersistentBindings.value_for_config()).c_str());
        ini.SetValue("OptiFG", "UseShards", GetBoolValue(Instance()->FGUseShards.value_for_config()).c_str());
        ini.SetValue("OptiFG", "AlwaysTrackHeaps",
                     GetBoolValue(Instance()->FGAlwaysTrackHeaps.value_for_config()).c_str());
        ini.SetValue("OptiFG", "ResourceBlocking",
                     GetBoolValue(Instance()->FGResourceBlocking.value_for_config()).c_str());

        ini.SetValue("OptiFG", "HudfixDisableRTV",
                     GetBoolValue(Instance()->FGHudfixDisableRTV.value_for_config()).c_str());
        ini.SetValue("OptiFG", "HudfixDisableSRV",
                     GetBoolValue(Instance()->FGHudfixDisableSRV.value_for_config()).c_str());
        ini.SetValue("OptiFG", "HudfixDisableUAV",
                     GetBoolValue(Instance()->FGHudfixDisableUAV.value_for_config()).c_str());
        ini.SetValue("OptiFG", "HudfixDisableOM",
                     GetBoolValue(Instance()->FGHudfixDisableOM.value_for_config()).c_str());
        ini.SetValue("OptiFG", "HudfixDisableDispatch",
                     GetBoolValue(Instance()->FGHudfixDisableDispatch.value_for_config()).c_str());
        ini.SetValue("OptiFG", "HudfixDisableDI",
                     GetBoolValue(Instance()->FGHudfixDisableDI.value_for_config()).c_str());
        ini.SetValue("OptiFG", "HudfixDisableDII",
                     GetBoolValue(Instance()->FGHudfixDisableDII.value_for_config()).c_str());
        ini.SetValue("OptiFG", "HudfixDisableSCR",
                     GetBoolValue(Instance()->FGHudfixDisableSCR.value_for_config()).c_str());
        ini.SetValue("OptiFG", "HudfixDisableSGR",
                     GetBoolValue(Instance()->FGHudfixDisableSGR.value_for_config()).c_str());

        ini.SetValue("OptiFG", "EnableDepthScale",
                     GetBoolValue(Instance()->FGEnableDepthScale.value_for_config()).c_str());
        ini.SetValue("OptiFG", "DepthScaleMax", GetFloatValue(Instance()->FGDepthScaleMax.value_for_config()).c_str());

        ini.SetValue("OptiFG", "HUDFixDontUseSwapchainBuffers",
                     GetBoolValue(Instance()->FGDontUseSwapchainBuffers.value_for_config()).c_str());
        ini.SetValue("OptiFG", "HUDFixRelaxedResolutionCheck",
                     GetBoolValue(Instance()->FGRelaxedResolutionCheck.value_for_config()).c_str());
        ini.SetValue("OptiFG", "ResourceFlip", GetBoolValue(Instance()->FGResourceFlip.value_for_config()).c_str());
        ini.SetValue("OptiFG", "ResourceFlipOffset",
                     GetBoolValue(Instance()->FGResourceFlipOffset.value_for_config()).c_str());
        ini.SetValue("OptiFG", "HudlessFlip", GetBoolValue(Instance()->FGHudlessFlip.value_for_config()).c_str());

        ini.SetValue("OptiFG", "AlwaysCaptureFSRFGSwapchain",
                     GetBoolValue(Instance()->FGAlwaysCaptureFSRFGSwapchain.value_for_config()).c_str());
    }

    // FSR FG Inputs
    {
        ini.SetValue("FSRFGInputs", "SkipConfigForHudless",
                     GetBoolValue(Instance()->FSRFGSkipConfigForHudless.value_for_config()).c_str());
        ini.SetValue("FSRFGInputs", "SkipDispatchForHudless",
                     GetBoolValue(Instance()->FSRFGSkipDispatchForHudless.value_for_config()).c_str());
    }

    // Framerate
    {
        ini.SetValue("Framerate", "FramerateLimit",
                     GetFloatValue(Instance()->FramerateLimit.value_for_config()).c_str());
    }

    // Output Scaling
    {
        ini.SetValue("OutputScaling", "Enabled",
                     GetBoolValue(Instance()->OutputScalingEnabled.value_for_config()).c_str());
        ini.SetValue("OutputScaling", "Multiplier",
                     GetFloatValue(Instance()->OutputScalingMultiplier.value_for_config()).c_str());
        ini.SetValue("OutputScaling", "Downscaler", GetIntValue(Instance()->OutputScalingDownscaler).c_str());
    }

    // FSR common
    {
        ini.SetValue("FSR", "VerticalFov", GetFloatValue(Instance()->FsrVerticalFov.value_for_config()).c_str());
        ini.SetValue("FSR", "HorizontalFov", GetFloatValue(Instance()->FsrHorizontalFov.value_for_config()).c_str());
        ini.SetValue("FSR", "CameraNear", GetFloatValue(Instance()->FsrCameraNear.value_for_config()).c_str());
        ini.SetValue("FSR", "CameraFar", GetFloatValue(Instance()->FsrCameraFar.value_for_config()).c_str());
        ini.SetValue("FSR", "UseFsrInputValues",
                     GetBoolValue(Instance()->FsrUseFsrInputValues.value_for_config()).c_str());
    }

    // FSR
    {
        ini.SetValue("FSR", "VelocityFactor", GetFloatValue(Instance()->FsrVelocity.value_for_config()).c_str());
        ini.SetValue("FSR", "ReactiveScale", GetFloatValue(Instance()->FsrReactiveScale.value_for_config()).c_str());
        ini.SetValue("FSR", "ShadingScale", GetFloatValue(Instance()->FsrShadingScale.value_for_config()).c_str());
        ini.SetValue("FSR", "AccAddPerFrame", GetFloatValue(Instance()->FsrAccAddPerFrame.value_for_config()).c_str());
        ini.SetValue("FSR", "MinDisOccAcc", GetFloatValue(Instance()->FsrMinDisOccAcc.value_for_config()).c_str());
        ini.SetValue("FSR", "DebugView", GetBoolValue(Instance()->FsrDebugView.value_for_config()).c_str());
        ini.SetValue("FSR", "UpscalerIndex", GetIntValue(Instance()->FfxUpscalerIndex.value_for_config()).c_str());

        {
            std::scoped_lock lock(Instance()->_customIndexMutex);

            for (auto& [name, index] : Instance()->_ffxCustomUpscalerIndex)
                ini.SetValue(name.c_str(), "UpscalerIndex", GetIntValue(index.value_for_config()).c_str());
        }
        ini.SetValue("FSR", "FGIndex", GetIntValue(Instance()->FfxFGIndex.value_for_config()).c_str());
        ini.SetValue("FSR", "UseReactiveMaskForTransparency",
                     GetBoolValue(Instance()->FsrUseMaskForTransparency.value_for_config()).c_str());
        ini.SetValue("FSR", "DlssReactiveMaskBias",
                     GetFloatValue(Instance()->DlssReactiveMaskBias.value_for_config()).c_str());
        ini.SetValue("FSR", "Fsr4GpuSupport", GetIntValue(Instance()->Fsr4GpuSupport.value_for_config()).c_str());
        ini.SetValue("FSR", "Fsr4Preset", GetIntValue(Instance()->Fsr4Preset.value_for_config()).c_str());
        ini.SetValue("FSR", "Fsr4Model", GetIntValue(Instance()->Fsr4Model.value_for_config()).c_str());
        ini.SetValue("FSR", "Fsr4EnableWatermark",
                     GetBoolValue(Instance()->Fsr4EnableWatermark.value_for_config()).c_str());
        ini.SetValue("FSR", "Fsr4DoNotLoadAmdxc64",
                     GetBoolValue(Instance()->Fsr4DoNotLoadAmdxc64.value_for_config()).c_str());
        ini.SetValue("FSR", "FsrNonLinearColorSpace",
                     GetBoolValue(Instance()->FsrNonLinearColorSpace.value_for_config()).c_str());
        ini.SetValue("FSR", "FsrNonLinearPQ", GetBoolValue(Instance()->FsrNonLinearPQ.value_for_config()).c_str());
        ini.SetValue("FSR", "FsrNonLinearSRGB", GetBoolValue(Instance()->FsrNonLinearSRGB.value_for_config()).c_str());
        ini.SetValue("FSR", "FsrAgilitySDKUpgrade",
                     GetBoolValue(Instance()->FsrAgilitySDKUpgrade.value_for_config()).c_str());
    }

    // XeSS
    {
        ini.SetValue("XeSS", "UnrealDepth", GetBoolValue(Instance()->XeSSUnrealDepth.value_for_config()).c_str());
        ini.SetValue("XeSS", "BuildPipelines", GetBoolValue(Instance()->BuildPipelines.value_for_config()).c_str());
        ini.SetValue("XeSS", "CreateHeaps", GetBoolValue(Instance()->CreateHeaps.value_for_config()).c_str());
        ini.SetValue("XeSS", "NetworkModel", GetIntValue(Instance()->NetworkModel.value_for_config()).c_str());
    }

    // DLSS
    {
        ini.SetValue("DLSS", "Enabled", GetBoolValue(Instance()->DLSSEnabled.value_for_config()).c_str());

        // --- DLSS 5 Neural Rendering (retoque/dlssnr) ---
        ini.SetValue("DlssNr", "Dx11SceneStage",
                     GetBoolValue(Instance()->DlssNrDx11SceneStage.value_for_config()).c_str());
        ini.SetValue("DlssNr", "Enabled", GetBoolValue(Instance()->DlssNrEnabled.value_for_config()).c_str());
        ini.SetValue("DlssNr", "SessionGuard", GetBoolValue(Instance()->DlssNrSessionGuard.value_for_config()).c_str());
        ini.SetValue("DlssNr", "YieldToAddons",
                     GetBoolValue(Instance()->DlssNrYieldToAddons.value_for_config()).c_str());
        ini.SetValue("DlssNr", "GameProfiles", GetBoolValue(Instance()->DlssNrGameProfiles.value_for_config()).c_str());
        ini.SetValue("DlssNr", "ShowAllSettings",
                     GetBoolValue(Instance()->DlssNrShowAllSettings.value_for_config()).c_str());
        ini.SetValue("DlssNr", "Dred", GetBoolValue(Instance()->DlssNrDred.value_for_config()).c_str());
        ini.SetValue("DlssNr", "ApplyAfterRR", GetBoolValue(Instance()->DlssNrApplyAfterRR.value_for_config()).c_str());
        ini.SetValue("DlssNr", "RRPasses", GetIntValue(Instance()->DlssNrRRPasses.value_for_config()).c_str());
        ini.SetValue("DlssNr", "RRWorkingScale",
                     GetFloatValue(Instance()->DlssNrRRWorkingScale.value_for_config()).c_str());
        ini.SetValue("DlssNr", "PauseWithoutFrameGen",
                     GetBoolValue(Instance()->DlssNrPauseWithoutFrameGen.value_for_config()).c_str());
        ini.SetValue("DlssNr", "ReleaseWhenOff",
                     GetBoolValue(Instance()->DlssNrReleaseWhenOff.value_for_config()).c_str());
        {
            auto toggle = Instance()->DlssNrToggleKey.value_for_config();
            ini.SetValue("DlssNr", "ToggleKey", GetIntValue(toggle, toggle > 0).c_str());
        }
        ini.SetValue("DlssNr", "HookMethod", GetIntValue(Instance()->DlssNrHookMethod.value_for_config()).c_str());
        ini.SetValue("DlssNr", "RequireDlss", GetBoolValue(Instance()->DlssNrRequireDlss.value_for_config()).c_str());
        ini.SetValue("DlssNr", "PresentGuideGrowth",
                     GetBoolValue(Instance()->DlssNrPresentGuideGrowth.value_for_config()).c_str());
        ini.SetValue("DlssNr", "PresentSlGuides",
                     GetBoolValue(Instance()->DlssNrPresentSlGuides.value_for_config()).c_str());
        ini.SetValue("DlssNr", "PresentDepth", Instance()->DlssNrPresentDepth.value_for_config_or("auto").c_str());
        ini.SetValue("DlssNr", "ZeroGuideReset",
                     GetBoolValue(Instance()->DlssNrZeroGuideReset.value_for_config()).c_str());
        ini.SetValue("DlssNr", "SynthMotion", GetBoolValue(Instance()->DlssNrSynthMotion.value_for_config()).c_str());
        ini.SetValue("DlssNr", "UiProtection", GetBoolValue(Instance()->DlssNrUiProtection.value_for_config()).c_str());
        ini.SetValue("DlssNr", "MaskInspection", Instance()->DlssNrMaskInspection.value_for_config_or("auto").c_str());
        ini.SetValue("DlssNr", "MatchGuides", GetBoolValue(Instance()->DlssNrMatchGuides.value_for_config()).c_str());
        ini.SetValue("DlssNr", "RenderMotionScale",
                     GetBoolValue(Instance()->DlssNrRenderMotionScale.value_for_config()).c_str());
        ini.SetValue("DlssNr", "SynthMotionSource",
                     Instance()->DlssNrSynthMotionSource.value_for_config_or("auto").c_str());
        ini.SetValue("DlssNr", "ModelFile", Instance()->DlssNrModelFile.value_for_config_or("auto").c_str());
        ini.SetValue("DlssNr", "PresentSync", GetBoolValue(Instance()->DlssNrPresentSync.value_for_config()).c_str());
        ini.SetValue("DlssNr", "HdrPresent", GetBoolValue(Instance()->DlssNrHdrPresent.value_for_config()).c_str());
        ini.SetValue("DlssNr", "TransferStrength",
                     GetFloatValue(Instance()->DlssNrTransferStrength.value_for_config()).c_str());
        ini.SetValue("DlssNr", "ColourStrength",
                     GetFloatValue(Instance()->DlssNrColourStrength.value_for_config()).c_str());
        ini.SetValue("DlssNr", "MaxRatio", GetFloatValue(Instance()->DlssNrMaxRatio.value_for_config()).c_str());
        ini.SetValue("DlssNr", "MinRatio", GetFloatValue(Instance()->DlssNrMinRatio.value_for_config()).c_str());
        ini.SetValue("DlssNr", "HighlightRecovery",
                     GetBoolValue(Instance()->DlssNrHighlightRecovery.value_for_config()).c_str());
        ini.SetValue("DlssNr", "ResidualLimit",
                     GetFloatValue(Instance()->DlssNrResidualLimit.value_for_config()).c_str());
        ini.SetValue("DlssNr", "Transfer", GetIntValue(Instance()->DlssNrTransfer.value_for_config()).c_str());

        ini.SetValue("DlssNr", "ProbeD3D11", GetBoolValue(Instance()->DlssNrProbeD3D11.value_for_config()).c_str());
        ini.SetValue("DlssNr", "WhitePointFromExposure",
                     GetBoolValue(Instance()->DlssNrWhitePointFromExposure.value_for_config()).c_str());
        ini.SetValue("DlssNr", "DebugView", GetIntValue(Instance()->DlssNrDebugView.value_for_config()).c_str());
        ini.SetValue("DlssNr", "Compare", GetIntValue(Instance()->DlssNrCompare.value_for_config()).c_str());
        ini.SetValue("DlssNr", "CompareSplit",
                     GetFloatValue(Instance()->DlssNrCompareSplit.value_for_config()).c_str());
        ini.SetValue("DlssNr", "CompareZoom", GetFloatValue(Instance()->DlssNrCompareZoom.value_for_config()).c_str());
        ini.SetValue("DlssNr", "CompareSwap", GetBoolValue(Instance()->DlssNrCompareSwap.value_for_config()).c_str());
        ini.SetValue("DlssNr", "CompareTags", GetBoolValue(Instance()->DlssNrCompareTags.value_for_config()).c_str());
        ini.SetValue("DlssNr", "TagScale", GetFloatValue(Instance()->DlssNrTagScale.value_for_config()).c_str());
        ini.SetValue("DlssNr", "WorkingScale",
                     GetFloatValue(Instance()->DlssNrWorkingScale.value_for_config()).c_str());
        ini.SetValue("DlssNr", "PeripheryCompression",
                     GetBoolValue(Instance()->DlssNrPeripheryCompression.value_for_config()).c_str());
        ini.SetValue("DlssNr", "PeripheryCenter",
                     GetIntValue(Instance()->DlssNrPeripheryCenter.value_for_config()).c_str());
        ini.SetValue("DlssNr", "PeripheryWork",
                     GetIntValue(Instance()->DlssNrPeripheryWork.value_for_config()).c_str());
        ini.SetValue("DlssNr", "ScalingDownscaler", GetIntValue(Instance()->DlssNrScalingDownscaler).c_str());

        ini.SetValue("DlssNr", "Stage", GetIntValue(Instance()->DlssNrStage.value_for_config()).c_str());
        ini.SetValue("DlssNr", "VulkanPresentHost",
                     GetBoolValue(Instance()->DlssNrVulkanPresentHost.value_for_config()).c_str());
        ini.SetValue("DlssNr", "VulkanPresentTrace",
                     GetBoolValue(Instance()->DlssNrVulkanPresentTrace.value_for_config()).c_str());
        ini.SetValue("DlssNr", "VulkanPresentFgTransport",
                     GetBoolValue(Instance()->DlssNrVulkanPresentFgTransport.value_for_config()).c_str());

        // These were read every launch but never written, so nothing set through the menu survived a
        // restart -- the white-point source, both trims, the anchor, the pass count and the rest all
        // reset to default on the next run.
        ini.SetValue("DlssNr", "WhitePointSource",
                     GetIntValue(Instance()->DlssNrWhitePointSource.value_for_config()).c_str());
        ini.SetValue("DlssNr", "WhitePointTrim",
                     GetFloatValue(Instance()->DlssNrWhitePointTrim.value_for_config()).c_str());
        ini.SetValue("DlssNr", "ScanTrim", GetFloatValue(Instance()->DlssNrScanTrim.value_for_config()).c_str());
        ini.SetValue("DlssNr", "ScanAnchorValue",
                     GetFloatValue(Instance()->DlssNrScanAnchorValue.value_for_config()).c_str());
        ini.SetValue("DlssNr", "ScanAnchorWhitePoint",
                     GetFloatValue(Instance()->DlssNrScanAnchorWhitePoint.value_for_config()).c_str());
        ini.SetValue("DlssNr", "ScanAnchors", Instance()->DlssNrScanAnchors.value_for_config_or("").c_str());
        ini.SetValue("DlssNr", "ScanInverted", GetBoolValue(Instance()->DlssNrScanInverted.value_for_config()).c_str());
        ini.SetValue("DlssNr", "ScanMatch", GetBoolValue(Instance()->DlssNrScanMatch.value_for_config()).c_str());
        ini.SetValue("DlssNr", "ScanMeter", GetBoolValue(Instance()->DlssNrScanMeter.value_for_config()).c_str());
        ini.SetValue("DlssNr", "UseProxy", GetBoolValue(Instance()->DlssNrUseProxy.value_for_config()).c_str());
        ini.SetValue("DlssNr", "ModelLoader",
                     Instance()
                         ->DlssNrModelLoader.value_for_config()
                         .transform(EnumToCode<NrModelLoader>)
                         .value_or("auto")
                         .c_str());
        ini.SetValue("DlssNr", "ProxyProbe", GetBoolValue(Instance()->DlssNrProxyProbe.value_for_config()).c_str());
        // ScanExposure is a developer override with no menu control; persist it so a set ini keeps it.
        ini.SetValue("DlssNr", "ScanExposure", GetBoolValue(Instance()->DlssNrScanExposure.value_for_config()).c_str());
        ini.SetValue("DlssNr", "WhitePointScale",
                     GetFloatValue(Instance()->DlssNrWhitePointScale.value_for_config()).c_str());
        ini.SetValue("DlssNr", "KernelProfile",
                     GetBoolValue(Instance()->DlssNrKernelProfile.value_for_config()).c_str());
        {
            auto* config = Instance();
            const std::lock_guard lock(config->_dlssNrPassSettingsMutex);
            ini.SetValue("DlssNr", "GpuTiming", GetBoolValue(config->DlssNrGpuTiming.value_for_config()).c_str());
            ini.SetValue("DlssNr", "GpuTimingInterval",
                         GetIntValue(config->DlssNrGpuTimingInterval.value_for_config().transform(
                                         [](uint32_t interval) { return std::clamp(interval, 1u, 10000u); }))
                             .c_str());
            ini.SetValue("DlssNr", "Passes",
                         GetIntValue(config->DlssNrPasses.value_for_config().transform(
                                         [](uint32_t count) { return DlssNr::PassConfig::BoundCount(count); }))
                             .c_str());
            ini.SetValue("DlssNr", "IndividualPassSettings",
                         GetBoolValue(config->DlssNrIndividualPassSettings.value_for_config()).c_str());
            ini.SetValue("DlssNr", "PassClamp", GetBoolValue(config->DlssNrPassClamp.value_for_config()).c_str());
            ini.SetValue("DlssNr", "PassFeedback",
                         GetFloatValue(config->DlssNrPassFeedback.value_for_config()).c_str());
            ini.SetValue("DlssNr", "ReapplyGain", GetFloatValue(config->DlssNrReapplyGain.value_for_config()).c_str());
            ini.SetValue("DlssNr", "DejitterMotionVectors",
                         GetBoolValue(config->DlssNrDejitterMotionVectors.value_for_config()).c_str());
            ini.SetValue("DlssNr", "PostExposure",
                         GetFloatValue(config->DlssNrPostExposure.value_for_config()).c_str());
            ini.SetValue("DlssNr", "PostBrightness",
                         GetFloatValue(config->DlssNrPostBrightness.value_for_config()).c_str());
            ini.SetValue("DlssNr", "PostGamma", GetFloatValue(config->DlssNrPostGamma.value_for_config()).c_str());
            ini.SetValue("DlssNr", "PostBlacks", GetFloatValue(config->DlssNrPostBlacks.value_for_config()).c_str());
            ini.SetValue("DlssNr", "PostWhites", GetFloatValue(config->DlssNrPostWhites.value_for_config()).c_str());
            ini.SetValue("DlssNr", "PostContrast",
                         GetFloatValue(config->DlssNrPostContrast.value_for_config()).c_str());
            ini.SetValue("DlssNr", "PostTemperature",
                         GetFloatValue(config->DlssNrPostTemperature.value_for_config()).c_str());
            ini.SetValue("DlssNr", "PostSaturation",
                         GetFloatValue(config->DlssNrPostSaturation.value_for_config()).c_str());
            ini.SetValue("DlssNr", "Preset", GetIntValue(Instance()->DlssNrPreset.value_for_config()).c_str());
            ini.SetValue("DlssNr", "Intensity", GetFloatValue(Instance()->DlssNrIntensity.value_for_config()).c_str());
            ini.SetValue("DlssNr", "Style", GetIntValue(Instance()->DlssNrStyle.value_for_config()).c_str());
            ini.SetValue("DlssNr", "LocalStructure",
                         GetFloatValue(Instance()->DlssNrLocalStructure.value_for_config()).c_str());
            ini.SetValue("DlssNr", "LocalTone", GetFloatValue(Instance()->DlssNrLocalTone.value_for_config()).c_str());
            ini.SetValue("DlssNr", "SkinStructure",
                         GetFloatValue(Instance()->DlssNrSkinStructure.value_for_config()).c_str());
            ini.SetValue("DlssNr", "AutoMask", GetBoolValue(Instance()->DlssNrAutoMask.value_for_config()).c_str());
            DlssNr::PassConfig::Save(ini, config->_dlssNrPassOverrides);
        }
        ini.SetValue("DlssNr", "ReversibleMode",
                     GetIntValue(Instance()->DlssNrReversibleMode.value_for_config()).c_str());
        ini.SetValue("DlssNr", "ApplyModel", GetBoolValue(Instance()->DlssNrApplyModel.value_for_config()).c_str());
        ini.SetValue("DlssNr", "HoldFrame", GetBoolValue(Instance()->DlssNrHoldFrame.value_for_config()).c_str());
        ini.SetValue("DlssNr", "StabilizerStrength",
                     GetFloatValue(Instance()->DlssNrStabilizerStrength.value_for_config()).c_str());
        ini.SetValue("DlssNr", "StabilizerTolerance",
                     GetFloatValue(Instance()->DlssNrStabilizerTolerance.value_for_config()).c_str());
        ini.SetValue("DlssNr", "Cadence", GetIntValue(Instance()->DlssNrCadence.value_for_config()).c_str());
        ini.SetValue("DlssNr", "CadenceWithFrameGen",
                     GetBoolValue(Instance()->DlssNrCadenceWithFrameGen.value_for_config()).c_str());
        ini.SetValue("DlssNr", "CadenceAdaptive",
                     GetBoolValue(Instance()->DlssNrCadenceAdaptive.value_for_config()).c_str());
        ini.SetValue("DlssNr", "CadenceSmoothing",
                     GetBoolValue(Instance()->DlssNrCadenceSmoothing.value_for_config()).c_str());
        ini.SetValue("DlssNr", "PulseMetric", GetBoolValue(Instance()->DlssNrPulseMetric.value_for_config()).c_str());
        ini.SetValue("DlssNr", "ExposureGovernor",
                     GetBoolValue(Instance()->DlssNrExposureGovernor.value_for_config()).c_str());
        ini.SetValue("DlssNr", "LightLimiter", GetIntValue(Instance()->DlssNrLightLimiter.value_for_config()).c_str());
        ini.SetValue("DlssNr", "DetailStability",
                     GetBoolValue(Instance()->DlssNrDetailStability.value_for_config()).c_str());
        ini.SetValue("DlssNr", "DetailStabilityBlend",
                     GetFloatValue(Instance()->DlssNrDetailStabilityBlend.value_for_config()).c_str());
        ini.SetValue("DlssNr", "DetailStabilityHold",
                     GetBoolValue(Instance()->DlssNrDetailStabilityHold.value_for_config()).c_str());
        ini.SetValue("DlssNr", "SkipStandDown",
                     GetBoolValue(Instance()->DlssNrSkipStandDown.value_for_config()).c_str());
        ini.SetValue("DlssNr", "LeanBarriers", GetBoolValue(Instance()->DlssNrLeanBarriers.value_for_config()).c_str());
        ini.SetValue("DLSS", "RenderPresetOverride",
                     GetBoolValue(Instance()->RenderPresetOverride.value_for_config()).c_str());
        ini.SetValue("DLSS", "RenderPresetForAll",
                     GetIntValue(Instance()->RenderPresetForAll.value_for_config()).c_str());
        ini.SetValue("DLSS", "RenderPresetDLAA", GetIntValue(Instance()->RenderPresetDLAA.value_for_config()).c_str());
        ini.SetValue("DLSS", "RenderPresetUltraQuality",
                     GetIntValue(Instance()->RenderPresetUltraQuality.value_for_config()).c_str());
        ini.SetValue("DLSS", "RenderPresetQuality",
                     GetIntValue(Instance()->RenderPresetQuality.value_for_config()).c_str());
        ini.SetValue("DLSS", "RenderPresetBalanced",
                     GetIntValue(Instance()->RenderPresetBalanced.value_for_config()).c_str());
        ini.SetValue("DLSS", "RenderPresetPerformance",
                     GetIntValue(Instance()->RenderPresetPerformance.value_for_config()).c_str());
        ini.SetValue("DLSS", "RenderPresetUltraPerformance",
                     GetIntValue(Instance()->RenderPresetUltraPerformance.value_for_config()).c_str());
        ini.SetValue("DLSS", "UseGenericAppIdWithDlss",
                     GetBoolValue(Instance()->UseGenericAppIdWithDlss.value_for_config()).c_str());
    }

    // DLSSD
    {
        ini.SetValue("DLSSD", "Sm86Passthrough",
                     GetBoolValue(Instance()->DLSSDSm86Passthrough.value_for_config()).c_str());
        ini.SetValue("DLSSD", "RenderPresetOverride",
                     GetBoolValue(Instance()->DLSSDRenderPresetOverride.value_for_config()).c_str());
        ini.SetValue("DLSSD", "RenderPresetForAll",
                     GetIntValue(Instance()->DLSSDRenderPresetForAll.value_for_config()).c_str());
        ini.SetValue("DLSSD", "RenderPresetDLAA",
                     GetIntValue(Instance()->DLSSDRenderPresetDLAA.value_for_config()).c_str());
        ini.SetValue("DLSSD", "RenderPresetUltraQuality",
                     GetIntValue(Instance()->DLSSDRenderPresetUltraQuality.value_for_config()).c_str());
        ini.SetValue("DLSSD", "RenderPresetQuality",
                     GetIntValue(Instance()->DLSSDRenderPresetQuality.value_for_config()).c_str());
        ini.SetValue("DLSSD", "RenderPresetBalanced",
                     GetIntValue(Instance()->DLSSDRenderPresetBalanced.value_for_config()).c_str());
        ini.SetValue("DLSSD", "RenderPresetPerformance",
                     GetIntValue(Instance()->DLSSDRenderPresetPerformance.value_for_config()).c_str());
        ini.SetValue("DLSSD", "RenderPresetUltraPerformance",
                     GetIntValue(Instance()->DLSSDRenderPresetUltraPerformance.value_for_config()).c_str());
    }

    // NvngxFG
    {
        ini.SetValue("NvngxFG", "MakeDepthCopy",
                     GetBoolValue(Instance()->NvngxFGMakeDepthCopy.value_for_config()).c_str());
        ini.SetValue("NvngxFG", "DispatchFlags",
                     GetIntValue(Instance()->NvngxFGDispatchFlags.value_for_config(), true).c_str());
        ini.SetValue("NvngxFG", "ShowDebug", GetBoolValue(Instance()->NvngxFGShowDebug.value_for_config()).c_str());
        ini.SetValue("NvngxFG", "UpgradeSwapchain",
                     GetBoolValue(Instance()->NvngxFGUpgradeSwapchain.value_for_config()).c_str());
    }

    // --- LSFG study (retoque/lsfg) --- removable as one block
    {
        ini.SetValue("LSFG", "Enabled", GetBoolValue(Instance()->LsfgEnabled.value_for_config()).c_str());
        ini.SetValue("LSFG", "Model", GetIntValue(Instance()->LsfgModel.value_for_config()).c_str());
        ini.SetValue("LSFG", "FlowScale", GetFloatValue(Instance()->LsfgFlowScale.value_for_config()).c_str());
        ini.SetValue("LSFG", "PerformanceMode",
                     GetBoolValue(Instance()->LsfgPerformanceMode.value_for_config()).c_str());
        ini.SetValue("LSFG", "ShaderDir",
                     wstring_to_string(Instance()->LsfgShaderDir.value_for_config_or(L"auto")).c_str());
        ini.SetValue("LSFG", "DllPath",
                     wstring_to_string(Instance()->LsfgDllPath.value_for_config_or(L"auto")).c_str());
        ini.SetValue("LSFG", "Multiplier", GetIntValue(Instance()->LsfgMultiplier.value_for_config()).c_str());
    }

    // Sharpness
    {
        std::string shader = SharpnessShader.value_for_config()
                                 .transform(EnumToCode<SharpenShader>) // Turn enum into string
                                 .value_or("auto");

        ini.SetValue("Sharpness", "Shader", shader.c_str());

        ini.SetValue("Sharpness", "OverrideSharpness",
                     GetBoolValue(Instance()->OverrideSharpness.value_for_config()).c_str());
        ini.SetValue("Sharpness", "Sharpness", GetFloatValue(Instance()->Sharpness.value_for_config()).c_str());
    }

    // CAS
    {
        ini.SetValue("CAS", "Enabled", GetBoolValue(Instance()->RcasEnabled.value_for_config()).c_str());

        ini.SetValue("CAS", "MotionSharpnessEnabled",
                     GetBoolValue(Instance()->MotionSharpnessEnabled.value_for_config()).c_str());
        ini.SetValue("CAS", "MotionSharpness", GetFloatValue(Instance()->MotionSharpness.value_for_config()).c_str());
        ini.SetValue("CAS", "MotionThreshold", GetFloatValue(Instance()->MotionThreshold.value_for_config()).c_str());
        ini.SetValue("CAS", "MotionScaleLimit", GetFloatValue(Instance()->MotionScaleLimit.value_for_config()).c_str());

        ini.SetValue("CAS", "ContrastEnabled", GetBoolValue(Instance()->ContrastEnabled.value_for_config()).c_str());
        ini.SetValue("CAS", "Contrast", GetFloatValue(Instance()->Contrast.value_for_config()).c_str());

        ini.SetValue("CAS", "DADepthScale", GetFloatValue(Instance()->DADepthScale.value_for_config()).c_str());
        ini.SetValue("CAS", "DADepthBias", GetFloatValue(Instance()->DADepthBias.value_for_config()).c_str());
        ini.SetValue("CAS", "DAClampOutput", GetBoolValue(Instance()->DAClampOutput.value_for_config()).c_str());

        ini.SetValue("CAS", "BabaModel", GetIntValue(Instance()->BabaNeuralModel.value_for_config()).c_str());
        ini.SetValue("CAS", "BabaEdgeResponse",
                     GetFloatValue(Instance()->BabaNeuralEdgeResponse.value_for_config()).c_str());
        ini.SetValue("CAS", "BabaDebugView", GetIntValue(Instance()->BabaNeuralDebugView.value_for_config()).c_str());
        ini.SetValue("CAS", "OptiSharpenModel", GetIntValue(Instance()->OptiSharpenModel.value_for_config()).c_str());
        ini.SetValue("CAS", "OptiSharpenDebugView",
                     GetIntValue(Instance()->OptiSharpenDebugView.value_for_config()).c_str());
        ini.SetValue("CAS", "OptiSharpenTexture",
                     GetFloatValue(Instance()->OptiSharpenTexture.value_for_config()).c_str());

#ifdef OPTI_LIMITER_TEST
        ini.SetValue("CAS", "LimiterPreset", GetIntValue(Instance()->LimiterPreset.value_for_config()).c_str());
        ini.SetValue("CAS", "LimiterShowPreset",
                     GetBoolValue(Instance()->LimiterShowPreset.value_for_config()).c_str());

        for (int i = 0; i < 3; i++)
        {
            ini.SetValue("CAS", LimiterSharpnessKeys[i],
                         GetFloatValue(Instance()->LimiterSharpness[i].value_for_config()).c_str());
        }
#endif

        ini.SetValue("CAS", "SharpenerDebug",
                     GetBoolValue(Instance()->MotionSharpnessDebug.value_for_config()).c_str());
    }

    // Magnifier
    {
        ini.SetValue("Magnifier", "Enabled", GetBoolValue(Instance()->MagnifierEnabled.value_for_config()).c_str());

        ini.SetValue("Magnifier", "Size", GetFloatValue(Instance()->MagnifierSize.value_for_config()).c_str());
        ini.SetValue("Magnifier", "ZoomFactor",
                     GetIntValue(Instance()->MagnifierZoomFactor.value_for_config()).c_str());

        ini.SetValue("Magnifier", "BorderSize",
                     GetFloatValue(Instance()->MagnifierBorderSize.value_for_config()).c_str());
        ini.SetValue("Magnifier", "CursorOffsetX",
                     GetFloatValue(Instance()->MagnifierCursorOffsetX.value_for_config()).c_str());
        ini.SetValue("Magnifier", "CursorOffsetY",
                     GetFloatValue(Instance()->MagnifierCursorOffsetY.value_for_config()).c_str());

        ini.SetValue("Magnifier", "StaticPosX",
                     GetFloatValue(Instance()->MagnifierStaticPosX.value_for_config()).c_str());
        ini.SetValue("Magnifier", "StaticPosY",
                     GetFloatValue(Instance()->MagnifierStaticPosY.value_for_config()).c_str());
    }

    // Menu
    {
        ini.SetValue("Menu", "Scale", GetFloatValue(Instance()->MenuScale).c_str());
        ini.SetValue("Menu", "Height", GetFloatValue(Instance()->MenuHeight).c_str());
        ini.SetValue("Menu", "OverlayMenu", GetBoolValue(Instance()->OverlayMenu.value_for_config()).c_str());

        auto setting = Instance()->ShortcutKey.value_for_config();
        ini.SetValue("Menu", "ShortcutKey",
                     GetIntValue(Instance()->ShortcutKey.value_for_config(), setting > 0).c_str());

        ini.SetValue("Menu", "ExtendedLimits", GetBoolValue(Instance()->ExtendedLimits.value_for_config()).c_str());
        ini.SetValue("Menu", "ShowFps", GetBoolValue(Instance()->ShowFps.value_for_config()).c_str());
        ini.SetValue("Menu", "UseHQFont", GetBoolValue(Instance()->UseHQFont.value_for_config()).c_str());
        ini.SetValue("Menu", "DisableSplash", GetBoolValue(Instance()->DisableSplash.value_for_config()).c_str());

        setting = Instance()->FGShortcutKey.value_for_config();
        ini.SetValue("Menu", "FGShortcutKey",
                     GetIntValue(Instance()->FGShortcutKey.value_for_config(), setting > 0).c_str());

        setting = Instance()->FpsShortcutKey.value_for_config();
        ini.SetValue("Menu", "FpsShortcutKey",
                     GetIntValue(Instance()->FpsShortcutKey.value_for_config(), setting > 0).c_str());

        setting = Instance()->FpsCycleShortcutKey.value_for_config();
        ini.SetValue("Menu", "FpsCycleShortcutKey",
                     GetIntValue(Instance()->FpsCycleShortcutKey.value_for_config(), setting > 0).c_str());

        WriteOverlaySettings();

        ini.SetValue("Menu", "Rounding", GetFloatValue(Instance()->MenuRounding.value_for_config()).c_str());
        ini.SetValue("Menu", "FontSize", GetFloatValue(Instance()->FontSize.value_for_config()).c_str());
        ini.SetValue("Menu", "TTFFontPath",
                     wstring_to_string(Instance()->TTFFontPath.value_for_config_or(L"auto")).c_str());

        std::string theme = Theme.value_for_config().transform(EnumToCode<MenuTheme>).value_or("auto");
        ini.SetValue("Menu", "Theme", theme.c_str());

        ini.SetValue("Menu", "AccentColorR", GetFloatValue(Instance()->MenuAccentColorR.value_for_config()).c_str());
        ini.SetValue("Menu", "AccentColorG", GetFloatValue(Instance()->MenuAccentColorG.value_for_config()).c_str());
        ini.SetValue("Menu", "AccentColorB", GetFloatValue(Instance()->MenuAccentColorB.value_for_config()).c_str());
        ini.SetValue("Menu", "BGColorR", GetFloatValue(Instance()->MenuBGColorR.value_for_config()).c_str());
        ini.SetValue("Menu", "BGColorG", GetFloatValue(Instance()->MenuBGColorG.value_for_config()).c_str());
        ini.SetValue("Menu", "BGColorB", GetFloatValue(Instance()->MenuBGColorB.value_for_config()).c_str());
        ini.SetValue("Menu", "BGColorA", GetFloatValue(Instance()->MenuBGColorA.value_for_config()).c_str());
        ini.SetValue("Menu", "Blur", GetBoolValue(Instance()->MenuBlur.value_for_config()).c_str());
        ini.SetValue("Menu", "BlurStrength", GetFloatValue(Instance()->MenuBlurStrength.value_for_config()).c_str());
        ini.SetValue("Menu", "CustomTabEnabled", GetBoolValue(Instance()->CustomTabEnabled.value_for_config()).c_str());
        ini.SetValue("Menu", "CustomTabCards", Instance()->CustomTabCards.value_for_config_or("auto").c_str());
    }

    // Keyboard input fix (frame-dependent input sampling, e.g. Kingdom Come)
    {
        ini.SetValue("KcdInputFix", "Enabled", GetBoolValue(Instance()->KcdInputFixEnabled.value_for_config()).c_str());
        ini.SetValue("KcdInputFix", "Mode", GetIntValue(Instance()->KcdInputFixMode.value_for_config()).c_str());
        ini.SetValue("KcdInputFix", "PollHz", GetIntValue(Instance()->KcdInputFixPollHz.value_for_config()).c_str());
        ini.SetValue("KcdInputFix", "DebounceMs",
                     GetIntValue(Instance()->KcdInputFixDebounceMs.value_for_config()).c_str());
        ini.SetValue("KcdInputFix", "HoldMs", GetIntValue(Instance()->KcdInputFixHoldMs.value_for_config()).c_str());
        ini.SetValue("KcdInputFix", "MaxPendingAgeMs",
                     GetIntValue(Instance()->KcdInputFixMaxPendingAgeMs.value_for_config()).c_str());
        ini.SetValue("KcdInputFix", "MaxPending",
                     GetIntValue(Instance()->KcdInputFixMaxPending.value_for_config()).c_str());
    }

    // Hooks
    {
        ini.SetValue("Hooks", "HookOriginalNvngxOnly",
                     GetBoolValue(Instance()->HookOriginalNvngxOnly.value_for_config()).c_str());
        ini.SetValue("Hooks", "EarlyHooking", GetBoolValue(Instance()->EarlyHooking.value_for_config()).c_str());
        ini.SetValue("Hooks", "UseNtdllHooks", GetBoolValue(Instance()->UseNtdllHooks.value_for_config()).c_str());
    }

    // InitFlags
    {
        ini.SetValue("InitFlags", "AutoExposure", GetBoolValue(Instance()->AutoExposure.value_for_config()).c_str());
        ini.SetValue("InitFlags", "HDR", GetBoolValue(Instance()->HDR.value_for_config()).c_str());
        ini.SetValue("InitFlags", "DepthInverted", GetBoolValue(Instance()->DepthInverted.value_for_config()).c_str());
        ini.SetValue("InitFlags", "JitterCancellation",
                     GetBoolValue(Instance()->JitterCancellation.value_for_config()).c_str());
        ini.SetValue("InitFlags", "DisplayResolution",
                     GetBoolValue(Instance()->DisplayResolution.value_for_config()).c_str());
        ini.SetValue("InitFlags", "DynamicResolution",
                     GetBoolValue(Instance()->DynamicResolution.value_for_config()).c_str());
        ini.SetValue("InitFlags", "DisableReactiveMask",
                     GetBoolValue(Instance()->DisableReactiveMask.value_for_config()).c_str());
    }

    // Upscale Ratio Override
    {
        ini.SetValue("UpscaleRatio", "UpscaleRatioOverrideEnabled",
                     GetBoolValue(Instance()->UpscaleRatioOverrideEnabled.value_for_config()).c_str());
        ini.SetValue("UpscaleRatio", "UpscaleRatioOverrideValue",
                     GetFloatValue(Instance()->UpscaleRatioOverrideValue.value_for_config()).c_str());
    }

    // Quality Overrides
    {
        ini.SetValue("QualityOverrides", "QualityRatioOverrideEnabled",
                     GetBoolValue(Instance()->QualityRatioOverrideEnabled.value_for_config()).c_str());
        ini.SetValue("QualityOverrides", "QualityRatioDLAA",
                     GetFloatValue(Instance()->QualityRatio_DLAA.value_for_config()).c_str());
        ini.SetValue("QualityOverrides", "QualityRatioUltraQuality",
                     GetFloatValue(Instance()->QualityRatio_UltraQuality.value_for_config()).c_str());
        ini.SetValue("QualityOverrides", "QualityRatioQuality",
                     GetFloatValue(Instance()->QualityRatio_Quality.value_for_config()).c_str());
        ini.SetValue("QualityOverrides", "QualityRatioBalanced",
                     GetFloatValue(Instance()->QualityRatio_Balanced.value_for_config()).c_str());
        ini.SetValue("QualityOverrides", "QualityRatioPerformance",
                     GetFloatValue(Instance()->QualityRatio_Performance.value_for_config()).c_str());
        ini.SetValue("QualityOverrides", "QualityRatioUltraPerformance",
                     GetFloatValue(Instance()->QualityRatio_UltraPerformance.value_for_config()).c_str());
    }

    // Anisotropy
    {
        ini.SetValue("Anisotropy", "AnisotropyOverride",
                     GetIntValue(Instance()->AnisotropyOverride.value_for_config()).c_str());
        ini.SetValue("Anisotropy", "ModifyComparison",
                     GetBoolValue(Instance()->AnisotropyModifyComp.value_for_config()).c_str());
        ini.SetValue("Anisotropy", "ModifyMinMax",
                     GetBoolValue(Instance()->AnisotropyModifyMinMax.value_for_config()).c_str());
        ini.SetValue("Anisotropy", "SkipPointFilter",
                     GetBoolValue(Instance()->AnisotropySkipPointFilter.value_for_config()).c_str());
    }

    // Mipmap
    {
        ini.SetValue("Mipmap", "MipmapBiasOverride",
                     GetFloatValue(Instance()->MipmapBiasOverride.value_for_config()).c_str());
        ini.SetValue("Mipmap", "MipmapBiasOverrideAll",
                     GetBoolValue(Instance()->MipmapBiasOverrideAll.value_for_config()).c_str());
        ini.SetValue("Mipmap", "MipmapBiasFixedOverride",
                     GetBoolValue(Instance()->MipmapBiasFixedOverride.value_for_config()).c_str());
        ini.SetValue("Mipmap", "MipmapBiasScaleOverride",
                     GetBoolValue(Instance()->MipmapBiasScaleOverride.value_for_config()).c_str());
    }

    // Process Filter
    {
        ini.SetValue("ProcessFilter", "TargetProcessName",
                     wstring_to_string(Instance()->TargetProcess.value_for_config_or(L"auto")).c_str());
        ini.SetValue("ProcessFilter", "ProcessExclusionList",
                     wstring_to_string(Instance()->ProcessExclusionList.value_for_config_or(L"auto")).c_str());
    }

    // Hotfixes
    {
        ini.SetValue("Hotfix", "CreateD3D12DeviceForLuma",
                     GetBoolValue(Instance()->CreateD3D12DeviceForLuma.value_for_config()).c_str());
        ini.SetValue("Hotfix", "CheckForUpdate", GetBoolValue(Instance()->CheckForUpdate.value_for_config()).c_str());
        ini.SetValue("Hotfix", "SimulateWaitableObject",
                     GetBoolValue(Instance()->SimulateWaitableObject.value_for_config()).c_str());
        ini.SetValue("Hotfix", "DisableOverlays", GetBoolValue(Instance()->DisableOverlays.value_for_config()).c_str());

        ini.SetValue("Hotfix", "RoundInternalResolution",
                     GetIntValue(Instance()->RoundInternalResolution.value_for_config()).c_str());

        ini.SetValue("Hotfix", "RestoreComputeSignature",
                     GetBoolValue(Instance()->RestoreComputeSignature.value_for_config()).c_str());
        ini.SetValue("Hotfix", "RestoreGraphicSignature",
                     GetBoolValue(Instance()->RestoreGraphicSignature.value_for_config()).c_str());
        ini.SetValue("Hotfix", "ExtendedStateRestore",
                     GetBoolValue(Instance()->ExtendedStateRestore.value_for_config()).c_str());
        ini.SetValue("Hotfix", "SkipFirstFrames", GetIntValue(Instance()->SkipFirstFrames.value_for_config()).c_str());

        ini.SetValue("Hotfix", "UsePrecompiledShaders",
                     GetBoolValue(Instance()->UsePrecompiledShaders.value_for_config()).c_str());
        ini.SetValue("Hotfix", "PreferDedicatedGpu",
                     GetBoolValue(Instance()->PreferDedicatedGpu.value_for_config()).c_str());
        ini.SetValue("Hotfix", "PreferFirstDedicatedGpu",
                     GetBoolValue(Instance()->PreferFirstDedicatedGpu.value_for_config()).c_str());

        ini.SetValue("Hotfix", "ColorResourceBarrier",
                     GetIntValue(Instance()->ColorResourceBarrier.value_for_config()).c_str());
        ini.SetValue("Hotfix", "MotionVectorResourceBarrier",
                     GetIntValue(Instance()->MVResourceBarrier.value_for_config()).c_str());
        ini.SetValue("Hotfix", "DepthResourceBarrier",
                     GetIntValue(Instance()->DepthResourceBarrier.value_for_config()).c_str());
        ini.SetValue("Hotfix", "ColorMaskResourceBarrier",
                     GetIntValue(Instance()->MaskResourceBarrier.value_for_config()).c_str());
        ini.SetValue("Hotfix", "ExposureResourceBarrier",
                     GetIntValue(Instance()->ExposureResourceBarrier.value_for_config()).c_str());
        ini.SetValue("Hotfix", "OutputResourceBarrier",
                     GetIntValue(Instance()->OutputResourceBarrier.value_for_config()).c_str());
    }

    // Dx11 with Dx12
    {
        ini.SetValue("Dx11withDx12", "DontUseNTShared",
                     GetBoolValue(Instance()->DontUseNTShared.value_for_config()).c_str());
    }

    // Logging
    {
        ini.SetValue("Log", "LogToFile", GetBoolValue(Instance()->LogToFile.value_for_config()).c_str());
        ini.SetValue("Log", "D3D12DRED", GetBoolValue(Instance()->LogD3D12Dred.value_for_config()).c_str());
        ini.SetValue("Log", "LogLevel", GetIntValue(Instance()->LogLevel.value_for_config()).c_str());
        ini.SetValue("Log", "LogToConsole", GetBoolValue(Instance()->LogToConsole.value_for_config()).c_str());
        ini.SetValue("Log", "LogToDebug", GetBoolValue(Instance()->LogToDebug.value_for_config()).c_str());
        ini.SetValue("Log", "LogToNGX", GetBoolValue(Instance()->LogToNGX.value_for_config()).c_str());
        ini.SetValue("Log", "OpenConsole", GetBoolValue(Instance()->OpenConsole.value_for_config()).c_str());
        ini.SetValue("Log", "SingleFile", GetBoolValue(Instance()->LogSingleFile.value_for_config()).c_str());
        ini.SetValue("Log", "LogFileName",
                     wstring_to_string(Instance()->LogFileName.value_for_config_or(L"auto")).c_str());
        ini.SetValue("Log", "LogAsync", GetBoolValue(Instance()->LogAsync.value_for_config()).c_str());
        ini.SetValue("Log", "LogAsyncThreads", GetIntValue(Instance()->LogAsyncThreads.value_for_config()).c_str());
        ini.SetValue("Log", "CreateDumps", GetBoolValue(Instance()->CreateDumps.value_for_config()).c_str());
    }

    // NvApi
    {
        ini.SetValue("NvApi", "DisableFlipMetering",
                     GetBoolValue(Instance()->DisableFlipMetering.value_for_config()).c_str());
        ini.SetValue("NvApi", "DisableOTA", GetBoolValue(Instance()->DisableOTA.value_for_config()).c_str());
    }

    // DRS
    {
        ini.SetValue("DRS", "DrsMinOverrideEnabled",
                     GetBoolValue(Instance()->DrsMinOverrideEnabled.value_for_config()).c_str());
        ini.SetValue("DRS", "DrsMaxOverrideEnabled",
                     GetBoolValue(Instance()->DrsMaxOverrideEnabled.value_for_config()).c_str());
    }

    // Spoofing
    {
        ini.SetValue("Spoofing", "Dxgi", GetBoolValue(Instance()->DxgiSpoofing.value_for_config()).c_str());
        ini.SetValue("Spoofing", "DxgiFactoryWrapping",
                     GetBoolValue(Instance()->DxgiFactoryWrapping.value_for_config()).c_str());
        ini.SetValue("Spoofing", "Vulkan", GetBoolValue(Instance()->VulkanSpoofing.value_for_config()).c_str());
        ini.SetValue("Spoofing", "VulkanExtensionSpoofing",
                     GetBoolValue(Instance()->VulkanExtensionSpoofing.value_for_config()).c_str());
        ini.SetValue("Spoofing", "VulkanVRAM", GetIntValue(Instance()->VulkanVRAM.value_for_config()).c_str());
        ini.SetValue("Spoofing", "DxgiVRAM", GetIntValue(Instance()->DxgiVRAM.value_for_config()).c_str());
        ini.SetValue("Spoofing", "SpoofedGPUName",
                     wstring_to_string(Instance()->SpoofedGPUName.value_for_config_or(L"auto")).c_str());
        ini.SetValue("Spoofing", "StreamlineSpoofing",
                     GetBoolValue(Instance()->StreamlineSpoofing.value_for_config()).c_str());
        ini.SetValue("Spoofing", "SpoofHAGS", GetBoolValue(Instance()->SpoofHAGS.value_for_config()).c_str());
        ini.SetValue("Spoofing", "D3DFeatureLevel",
                     GetBoolValue(Instance()->SpoofFeatureLevel.value_for_config()).c_str());
        ini.SetValue("Spoofing", "UEIntelAtomics",
                     GetBoolValue(Instance()->UESpoofIntelAtomics64.value_for_config()).c_str());
        ini.SetValue("Spoofing", "SpoofedVendorId",
                     GetIntValue(Instance()->SpoofedVendorId.value_for_config(), true).c_str());
        ini.SetValue("Spoofing", "SpoofedDeviceId",
                     GetIntValue(Instance()->SpoofedDeviceId.value_for_config(), true).c_str());
        ini.SetValue("Spoofing", "TargetVendorId",
                     GetIntValue(Instance()->TargetVendorId.value_for_config(), true).c_str());
        ini.SetValue("Spoofing", "TargetDeviceId",
                     GetIntValue(Instance()->TargetDeviceId.value_for_config(), true).c_str());
        ini.SetValue("Spoofing", "Registry", GetBoolValue(Instance()->SpoofRegistry.value_for_config()).c_str());
        ini.SetValue("Spoofing", "RegistryDriver",
                     wstring_to_string(Instance()->SpoofedDriver.value_for_config_or(L"auto")).c_str());
        ini.SetValue("Spoofing", "User32", GetBoolValue(Instance()->SpoofUser32.value_for_config()).c_str());
    }

    // Plugins
    {

        ini.SetValue("Plugins", "Path", wstring_to_string(Instance()->PluginPath.value_for_config_or(L"auto")).c_str());
        ini.SetValue("Plugins", "LoadSpecialK", GetBoolValue(Instance()->LoadSpecialK.value_for_config()).c_str());
        ini.SetValue("Plugins", "LoadReShade", GetBoolValue(Instance()->LoadReShade.value_for_config()).c_str());
        ini.SetValue("Plugins", "LoadAsiPlugins", GetBoolValue(Instance()->LoadAsiPlugins.value_for_config()).c_str());
        ini.SetValue("Plugins", "LateAsiPluginsDelay",
                     GetIntValue(Instance()->LateAsiPluginsDelay.value_for_config()).c_str());
    }

    // vulkan
    {
        ini.SetValue("Vulkan", "SkipHooks", GetBoolValue(Instance()->VulkanSkipHooks.value_for_config()).c_str());
    }

    // fakenvapi
    {
        ini.SetValue("fakenvapi", "UseFakenvapi", GetBoolValue(Instance()->UseFakenvapi.value_for_config()).c_str());
        ini.SetValue("fakenvapi", "LatencyFlex1Mode",
                     GetIntValue(Instance()->FN_LatencyFlex1Mode.value_for_config()).c_str());
        ini.SetValue("fakenvapi", "ForceReflex", GetIntValue(Instance()->FN_ForceReflex.value_for_config()).c_str());
        ini.SetValue("fakenvapi", "LowLatencyInput",
                     GetIntValue(Instance()->LowLatencyInput.value_for_config()).c_str());
        ini.SetValue("fakenvapi", "LowLatencyOutput",
                     GetIntValue(Instance()->LowLatencyOutput.value_for_config()).c_str());
        ini.SetValue("fakenvapi", "SleepBeforeInput",
                     GetBoolValue(Instance()->LowLatencySleepBeforeInput.value_for_config()).c_str());
    }

    // inputs
    {
        ini.SetValue("Inputs", "EnableDlssInputs",
                     GetBoolValue(Instance()->EnableDlssInputs.value_for_config()).c_str());
        ini.SetValue("Inputs", "EnableXeSSInputs",
                     GetBoolValue(Instance()->EnableXeSSInputs.value_for_config()).c_str());
        ini.SetValue("Inputs", "UseFsr2Inputs", GetBoolValue(Instance()->UseFsr2Inputs.value_for_config()).c_str());
        ini.SetValue("Inputs", "UseFsr2Dx11Inputs",
                     GetBoolValue(Instance()->UseFsr2Dx11Inputs.value_for_config()).c_str());
        ini.SetValue("Inputs", "UseFsr2VulkanInputs",
                     GetBoolValue(Instance()->UseFsr2VulkanInputs.value_for_config()).c_str());
        ini.SetValue("Inputs", "Fsr2Pattern", GetBoolValue(Instance()->Fsr2Pattern.value_for_config()).c_str());
        ini.SetValue("Inputs", "UseFsr3Inputs", GetBoolValue(Instance()->UseFsr3Inputs.value_for_config()).c_str());
        ini.SetValue("Inputs", "Fsr3Pattern", GetBoolValue(Instance()->Fsr3Pattern.value_for_config()).c_str());
        ini.SetValue("Inputs", "UseFfxInputs", GetBoolValue(Instance()->UseFfxInputs.value_for_config()).c_str());
        ini.SetValue("Inputs", "EnableHotSwapping",
                     GetBoolValue(Instance()->EnableHotSwapping.value_for_config()).c_str());

        ini.SetValue("Inputs", "EnableFsr2Inputs",
                     GetBoolValue(Instance()->EnableFsr2Inputs.value_for_config()).c_str());
        ini.SetValue("Inputs", "EnableFsr3Inputs",
                     GetBoolValue(Instance()->EnableFsr3Inputs.value_for_config()).c_str());
        ini.SetValue("Inputs", "EnableFfxInputs", GetBoolValue(Instance()->EnableFfxInputs.value_for_config()).c_str());
    }

    // V-Sync
    {
        ini.SetValue("V-Sync", "OverrideVsync", GetBoolValue(Instance()->OverrideVsync.value_for_config()).c_str());
        ini.SetValue("V-Sync", "ForceVsync", GetBoolValue(Instance()->ForceVsync.value_for_config()).c_str());
        ini.SetValue("V-Sync", "SyncInterval", GetIntValue(Instance()->VsyncInterval.value_for_config()).c_str());
        ini.SetValue("V-Sync", "VulkanPresentMode",
                     GetIntValue(Instance()->VulkanPresentMode.value_for_config()).c_str());
        ini.SetValue("V-Sync", "VsyncThroughVulkan",
                     GetBoolValue(Instance()->VsyncThroughVulkan.value_for_config()).c_str());

        if (Instance()->VsyncInterval.has_value())
        {
            if (Instance()->VsyncInterval.value() < 0 || Instance()->VsyncInterval.value() > 3)
                Instance()->VsyncInterval.reset();
        }
    }

    // Libraries
    {
        ini.SetValue("Libraries", "OptiDllPath",
                     wstring_to_string(Instance()->MainDllPath.value_for_config_or(L"auto")).c_str());

        ini.SetValue("Libraries", "NvngxPath",
                     wstring_to_string(Instance()->NvngxPath.value_for_config_or(L"auto")).c_str());
        ini.SetValue("Libraries", "NvngxFeaturePath",
                     wstring_to_string(Instance()->DLSSFeaturePath.value_for_config_or(L"auto")).c_str());
        ini.SetValue("Libraries", "NvngxDlssPath",
                     wstring_to_string(Instance()->NVNGX_DLSS_Library.value_for_config_or(L"auto")).c_str());
        ini.SetValue("Libraries", "NvapiPath",
                     wstring_to_string(Instance()->NvapiDllPath.value_for_config_or(L"auto")).c_str());

        ini.SetValue("Libraries", "FfxDx12Path",
                     wstring_to_string(Instance()->FfxDx12Path.value_for_config_or(L"auto")).c_str());
        ini.SetValue("Libraries", "FfxDx12SRPath",
                     wstring_to_string(Instance()->FfxDx12SRPath.value_for_config_or(L"auto")).c_str());
        ini.SetValue("Libraries", "FfxDx12FGPath",
                     wstring_to_string(Instance()->FfxDx12FGPath.value_for_config_or(L"auto")).c_str());
        ini.SetValue("Libraries", "FfxDx12RRPath",
                     wstring_to_string(Instance()->FfxDx12RRPath.value_for_config_or(L"auto")).c_str());
        ini.SetValue("Libraries", "FfxDx12RCPath",
                     wstring_to_string(Instance()->FfxDx12RCPath.value_for_config_or(L"auto")).c_str());
        ini.SetValue("Libraries", "FfxVkPath",
                     wstring_to_string(Instance()->FfxVkPath.value_for_config_or(L"auto")).c_str());
        ini.SetValue("Libraries", "FfxVkSRPath",
                     wstring_to_string(Instance()->FfxVkSRPath.value_for_config_or(L"auto")).c_str());
        ini.SetValue("Libraries", "FfxVkFGPath",
                     wstring_to_string(Instance()->FfxVkFGPath.value_for_config_or(L"auto")).c_str());

        ini.SetValue("Libraries", "XeSSPath",
                     wstring_to_string(Instance()->XeSSLibrary.value_for_config_or(L"auto")).c_str());
        ini.SetValue("Libraries", "XeFGPath",
                     wstring_to_string(Instance()->XeFGLibrary.value_for_config_or(L"auto")).c_str());
        ini.SetValue("Libraries", "XeLLPath",
                     wstring_to_string(Instance()->XeLLLibrary.value_for_config_or(L"auto")).c_str());
        ini.SetValue("Libraries", "XeSSDx11Path",
                     wstring_to_string(Instance()->XeSSDx11Library.value_for_config_or(L"auto")).c_str());
    }

    // Old configs, just delete them
    {
        ini.Delete("FSR", "Fsr4ForceEnableInt8");
        ini.Delete("FSR", "Fsr4ForceModel");
        ini.Delete("fakenvapi", "LatencyFlexMode");
        ini.Delete("Menu", "LightTheme");
        ini.Delete("Nukems", "MakeDepthCopy", true);
    }

    auto pathWStr = absoluteFileName.wstring();

    LOG_INFO("Trying to save ini to: {0}", wstring_to_string(pathWStr));

    return ini.SaveFile(absoluteFileName.wstring().c_str()) >= 0;
}

bool Config::SaveXeFG()
{
    std::lock_guard<std::recursive_mutex> lock(iniMutex);

    ini.SetValue("XeFG", "DepthInverted", GetBoolValue(Instance()->FGXeFGDepthInverted.value_for_config()).c_str());
    ini.SetValue("XeFG", "JitteredMV", GetBoolValue(Instance()->FGXeFGJitteredMV.value_for_config()).c_str());
    ini.SetValue("XeFG", "HighResMV", GetBoolValue(Instance()->FGXeFGHighResMV.value_for_config()).c_str());

    auto pathWStr = absoluteFileName.wstring();
    LOG_INFO("Trying to save ini to: {0}", wstring_to_string(pathWStr));

    return ini.SaveFile(absoluteFileName.wstring().c_str()) >= 0;
}

std::optional<std::string> Config::GetRawValue(const char* section, const char* key)
{
    std::lock_guard<std::recursive_mutex> lock(iniMutex);

    const char* value = ini.GetValue(section, key, nullptr);
    if (value == nullptr)
        return std::nullopt;

    return std::string(value);
}

void Config::SetRawValue(const char* section, const char* key, const char* value)
{
    std::lock_guard<std::recursive_mutex> lock(iniMutex);
    ini.SetValue(section, key, value);
}

void Config::DeleteRawValue(const char* section, const char* key)
{
    std::lock_guard<std::recursive_mutex> lock(iniMutex);
    ini.Delete(section, key, true);
}

bool Config::SaveRawValues()
{
    std::lock_guard<std::recursive_mutex> lock(iniMutex);

    LOG_INFO("Trying to save ini to: {0}", wstring_to_string(absoluteFileName.wstring()));

    return ini.SaveFile(absoluteFileName.wstring().c_str()) >= 0;
}

void Config::CheckUpscalerFiles()
{
    if (!State::Instance().nvngxExists)
        State::Instance().nvngxExists = std::filesystem::exists(Util::ExePath().parent_path() / L"nvngx.dll");

    if (!State::Instance().nvngxExists)
        State::Instance().nvngxExists = std::filesystem::exists(Util::ExePath().parent_path() / L"_nvngx.dll");

    if (!State::Instance().nvngxExists)
    {
        State::Instance().nvngxExists = GetModuleHandle(L"nvngx.dll") != nullptr;

        if (!State::Instance().nvngxExists)
            State::Instance().nvngxExists = GetModuleHandle(L"_nvngx.dll") != nullptr;

        if (State::Instance().nvngxExists)
            LOG_INFO("nvngx.dll found in memory");
        else
            LOG_WARN("nvngx.dll not found!");
    }
    else
    {
        LOG_INFO("nvngx.dll found in game folder");
    }

    if (auto nvngxReplacement = Util::FindFilePath(Util::DllPath().remove_filename(), "nvngx_dlss.dll");
        nvngxReplacement.has_value())
    {
        State::Instance().nvngxReplacement = nvngxReplacement.value().wstring();
    }

    State::Instance().libxessExists = std::filesystem::exists(Util::ExePath().parent_path() / L"libxess.dll");
    if (!State::Instance().libxessExists)
    {
        State::Instance().libxessExists = GetModuleHandle(L"libxess.dll") != nullptr;

        if (State::Instance().libxessExists)
            LOG_INFO("libxess.dll found in memory");
        else
            LOG_WARN("libxess.dll not found!");
    }
    else
    {
        LOG_INFO("libxess.dll found in game folder");
    }
}

bool Config::FGCanFollowGame()
{
    // SL1 has no slDLSSGSetOptions so we never learn what the game wants
    const auto& state = State::Instance();
    return state.activeFgInput == FGInput::DLSSG && state.streamlineVersion.major >= 2;
}

bool Config::FGFollowsGame() const { return !FGEnabled.has_value() && FGCanFollowGame(); }

bool Config::IsFGEnabled() const
{
    // An explicit off (menu, ini or hotkey) wins over Force DMFG
    if (FGEnabled.has_value() && !FGEnabled.value())
        return false;

    // Force DMFG overrides the FG mode
    if (FGDLSSGForceDMFG.value_or_default() && State::Instance().activeFgOutput == FGOutput::DLSSG)
        return true;

    if (FGFollowsGame())
        return State::Instance().dlssgInputGameEnabled;

    return FGEnabled.value_or_default();
}

int Config::FGInterpolationCount(int outputCount) const
{
    if (FGFollowsGame())
        return State::Instance().dlssgInputGameInterpolationCount;

    return outputCount;
}

std::vector<std::string> Config::GetConfigLog() { return _log; }

std::optional<std::string> Config::readString(std::string section, std::string key, bool lowercase)
{
    std::string value = ini.GetValue(section.c_str(), key.c_str(), "auto");

    std::string lower = value;
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return std::tolower(c); });

    if (lower == "auto")
        return std::nullopt;

    _log.push_back(std::format("{}.{}: {}", section, key, value));

    return lowercase ? lower : value;
}

std::optional<std::wstring> Config::readWString(std::string section, std::string key, bool lowercase)
{
    std::string value = ini.GetValue(section.c_str(), key.c_str(), "auto");

    std::string lower = value;
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return std::tolower(c); });

    if (lower == "auto")
        return std::nullopt;

    _log.push_back(std::format("{}.{}: {}", section, key, value));

    return lowercase ? string_to_wstring(lower) : string_to_wstring(value);
}

std::optional<float> Config::readFloat(std::string section, std::string key)
{
    auto value = readString(section, key);

    try
    {
        float result;

        if (value.has_value() && isFloat(value.value(), result))
            return result;

        return std::nullopt;
    }
    catch (const std::bad_optional_access&) // missing or auto value
    {
        return std::nullopt;
    }
    catch (const std::invalid_argument&) // invalid float string for std::stof
    {
        return std::nullopt;
    }
    catch (const std::out_of_range&) // out of range for 32 bit float
    {
        return std::nullopt;
    }
}

std::optional<int> Config::readInt(std::string section, std::string key)
{
    auto value = readString(section, key);
    if (!value.has_value())
        return std::nullopt;

    const auto& s = *value;
    try
    {
        size_t idx = 0;
        int result;

        // detect hex prefix
        if (s.size() > 2 && (s[0] == '0') && (s[1] == 'x' || s[1] == 'X'))
        {
            result = std::stoi(s, &idx, 16);
        }
        else
        {
            result = std::stoi(s, &idx, 10);
        }

        // ensure we consumed the whole string
        if (idx == s.size())
            return result;
        else
            return std::nullopt;
    }
    catch (const std::bad_optional_access&) // missing or auto value
    {
        return std::nullopt;
    }
    catch (const std::invalid_argument&) // invalid float string for std::stof
    {
        return std::nullopt;
    }
    catch (const std::out_of_range&) // out// out of range for 32 bit float
    {
        return std::nullopt;
    }
}

std::optional<uint32_t> Config::readUInt(std::string section, std::string key)
{
    auto value = readString(section, key);
    if (!value.has_value())
        return std::nullopt;

    const auto& s = *value;
    try
    {
        size_t idx = 0;
        int result;

        // detect hex prefix
        if (s.size() > 2 && (s[0] == '0') && (s[1] == 'x' || s[1] == 'X'))
        {
            result = std::stoi(s, &idx, 16);
        }
        else
        {
            result = std::stoi(s, &idx, 10);
        }

        // ensure we consumed the whole string
        if (idx == s.size())
            return result;
        else
            return std::nullopt;
    }
    catch (const std::bad_optional_access&) // missing or auto value
    {
        return std::nullopt;
    }
    catch (const std::invalid_argument&) // invalid float string for std::stof
    {
        return std::nullopt;
    }
    catch (const std::out_of_range&) // out// out of range for 32 bit float
    {
        return std::nullopt;
    }
}

std::optional<bool> Config::readBool(std::string section, std::string key)
{
    auto value = readString(section, key, true);
    if (value == "true")
        return true;
    else if (value == "false")
        return false;

    return std::nullopt;
}

// Only use for unsigned enums that have Enum::Count as the last entry
template <typename Enum> std::optional<Enum> Config::readEnum(std::string section, std::string key)
{
    static_assert(std::is_enum_v<Enum>, "Enum type required");

    auto value = readUInt(section, key);
    if (!value.has_value())
        return std::nullopt;

    using Underlying = std::underlying_type_t<Enum>;

    if (*value < static_cast<Underlying>(Enum::Count))
        return static_cast<Enum>(*value);

    return std::nullopt;
}

Config* Config::Instance()
{
    if (!_config)
        _config = new Config();

    return _config;
}
