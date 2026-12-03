#include "pch.h"
#include <menu/NrStatusRules.h>
#include "DlssNr_AdvisorRuntime.h"
#include "DlssNr_AdvisorPolicy.h"
#include "DlssNr_AdvisorMenu.h"
#include <sstream>
#include <misc/Localization.h>
#include "DlssNrFeature_Vk.h"

#include "DlssNr.h"
#include "DlssNr_Cadence.h"
#include "DlssNr_CostAlert.h"
#include "DlssNr_LightLimit.h"
#include "DlssNr_PassClamp.h"
#include "DlssNr_Dejitter.h"
#include "DlssNr_PostAdjust.h"
#include "DlssNr_DiagnosticReport.h"
#include "DlssNr_DriverGate.h"
#include "DlssNr_Dx11Upscaler.h"
#include "DlssNr_Dx11Scene.h"
#include "DlssNr_Funnel.h"
#include "DlssNr_Enlarge.h"
#include "DlssNr_GameProfiles.h"
#include "DlssNr_ExposureScan.h"
#include "DlssNr_GpuTiming.h"
#include "DlssNr_Looks.h"
#include "DlssNr_ModelLog.h"
#include "DlssNr_ModelLogParse.h"
#include "DlssNr_ModelStats.h"
#include "DlssNr_NgxInfo.h"
#include "DlssNr_ModelFile.h"
#include "DlssNr_ModelFileFind.h"
#include "DlssNr_PresentBoundary.h"
#include "DlssNr_PresentHdr.h"
#include "DlssNr_PairCapture.h"
#include "DlssNr_ReplayRecorderDx12.h"
#include "DlssNr_PresentSync.h"
#include "DlssNr_Session.h"
#include "DlssNr_SlNativeNr.h"
#include "DlssNr_WorkingScale.h"

#include <BuildInfo.h>
#include <Config.h>
#include <State.h>
#include <Util.h>
#include <lsfg/Lsfg.h>
#include <menu/menu_common.h>
#include <shaders/dlssnr/DlssNr_Periphery.h>

#include <imgui/imgui.h>
#include "DlssNr_MenuLayout.h"

#include <string>
#include <unordered_map>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace DlssNr
{

// The "(?)" marker every control carries, matching the rest of the menu.
static void HelpMarker(const char* tip)
{
    ImGui::SameLine();
    ImGui::TextDisabled(Localization::Tr("(?)"));

    if (ImGui::IsItemHovered())
    {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 40.0f);
        ImGui::TextUnformatted(Localization::Tr(tip));
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

// A weight set the model named, in words when it is one we know; its raw name otherwise.
static std::string WeightSetLabel(const std::string& name)
{
    switch (ModelLogParse::Classify(name))
    {
    case ModelLogParse::WeightSet::September:
        return Localization::Tr("September model (the original)");
    case ModelLogParse::WeightSet::October:
        return Localization::Tr("October model (smaller, faster)");
    default:
        return name;
    }
}

// Which weight set the model built last, from its own log: what the preset actually did.
static void RenderActiveWeightSet()
{
    const auto active = ModelLog::Active();

    if (active.config.empty())
        return;

    ImGui::TextDisabled("%s %s", Localization::Tr("Running:"), WeightSetLabel(active.config).c_str());

    if (active.preset >= 0)
    {
        ImGui::SameLine();
        ImGui::TextDisabled(Localization::Tr("(preset %d)"), active.preset);
    }

    const auto names = ModelLog::ConfigNames();

    if (names.size() < 2)
        return;

    std::string listed;
    for (const auto& name : names)
        listed += "\n- " + WeightSetLabel(name);

    ImGui::SameLine();
    ImGui::TextDisabled(Localization::Tr("(?)"));

    if (ImGui::IsItemHovered())
    {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 40.0f);
        ImGui::TextUnformatted(Localization::Tr("The model's own report of the weight set it built. It carries:"));
        ImGui::TextUnformatted(listed.c_str() + 1);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

// Whether peripheral compression ran on a recent dispatch. The status is written only while the setting is on
// and carries its age, so a pass that stopped running (NR off, a native Vulkan game) does not read as active.
static bool PeripheryRunning(Config* config, DlssNr::PeripheryState* out = nullptr)
{
    const auto status = DlssNr::PeripheryStatus();
    if (out != nullptr)
        *out = status;
    return config->DlssNrPeripheryCompression.value_or_default() && status.seen && status.active &&
           std::chrono::steady_clock::now() - status.at < std::chrono::seconds(1);
}

// Peripheral compression (docs/dlssnr/design/peripheral-compression.md), under Model resolution. D3D12 only: a native
// Vulkan game never reads these keys, so nothing is shown there (DEVELOPMENT.md rule 2). The two sliders commit on
// release, as Model resolution does: a new work extent is a new packed size, and that rebuilds the model.
static void RenderPeriphery(Config* config)
{
    namespace P = DlssNr::Periphery;

    const auto& state = State::Instance();
    const bool nativeVulkan = DlssNr::IsRunningVk() || (state.api == API::Vulkan &&
                                                        (!state.currentFeature || !state.currentFeature->IsWithDx12()));
    if (nativeVulkan)
        return;

    bool periphery = config->DlssNrPeripheryCompression.value_or_default();
    if (MenuLayout::Checkbox(Localization::Label("Peripheral compression"), &periphery))
        config->DlssNrPeripheryCompression = periphery;

    HelpMarker("Experimental. The model's input is packed denser in the centre than at the edges, so at the"
               "\nsame cost the centre keeps full detail and the edges give some up. Its answer is unpacked"
               "\nbefore it is composed; the frame itself is untouched."
               "\n\nThe defaults, 80 and 90, cost what a Model resolution of 90 costs, so that is the"
               "\ncomparison to make, not 100. Matched residual is used at full model resolution too;"
               "\nClassic blurs colour at the edges here."
               "\n\nD3D12, after the upscaler or at present. Not above Model resolution 100 and not with the"
               "\ndriver proxy. Moving a slider restarts the model's history; a new packed size rebuilds it"
               "\nafter a moment.");

    if (!periphery)
        return;

    DlssNr::PeripheryState status {};
    const bool running = PeripheryRunning(config, &status);
    const bool fresh = status.seen && std::chrono::steady_clock::now() - status.at < std::chrono::seconds(1);

    // Refused by the route rather than by the two numbers: the sliders could not make it run, so they stay
    // visible (kept for when the route changes) but greyed, and the status line below says why.
    const auto refusedBy = [&](const char* reason) { return std::strcmp(status.reason, reason) == 0; };
    const bool routeRefused =
        config->DlssNrUseProxy.value_or_default() ||
        (fresh && !status.active &&
         (refusedBy(P::kReasonUseProxy) || refusedBy(P::kReasonBeforeUpscale) || refusedBy(P::kReasonSupersampling) ||
          refusedBy(P::kReasonNoShader) || refusedBy(P::kReasonPassFailed)));

    if (routeRefused)
        ImGui::BeginDisabled();

    static int pendingCenter = -1;
    static int pendingWork = -1;

    int center = pendingCenter >= 0 ? pendingCenter : (int) config->DlssNrPeripheryCenter.value_or_default();
    if (ImGui::SliderInt(MenuLayout::FieldLabel(Localization::Label("Centre band")), &center, (int) P::kCenterMin,
                         (int) P::kCenterMax, "%d%%"))
        pendingCenter = center;

    if (ImGui::IsItemDeactivatedAfterEdit() && pendingCenter >= 0)
    {
        config->DlssNrPeripheryCenter = (uint32_t) std::clamp(pendingCenter, (int) P::kCenterMin, (int) P::kCenterMax);
        pendingCenter = -1;
    }

    HelpMarker("How much of each axis, around the middle, the model sees at full density.");

    int work = pendingWork >= 0 ? pendingWork : (int) config->DlssNrPeripheryWork.value_or_default();
    if (ImGui::SliderInt(MenuLayout::FieldLabel(Localization::Label("Packed extent")), &work, (int) P::kWorkMin,
                         (int) P::kWorkMax, "%d%%"))
        pendingWork = work;

    if (ImGui::IsItemDeactivatedAfterEdit() && pendingWork >= 0)
    {
        config->DlssNrPeripheryWork = (uint32_t) std::clamp(pendingWork, (int) P::kWorkMin, (int) P::kWorkMax);
        pendingWork = -1;
    }

    HelpMarker("How much of each axis the model's input spans, before Model resolution. Everything past the"
               "\ncentre is squeezed into the rest, to no less than half its size: this has to be at least"
               "\nhalfway between the centre band and 100.");

    if (routeRefused)
        ImGui::EndDisabled();

    if (running)
    {
        const double share =
            status.gridWidth != 0 && status.gridHeight != 0
                ? 100.0 * status.modelWidth * status.modelHeight / ((double) status.gridWidth * status.gridHeight)
                : 100.0;
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.4f, 0.9f, 0.5f, 1.0f));
        ImGui::TextWrapped(Localization::Tr("Active: the model works at %ux%u for a %ux%u frame, %.0f percent of the "
                                            "pixels it would work on without it."),
                           status.modelWidth, status.modelHeight, status.frameWidth, status.frameHeight, share);
        ImGui::PopStyleColor();
    }
    else if (fresh && !status.active)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.75f, 0.3f, 1.0f));
        ImGui::TextWrapped(Localization::Tr("Not active: %s."), Localization::Tr(status.reason));
        ImGui::PopStyleColor();
    }
    else
    {
        ImGui::TextDisabled("%s", Localization::Tr("Waiting for the pass to run."));
    }
}

// HDR10 and scRGB at present ([DlssNr] HdrPresent, docs/dlssnr/design/hdr-present-conversion.md section 5.5), at the
// top of the Colour group. Nothing at all unless a present host is looking at a ten-bit or FP16 swapchain the switch
// acts on, in a build that carries the conversion (DEVELOPMENT.md rule 2; section 2.1 has the row). Returns whether
// the present frames are being converted: the white-point controls below are then replaced by the one that applies,
// Paper white as a multiple of the display's SDR white -- the same stored value, and the label says what it means now.
static bool RenderPresentHdr(Config* config)
{
    const auto hdr = DlssNr::GetPresentHdrStatus();
    if (!hdr.available || !hdr.seen)
        return false;

    bool on = config->DlssNrHdrPresent.value_or_default();
    if (MenuLayout::Checkbox(Localization::Label("HDR output (HDR10 and scRGB)"), &on))
        config->DlssNrHdrPresent = on;

    HelpMarker("The game presents in HDR: HDR10 (PQ, Rec.2020) or scRGB (linear light). Off, its"
               "\nframes are shown as the game rendered them and the pass does not run on them."
               "\n\nOn, each frame is decoded to linear light, the pass runs on it as on any HDR"
               "\nframe, and it is encoded back with the game's own frame as the reference: every"
               "\npixel the pass leaves alone -- the interface, at strength zero -- keeps its exact"
               "\ncode. The model uses the display's Windows SDR white level times Paper white,"
               "\nor 203 nits when the display query is unavailable."
               "\n\nExperimental: not yet measured on a real HDR display. HLG, studio-range or YCbCr"
               "\nPQ and other colour spaces stay declined.");

    const char* profile = hdr.profile == DlssNr::PresentColour::Hdr10   ? Localization::Tr("HDR10")
                          : hdr.profile == DlssNr::PresentColour::ScRgb ? Localization::Tr("scRGB")
                                                                        : nullptr;
    const float multiplier = config->DlssNrWhitePointScale.value_or_default();
    const float shown = std::isfinite(multiplier) && multiplier > 0.0f ? multiplier : 1.0f;

    const bool converted = on && config->DlssNrEnabled.value_or_default() && hdr.converted;
    if (converted && profile != nullptr)
        ImGui::TextColored(ImVec4(0.45f, 0.8f, 0.45f, 1.0f), Localization::Tr("%s, SDR white %.0f nits x %.2f"),
                           profile, hdr.whiteNits, shown);
    else if (!on && profile != nullptr)
        ImGui::TextDisabled(Localization::Tr("Off: this %s swapchain is shown as the game rendered it."), profile);
    else if (hdr.reason != nullptr)
        ImGui::TextColored(ImVec4(0.9f, 0.6f, 0.25f, 1.0f), "%s", Localization::Tr(hdr.reason));
    else
        ImGui::TextDisabled("%s", Localization::Tr("Waiting for a frame..."));

    if (!converted)
        return false;
    ImGui::TextDisabled("%s", Localization::Tr(hdr.whiteFromDisplay ? "Windows SDR white" : "203-nit fallback"));

    // The display's SDR white times this is the white the model is shown; the composition divides by it and
    // multiplies back, so it moves what the model sees, never where an untouched pixel lands. A quarter to four is the
    // span a game's own paper-white setting covers around 203 nits.
    float wpScale = shown;
    if (ImGui::SliderFloat(MenuLayout::FieldLabel(Localization::Label("Paper white (x the display's SDR white)")),
                           &wpScale, 0.25f, 4.0f, "%.2fx", ImGuiSliderFlags_Logarithmic))
        config->DlssNrWhitePointScale = wpScale;

    ImGui::SameLine();
    if (ImGui::SmallButton(Localization::Label("Reset##hdrPaperWhite")))
        config->DlssNrWhitePointScale = 1.0f;

    HelpMarker("The same Paper white as on any other frame, measured here against the display's"
               "\nSDR white shown above: 1.00 uses that value. Raise it if the"
               "\ngame's own HDR paper white is set brighter, lower it if darker. It changes what"
               "\nthe model is shown, not the frame where the pass leaves it alone.");

    return true;
}

// The comparison capture (docs/dlssnr/design/comparison-capture.md): one press saves the frame the pass read and the
// frame it wrote, as two image files of the same frame with a provenance record. What the button is in each state is
// DEVELOPMENT.md section 2.3, and PairCapture::ButtonFor decides it: absent while there is no frame of the pass to
// capture, disabled with the reason wherever a press could not give the pair.
static void RenderPairCapture(Config* config, bool nativeVulkan)
{
    // NR off: no button (ButtonFor's first row), and nothing of the capture is asked for.
    if (!config->DlssNrEnabled.value_or_default())
        return;

    const auto status = DlssNr::GetPairCaptureStatus();
    PairCapture::ButtonInputs in;
    in.enabled = true;
    in.nativeVulkan = nativeVulkan;
    in.vulkanCaptureReady = nativeVulkan && DlssNr::IsRunningVk();
    in.d3d12Ran = DlssNr::IsRunning();
    in.proxy = config->DlssNrUseProxy.value_or_default();
    in.compare = config->DlssNrCompare.value_or_default();
    in.debugView = config->DlssNrDebugView.value_or_default();
    in.phase = status.phase;
    in.directoryFailed = status.directoryFailed;
    in.gaveUp = status.gaveUp;
    const auto button = PairCapture::ButtonFor(in);
    if (!button.shown)
        return;

    ImGui::BeginDisabled(!button.enabled);
    if (ImGui::Button(Localization::Label("Capture original and processed")))
        DlssNr::RequestPairCapture(nullptr, nativeVulkan);
    ImGui::EndDisabled();

    HelpMarker("Saves the next frame twice, as the pass read it and as the pass wrote it, into the"
               "\nretoque-captures folder beside OptiScaler. Each file carries a record of the build, the route,"
               "\nthe model and every setting that shapes the picture, and a .json beside them says the same."
               "\n\nA display-referred frame is saved as PNG, a linear HDR frame as PFM (32-bit float). On the"
               "\npresent routes it is the finished frame before the menu is drawn; after the upscaler it is the"
               "\nupscaler's output, before the game's own tonemapper, post-processing and interface."
               "\n\nThe newest 64 pairs are kept. Dropping a file named dlssnr-capture.trigger beside OptiScaler"
               "\nasks for the same capture from outside the game on D3D12 routes.");

    if (button.reason != nullptr)
        ImGui::TextDisabled("%s", Localization::Tr(button.reason));
    else if (status.ok && !status.lastStem.empty())
        ImGui::TextDisabled(Localization::Tr("Saved %s (the pair and its .json)"), status.lastStem.c_str());
    else if (status.reason != nullptr && PairCapture::ReasonStillApplies(status.reason, in))
        ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.3f, 1.0f), "%s", Localization::Tr(status.reason));
}

// The replay recorder (docs/dlssnr/design/offline-replay-recorder.md): a few seconds of what the pass receives, for
// offline replay. D3D12 after-upscale only, so absent wherever that route is not running.
static void RenderReplayRecorder(Config* config, bool nativeVulkan)
{
    if (!config->DlssNrEnabled.value_or_default() || nativeVulkan || !DlssNr::IsRunning())
        return;
    namespace RR = DlssNr::ReplayRecorder;
    const auto status = RR::GetStatus();
    const bool busy = status.phase == RR::Phase::Requested || status.phase == RR::Phase::Recording ||
                      status.phase == RR::Phase::Finishing;
    ImGui::BeginDisabled(busy);
    if (ImGui::Button(Localization::Label("Record replay clip")))
        RR::Request(nullptr);
    ImGui::EndDisabled();
    HelpMarker("Records about six seconds of what the pass receives -- the upscaler's colour, depth and motion"
               "\nvectors, and the game's parameters -- into the dlssnr-replay folder beside OptiScaler, for the"
               "\noffline replay harness (tests/dlssnr-loopback --replay-nr). Nothing is recorded until pressed."
               "\n\nAbout 50-60 MB a frame at 3440x1440: a clip is 1-4 GB. Dropping a file named"
               "\ndlssnr-capture.trigger containing the word replay asks for the same clip from outside the game.");
    if (status.phase == RR::Phase::Recording || status.phase == RR::Phase::Finishing)
        ImGui::TextDisabled(Localization::Tr("Recording: %u frames, %u written"), status.recorded, status.written);
    else if (status.phase == RR::Phase::Done)
        ImGui::TextDisabled(Localization::Tr("Clip of %u frames written to %s (%s)"), status.written,
                            status.folder.c_str(), Localization::Tr(status.reason != nullptr ? status.reason : ""));
    else if (status.phase == RR::Phase::Failed && status.reason != nullptr)
        ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.3f, 1.0f), "%s", Localization::Tr(status.reason));
}

// Lightweight subset of the sources read by CollectDiagnosticReport. No file search, timing
// contract assembly, NGX describe, model initialization or mutation while the Status card draws.
static DlssNr::StatusPage::Inputs CollectStatusInputs(Config* config)
{
    DlssNr::StatusPage::Inputs in;
    in.enabled = config->DlssNrEnabled.value_or_default();
    if (!in.enabled)
        return in;

    const bool vulkan = DlssNr::IsRunningVk();
    in.backend = vulkan                ? DlssNr::StatusPage::Backend::Vulkan
                 : DlssNr::IsRunning() ? DlssNr::StatusPage::Backend::D3D12
                                       : DlssNr::StatusPage::Backend::None;
    if (DlssNr::DriverGate::Refuses())
        in.failure = DlssNr::DriverGate::Process().Reason();
    else if (in.backend == DlssNr::StatusPage::Backend::None)
        in.failure = DlssNr::FailureReason();
    in.apply = config->DlssNrApplyModel.value_or_default();
    if (const char* status = DlssNr::HookStatus())
        in.hook = status;
    const auto routeReport = DlssNr::Dx11RouteReport();
    in.hideHook = routeReport == DlssNr::Dx11Route::Report::NoPass;
    if (const char* route = DlssNr::Dx11Route::ReportText(routeReport))
        in.route = route;
    if (const char* scene = DlssNr::NativeDx11SceneStatus())
        in.route = scene;
    in.passes = config->DlssNrPasses.value_or_default();
    in.scale = DlssNr::WorkingScale();
    in.rrScale = DlssNr::RRWorkingScale();
    const auto& model = config->DlssNrModelFileAtStart();
    if (!DlssNr::ModelFile::IsAuto(model))
        in.model = DlssNr::ModelFile::Trimmed(model);
    in.cadence = config->DlssNrCadence.value_or_default();
    if (in.backend == DlssNr::StatusPage::Backend::D3D12)
        if (const char* status = DlssNr::CadenceStatus())
            in.cadenceStatus = status;
    return in;
}

void RenderStatus(Config* config)
{
    if (!ImGui::BeginTable("statusNr", 2, ImGuiTableFlags_SizingFixedFit))
        return;
    ImGui::TableSetupColumn("##label");
    ImGui::TableSetupColumn("##value", ImGuiTableColumnFlags_WidthStretch);
    for (const auto& row : StatusPage::Rows(CollectStatusInputs(config)))
    {
        ImGui::TableNextColumn();
        ImGui::TextDisabled("%s", row.label);
        ImGui::TableNextColumn();
        ImGui::TextWrapped("%s", row.value.c_str());
    }
    ImGui::EndTable();
}

// "Copy NR diagnostics" (docs/dlssnr/design/diagnostic-export.md): the getters the panel already reads, read once
// when the button is pressed, arranged and redacted by DiagnosticReport::Build. Reads only, and only on that click;
// with NR off nothing past the build and the platform is asked.
static std::string CollectDiagnosticReport(Config* config)
{
    namespace DR = DlssNr::DiagnosticReport;
    DR::Inputs in;
    const auto& state = State::Instance();
    in.build = BuildInfo::ProductName();
    in.wine = state.isRunningOnLinux;
    in.nrEnabled = config->DlssNrEnabled.value_or_default();
    if (!in.nrEnabled)
        return DR::Build(in);

    // Detected.
    in.api = state.api == API::DX11     ? "D3D11"
             : state.api == API::DX12   ? "D3D12"
             : state.api == API::Vulkan ? "Vulkan"
                                        : "";
    if (state.currentFeature != nullptr)
        in.upscaler = state.currentFeature->Name();
    if (const char* route = DlssNr::Dx11Route::ReportText(DlssNr::Dx11RouteReport()))
        in.dx11Route = route;
    if (const char* scene = DlssNr::NativeDx11SceneStatus())
        in.dx11Route = scene;
    // The model Retoque's loaders use: the file [DlssNr] ModelFile names, else the default as before
    // (docs/dlssnr/design/model-file.md). A named file resolves with two file checks, never a search.
    if (const auto model = DlssNr::ModelFile::Explicit() ? DlssNr::ModelFile::Find(Util::DllPath().remove_filename())
                                                         : DlssNr::NgxInfo::FindModel();
        model.has_value())
    {
        if (const auto ngx = DlssNr::NgxInfo::Described(*model); ngx.has_value())
        {
            const auto version = [](const uint16_t v[4])
            {
                return v[0] == 0 && v[1] == 0 && v[2] == 0 && v[3] == 0
                           ? std::string()
                           : std::to_string(v[0]) + "." + std::to_string(v[1]) + "." + std::to_string(v[2]) + "." +
                                 std::to_string(v[3]);
            };
            in.modelDescribed = true;
            in.modelVersion = version(ngx->modelVersion);
            in.modelBytes = ngx->modelBytes;
            if (!ngx->loaderPath.empty())
            {
                in.loaderVersion = version(ngx->loaderVersion);
                if (in.loaderVersion.empty())
                    in.loaderVersion = "unknown";
                in.loaderBuild = DlssNr::NgxInfo::DriverFromLoaderVersion(ngx->loaderVersion);
                in.feature18Route = DlssNr::PeScan::Describe(ngx->route);
            }
        }
    }
    const bool vulkan = DlssNr::IsRunningVk();
    if (const auto vram = vulkan ? DlssNr::ModelVramBytesVk() : DlssNr::ModelVramBytes(); vram.has_value())
    {
        in.modelVramKnown = true;
        in.modelVramBytes = *vram;
    }
    if (!vulkan)
    {
        const auto exposure = DlssNr::GameExposureStatus();
        in.exposureFrames = exposure.seenFrames;
        in.exposureOfferedNow = exposure.offeredNow;
        in.exposureEverOffered = exposure.everOffered;
        in.exposureLatched = exposure.latched;
    }
    const auto hdr = DlssNr::GetPresentHdrStatus();
    const bool hdrOn = config->DlssNrHdrPresent.value_or_default();
    in.hdrSeen = hdr.seen;
    in.hdrProfile = hdr.profile == DlssNr::PresentColour::Hdr10   ? "HDR10"
                    : hdr.profile == DlssNr::PresentColour::ScRgb ? "scRGB"
                                                                  : "declined";
    in.hdrConverted = hdr.seen && hdrOn && hdr.converted;
    if (hdr.seen && !in.hdrConverted)
        in.hdrReason = !hdr.available          ? "this build does not carry the conversion"
                       : !hdrOn                ? "HDR output is off"
                       : hdr.reason != nullptr ? hdr.reason
                                               : "";

    // Used.
    in.applyModel = config->DlssNrApplyModel.value_or_default();
    in.hookMethod = config->DlssNrHookMethod.value_or_default();
    if (vulkan)
    {
        in.pass = DR::Pass::RunningVulkan;
        in.vulkanFrames = DlssNr::FramesVk();
    }
    else if (DlssNr::IsRunning())
        in.pass = DR::Pass::RunningD3D12;
    else
        in.failureReason = DlssNr::FailureReason();
    if (const char* status = DlssNr::HookStatus(); status != nullptr)
        in.hookStatus = status;
    in.guidesLine = DlssNr::PresentGuidesLine();
    in.settingsContract = DlssNr::SettingsContractText();

    // The engagement funnel: one lock-free read per route.
    for (size_t r = 0; r < DlssNr::Funnel::kRouteCount; ++r)
    {
        const auto route = static_cast<DlssNr::Funnel::Route>(r);
        const auto ladder = DlssNr::Funnel::Read(route);
        DR::FunnelRoute out;
        out.name = DlssNr::Funnel::RouteName(route);
        out.eligible = ladder.eligible;
        out.ran = ladder.ran;
        out.modelCalls = ladder.modelCalls;
        for (size_t d = 0; d < DlssNr::Funnel::kDeclineCount; ++d)
        {
            const auto decline = static_cast<DlssNr::Funnel::Decline>(d);
            DR::FunnelDecline row;
            row.text = DlssNr::Funnel::DeclineText(decline);
            row.count = ladder.declines[d];
            if (decline == DlssNr::Funnel::Decline::PassRecordedNothing && ladder.lastPassReason != nullptr)
                row.detail = ladder.lastPassReason;
            out.declines.push_back(row);
        }
        in.funnel.push_back(out);
    }

    const bool nativeVulkan =
        vulkan || (state.api == API::Vulkan && (!state.currentFeature || !state.currentFeature->IsWithDx12()));
    in.gpu.instrumented = !nativeVulkan && !config->DlssNrUseProxy.value_or_default();
    if (in.gpu.instrumented)
    {
        const auto sample = DlssNr::GpuTiming::GetSnapshot();
        in.gpu.measuring = sample.enabled;
        in.gpu.valid = sample.valid;
        in.gpu.totalMs = sample.totalMs;
        in.gpu.modelMs = sample.modelMs;
        in.gpu.otherMs = sample.otherMs;
        in.gpu.sampleId = sample.sampleId;
        in.gpu.ageMs = sample.sampleAgeMs;
        in.gpu.settingsGeneration = sample.metadata.settingsGeneration;
        in.gpu.contractHash = sample.metadata.contractHash;
        in.gpu.stage = sample.metadata.stage != nullptr ? sample.metadata.stage : "";
        in.gpu.modelWidth = sample.metadata.modelWidth;
        in.gpu.modelHeight = sample.metadata.modelHeight;
        in.gpu.passes = sample.actualPasses;
        in.gpu.cadence = sample.metadata.cadence;
        in.gpu.carried = sample.metadata.carried;
        const auto region = [](const GpuTiming::RegionSnapshot& source)
        {
            DR::GpuRegionSample result;
            result.valid = source.valid;
            result.totalMs = source.totalMs;
            result.sampleId = source.sampleId;
            result.ageMs = source.sampleAgeMs;
            result.presentId = source.metadata.presentId;
            result.guideSequence = source.metadata.guideSequence;
            result.guideAgeMs = source.metadata.guideAgeMs;
            result.guideWidth = source.metadata.guideWidth;
            result.guideHeight = source.metadata.guideHeight;
            result.outputWidth = source.metadata.outputWidth;
            result.outputHeight = source.metadata.outputHeight;
            result.guides = GpuTiming::GuideSourceLabel(source.metadata.guides);
            result.boundary = source.metadata.boundary;
            result.hdr = source.metadata.hdr;
            result.nrRecorded = source.metadata.nrRecorded;
            result.dispatchMarked = source.dispatchMarked;
            result.dispatchCallMs = source.dispatchCallMs;
            result.outsideDispatchMs = source.outsideDispatchMs;
            return result;
        };
        in.gpu.present = region(sample.present);
        in.gpu.capture = region(sample.capture);
    }

    const auto lsfg = Lsfg::GetStatus();
    in.lsfg.enabled = lsfg.enabled;
    in.lsfg.active = lsfg.active;
    in.lsfg.width = lsfg.width;
    in.lsfg.height = lsfg.height;
    in.lsfg.gpuMs = lsfg.gpuMs;
    in.lsfg.fallbackReason = lsfg.fallbackReason;
    return DR::Build(in);
}

// The button and its acknowledgement. The text is assembled inside the click branch and nowhere else.
static void RenderDiagnosticExport(Config* config)
{
    static double copiedAt = -1.0;
    if (ImGui::Button(Localization::Label("Copy NR diagnostics")))
    {
        ImGui::SetClipboardText(CollectDiagnosticReport(config).c_str());
        copiedAt = ImGui::GetTime();
    }
    HelpMarker("Copies a plain-text report of what Neural Rendering detected and what it used -- build, platform, "
               "route, guides, settings, the last confirmed GPU sample and LSFG -- for a bug report. Absolute paths "
               "are replaced by <path>. Assembled only when pressed; the report itself is in English.");
    if (copiedAt >= 0.0 && ImGui::GetTime() - copiedAt < 3.0)
    {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", Localization::Tr("Copied to the clipboard."));
    }
}

static void RenderGpuTimingReadout()
{
    const auto sample = GpuTiming::GetSnapshot();
    ImGui::Text(Localization::Tr("Accepted %llu | discarded %llu | pending %u"),
                static_cast<unsigned long long>(sample.accepted), static_cast<unsigned long long>(sample.discarded),
                sample.pending);
    ImGui::TextWrapped("%s", Localization::Tr(sample.reason));
    // The HDR present conversion's decode and encode sit outside the dispatch interval, so they are their own sample.
    if (sample.conversionValid)
        ImGui::TextWrapped(Localization::Tr("HDR conversion, outside the dispatch: %.3f ms = %.3f ms decode + %.3f ms "
                                            "encode (sample %llu, %.1f s since recording)"),
                           sample.conversionMs, sample.conversionDecodeMs, sample.conversionEncodeMs,
                           static_cast<unsigned long long>(sample.conversionSampleId), sample.conversionAgeMs / 1000.0);
    const auto region = [](const char* name, const GpuTiming::RegionSnapshot& value, bool present)
    {
        if (!value.valid)
        {
            ImGui::TextDisabled(Localization::Tr("%s: no confirmed sample (pending %u, discarded %llu; %s)"),
                                Localization::Tr(name), value.pending, static_cast<unsigned long long>(value.discarded),
                                Localization::Tr(value.reason));
            return;
        }
        ImGui::TextWrapped(Localization::Tr("%s: %.3f ms (historical sample %llu, %.1f s since recording)"),
                           Localization::Tr(name), value.totalMs, static_cast<unsigned long long>(value.sampleId),
                           value.sampleAgeMs / 1000.0);
        const auto& m = value.metadata;
        ImGui::TextWrapped(Localization::Tr("Guides: %s; capture %llu; guide extent %ux%u, output %ux%u"),
                           Localization::Tr(GpuTiming::GuideSourceLabel(m.guides)),
                           static_cast<unsigned long long>(m.guideSequence), m.guideWidth, m.guideHeight, m.outputWidth,
                           m.outputHeight);
        if (present)
        {
            if (value.dispatchMarked)
                ImGui::TextWrapped(Localization::Tr("Dispatch call %.3f ms, outside Dispatch %.3f ms (same recording)"),
                                   value.dispatchCallMs, value.outsideDispatchMs);
            else
                ImGui::TextWrapped(Localization::Tr("No Dispatch call in this recording: total only"));
            if (m.guideSequence)
                ImGui::TextWrapped(Localization::Tr("Game capture %llu, age at selection %llu ms"),
                                   static_cast<unsigned long long>(m.guideSequence),
                                   static_cast<unsigned long long>(m.guideAgeMs));
            ImGui::TextWrapped(Localization::Tr("Observed Present %llu; boundary %s, HDR %s, NR recorded %s"),
                               static_cast<unsigned long long>(m.presentId),
                               Localization::Tr(m.boundary ? "yes" : "no"), Localization::Tr(m.hdr ? "yes" : "no"),
                               Localization::Tr(m.nrRecorded ? "yes" : "no"));
            ImGui::TextWrapped(Localization::Tr("GPU route includes Dispatch and HDR conversion. "
                                                "CPU waits and submission are excluded."));
        }
        else
            ImGui::TextWrapped(Localization::Tr("Guide capture uses a separate producer recording. "
                                                "Do not add it to a Present sample."));
    };
    region("Present route GPU", sample.present, true);
    region("Guide capture GPU", sample.capture, false);
    if (!sample.valid)
    {
        ImGui::TextDisabled(Localization::Tr("No confirmed GPU sample yet."));
        return;
    }
    ImGui::TextWrapped(
        Localization::Tr("Last confirmed sample: %.3f ms dispatch = %.3f ms model + %.3f ms outside model"),
        sample.totalMs, sample.modelMs, sample.otherMs);
    ImGui::TextWrapped(
        sample.actualPasses == 1
            ? Localization::Tr("Historical sample %llu, %.1f s since recording; %s, model %ux%u, %u pass")
            : Localization::Tr("Historical sample %llu, %.1f s since recording; %s, model %ux%u, %u passes"),
        static_cast<unsigned long long>(sample.sampleId), sample.sampleAgeMs / 1000.0,
        Localization::Tr(sample.metadata.stage), sample.metadata.modelWidth, sample.metadata.modelHeight,
        sample.actualPasses);
    ImGui::TextWrapped(Localization::Tr("Sample contract %llu, evaluation %llu, run %llu; interval was %u evaluations"),
                       static_cast<unsigned long long>(sample.metadata.settingsGeneration),
                       static_cast<unsigned long long>(sample.metadata.evaluationId),
                       static_cast<unsigned long long>(sample.runId), sample.sampleInterval);
    // Model cadence (docs/dlssnr/design/model-cadence.md): which kind of frame the sample is. A carried frame's zero
    // model time is by design, not a measurement of the model.
    if (sample.metadata.carried)
        ImGui::TextWrapped(Localization::Tr("A carried frame of model cadence %u: no model call, so no model time."),
                           sample.metadata.cadence);
    else if (sample.metadata.cadence > 1)
        ImGui::TextWrapped(Localization::Tr("A model frame of model cadence %u. With an interval that is a multiple "
                                            "of the cadence, every sample is the same kind of frame."),
                           sample.metadata.cadence);
    ImGui::TextWrapped(Localization::Tr("This is one historical sample, not the current frame or an average. "
                                        "Use matching contracts in the INFO log for comparisons."));
}

// Historical confirmed samples have their own immutable contract. Never present them as the
// current frame's cost, or as an average of the active configuration.
static void RenderGpuTiming(Config* config, bool nativeVulkan)
{
    ImGui::SeparatorText(Localization::Tr("Fence-confirmed GPU timing"));
    if (nativeVulkan || config->DlssNrUseProxy.value_or_default())
    {
        GpuTiming::SetEnabled(false);
        ImGui::TextWrapped(Localization::Tr("Confirmed timing is available on the D3D12 NR path and its bridges. "
                                            "This backend is not instrumented."));
        return;
    }
    auto settings = config->GetDlssNrGpuTimingSettings();
    if (MenuLayout::Checkbox(Localization::Label("Measure NR on the GPU###nrGpuTiming"), &settings.Enabled))
        config->SetDlssNrGpuTimingEnabled(settings.Enabled);
    HelpMarker("Each published sample belongs to one NR evaluation and one observed queue submission. "
               "It is read only after that submission completes and the command-list recording is sealed "
               "against replay. No GPU wait is introduced. Unsupported or ambiguous samples are discarded."
               "\n\nThe interval covers GPU commands inside the NR Dispatch, including copies, model calls, "
               "composition and resource restoration. Caller-side pre-upscale preparation, the upscaler, "
               "and frame generation are outside this interval. Queue elapsed time is not pure kernel busy time."
               "\n\nD3D12 Present and guide capture have independent samples at the same interval. The Present "
               "route includes its copies, guide preparation, Dispatch and HDR conversion; CPU waits are excluded. "
               "The native Vulkan and D3D11 Present hosts do not have this route bracket.");
    GpuTiming::SetEnabled(settings.Enabled && config->DlssNrEnabled.value_or_default());
    if (!settings.Enabled)
    {
        ImGui::TextDisabled(Localization::Tr("Measurement off. Pending samples may still be retained safely."));
        return;
    }
    int interval = static_cast<int>(settings.Interval);
    if (ImGui::SliderInt(
            MenuLayout::FieldLabel(Localization::Label("Sample every N eligible evaluations###nrGpuTimingInterval")),
            &interval, 1, 10000))
        config->SetDlssNrGpuTimingInterval(static_cast<uint32_t>(interval));
    ImGui::TextWrapped(Localization::Tr("The first eligible evaluation is sampled, then every %u evaluations. "
                                        "An evaluation is not necessarily a presentation frame."),
                       static_cast<unsigned>(interval));
    ImGui::TextWrapped(Localization::Tr("Present and guide capture each count their own eligible regions."));
    RenderGpuTimingReadout();
}

static void RenderComparison(Config* config, bool nativeVulkan)
{
    ImGui::SeparatorText(Localization::Tr("Compare"));
    bool applyModel = config->DlssNrApplyModel.value_or_default();
    if (MenuLayout::Checkbox(Localization::Label("Apply the model"), &applyModel))
        config->DlssNrApplyModel = applyModel;

    HelpMarker("Whether the model's edit is applied. Off shows the clean upscaler frame while the"
               "\npass keeps running -- so with Hold frame (under Compare) you can freeze a"
               "\nframe and toggle this to see the same frozen frame with and without Neural"
               "\nRendering. Leave it on for normal use.");

    // Freeze the frame the model works on, so a setting change re-renders it in place -- the only
    // clean way to A/B our own settings (a moving scene confounds every other comparison). See
    // docs/dlssnr/design/frame-hold.md.
    bool held = config->DlssNrHoldFrame.value_or_default();
    if (MenuLayout::Checkbox(Localization::Label("Hold frame"), &held))
        config->DlssNrHoldFrame = held;

    HelpMarker("Freezes the frame the model works on. While held, change paper white, the"
               "\nstrengths, the reversible mode, the model preset -- anything below the"
               "\nupscaler -- and only that setting moves; the scene does not."
               "\n\nWhat it CANNOT show: DLSS/FSR/XeSS upscaler presets or anything upstream"
               "\n(the upscaler is not re-run on a held frame), and the game's own HUD and"
               "\npost-processing, which run after this pass and keep updating. The white"
               "\npoint stops being measured and holds its value while frozen, so it cannot"
               "\ndrift and confound the comparison."
               "\n\nHide the menu and it stays held. Untoggle to resume.");

    static const char* compareNames[] = { Localization::Label("Off"), Localization::Label("Side by side"),
                                          Localization::Label("Wipe") };
    int compare = (int) config->DlssNrCompare.value_or_default();
    if (ImGui::Combo(MenuLayout::FieldLabel(Localization::Label("Compare")), &compare, compareNames,
                     IM_ARRAYSIZE(compareNames)))
        config->DlssNrCompare = (uint32_t) compare;

    HelpMarker("Shows the pass against itself, so the two can be seen at once rather than"
               "\ntoggled and remembered."
               "\n\nSide by side puts the whole frame in each half, untouched on the left and"
               "\nedited on the right. Both halves are squeezed horizontally to fit, so it is"
               "\nfor looking at rather than playing in."
               "\n\nWipe cuts a single frame at the split and resamples nothing, so the picture"
               "\nis the right shape and can be played normally. Drag the split below; it is a"
               "\nstored setting and stays put once the menu is closed."
               "\n\nNeither needs the menu open to keep working. A hairline marks the join.");

    if (compare != 0)
    {
        bool swap = config->DlssNrCompareSwap.value_or_default();
        if (MenuLayout::Checkbox(Localization::Label("Swap sides"), &swap))
            config->DlssNrCompareSwap = swap;

        bool tags = config->DlssNrCompareTags.value_or_default();
        if (MenuLayout::Checkbox(Localization::Label("Label the sides"), &tags))
            config->DlssNrCompareTags = tags;

        HelpMarker("Writes which side is which onto the frame itself, so a screenshot still"
                   "\nsays so after it has left this machine. Drawn into the picture's own"
                   "\nplane: in the wipe the split reveals and hides the label exactly as it"
                   "\ndoes the images, and there is nothing to drag. Swap sides moves the"
                   "\nlabels with their pictures.");

        if (tags)
        {
            float tagScale = config->DlssNrTagScale.value_or_default();
            if (ImGui::SliderFloat(MenuLayout::FieldLabel(Localization::Label("Label size")), &tagScale, 0.5f, 5.0f,
                                   "%.1fx"))
                config->DlssNrTagScale = std::clamp(tagScale, 0.5f, 5.0f);
        }

        HelpMarker("Puts the edited frame on the other side."
                   "\n\nWorth doing once you have decided which you prefer: the eye is not"
                   "\neven-handed about left and right, and a difference can read as an"
                   "\nimprovement purely from where it sits. If the same side still wins after"
                   "\nswapping, it is the pass you are seeing and not the placement.");
    }

    if (compare == 1)
    {
        float zoom = config->DlssNrCompareZoom.value_or_default();
        if (ImGui::SliderFloat(MenuLayout::FieldLabel(Localization::Label("Zoom")), &zoom, 1.0f, 2.0f, "%.2f"))
            config->DlssNrCompareZoom = std::clamp(zoom, 1.0f, 2.0f);

        HelpMarker("How much of the frame each half shows."
                   "\n\nA half is half as wide as the frame and just as tall, so the frame"
                   "\ncannot fill it and keep its shape."
                   "\n\nAt 1 the whole frame is there at its right proportions, with bars above"
                   "\nand below. At 2 the half is filled and the sides are cropped away"
                   "\ninstead. Anything between trades one for the other.");
    }

    if (compare == 2)
    {
        float split = config->DlssNrCompareSplit.value_or_default();
        if (ImGui::SliderFloat(MenuLayout::FieldLabel(Localization::Label("Split")), &split, 0.0f, 1.0f, "%.2f"))
            config->DlssNrCompareSplit = std::clamp(split, 0.0f, 1.0f);

        HelpMarker("Where the wipe cuts. Left of it is the frame as the upscaler produced it,"
                   "\nright of it is the frame the model edited.");
    }

    RenderPairCapture(config, nativeVulkan);
}

void AdvisorMenuTick(Config* config, bool visible)
{
    if (!AdvisorRuntime::Active())
        return;
    const auto& state = ::State::Instance();
    const bool nativeVulkan =
        IsRunningVk() || (state.api == API::Vulkan && (!state.currentFeature || !state.currentFeature->IsWithDx12()));
    const auto gate = AdvisorPolicy::CheckConfig(*config, nativeVulkan);
    const uint32_t hostRoute =
        (static_cast<uint32_t>(state.api) << 8) | (config->DlssNrHookMethod.value_or_default() << 16);
    AdvisorRuntime::Heartbeat(visible, gate != AdvisorPolicy::Gate::Hidden,
                              gate != AdvisorPolicy::Gate::TimingDisabled && gate != AdvisorPolicy::Gate::TimingSparse,
                              gate == AdvisorPolicy::Gate::Ready, hostRoute);
}

// The "NR cannot keep up" notice (DlssNr_CostAlert.h): one Rules instance per process, ticked every menu frame and
// read only when the panel draws. Its trigger is built solely on GpuTiming's confirmed, fresh samples.
static CostAlert::Rules gCostAlert;

void CostAlertTick(Config* config, bool visible, double frameTimeMs, double baseFrameTimeMs, double nowMs)
{
    const auto& state = ::State::Instance();
    const bool nativeVulkan =
        IsRunningVk() || (state.api == API::Vulkan && (!state.currentFeature || !state.currentFeature->IsWithDx12()));
    // Only when NR and GPU timing are both on, and the route has timing at all. Anything else is an unknown
    // observation, which never triggers and resets the window.
    const bool eligible = config->DlssNrEnabled.value_or_default() && !nativeVulkan &&
                          !config->DlssNrUseProxy.value_or_default() &&
                          config->GetDlssNrGpuTimingSettings().Enabled;

    const auto sample = GpuTiming::GetSnapshot();
    const double budget = baseFrameTimeMs > 0.0 ? baseFrameTimeMs : frameTimeMs;

    CostAlert::Observation observation;
    observation.nowMs = nowMs;
    observation.generation = sample.valid ? sample.metadata.settingsGeneration : 0;
    if (eligible && sample.valid && sample.sampleAgeMs <= CostAlert::Rules::kMaxSampleAgeMs && sample.totalMs > 0.0)
    {
        observation.costMs = sample.totalMs;
        observation.frameBudgetMs = budget;
        observation.fresh = true;
    }
    gCostAlert.Tick(observation);
}

bool CostAlertShown() { return gCostAlert.Shown(); }

void CostAlertDismiss() { gCostAlert.Dismiss(); }

// Temporary cost trials; all overrides live in AdvisorRuntime, never in Config.
static void RenderAdvisor(Config* config, bool nativeVulkan)
{
    using namespace Advisor;
    using Gate = AdvisorPolicy::Gate;
    const auto gate = AdvisorPolicy::CheckConfig(*config, nativeVulkan);
    if (gate == Gate::Hidden)
        return;
    ImGui::SeparatorText(Localization::Tr("NR cost advisor"));
    if (gate != Gate::Ready)
    {
        const char* reason = "";
        switch (gate)
        {
        case Gate::Stage:
            reason = Localization::Tr("Choose the after-upscaler stage to measure NR choices.");
            break;
        case Gate::Adaptive:
            reason = Localization::Tr("Turn off adaptive cadence for a repeatable trial.");
            break;
        case Gate::Periphery:
            reason = Localization::Tr("Turn off peripheral compression before the trial.");
            break;
        case Gate::Hold:
            reason = Localization::Tr("Release the held frame before the trial.");
            break;
        case Gate::TimingDisabled:
            reason = Localization::Tr("GPU timing is needed to measure NR choices.");
            break;
        case Gate::TimingSparse:
            reason = Localization::Tr("The trial needs timing for every NR evaluation.");
            break;
        default:
            break;
        }
        ImGui::TextWrapped("%s", reason);
        if ((gate == Gate::TimingDisabled &&
             ImGui::Button(Localization::Label("Turn on GPU timing###nrAdvisorTiming"))) ||
            (gate == Gate::TimingSparse &&
             ImGui::Button(Localization::Label("Use detailed GPU timing###nrAdvisorTimingInterval"))))
        {
            config->SetDlssNrGpuTimingEnabled(true);
            config->SetDlssNrGpuTimingInterval(1);
        }
        return;
    }
    const auto timing = GpuTiming::GetSnapshot();
    const auto& m = timing.metadata;
    const bool afterRR = std::strcmp(m.stage, "after-rr") == 0;
    const float originalScale = afterRR ? DlssNr::RRWorkingScale() : DlssNr::WorkingScale();
    const uint32_t originalCadence = config->DlssNrCadence.value_or_default();
    const uint32_t hostRoute =
        (static_cast<uint32_t>(::State::Instance().api) << 8) | (config->DlssNrHookMethod.value_or_default() << 16);
    const bool eligible = timing.valid && timing.sampleAgeMs < 1000 && m.evaluationId != 0 &&
                          (afterRR || std::strcmp(m.stage, "after") == 0) && !m.captureActive &&
                          std::isfinite(originalScale) && originalScale >= 0.25f && originalScale <= 2.0f &&
                          std::abs(originalScale - m.workingScale) < 0.001f && originalCadence >= 1 &&
                          originalCadence <= 4;
    static int target = 60;
    const auto trial = AdvisorRuntime::Snapshot();
    const bool running = trial.Active();
    if (running)
    {
        ImGui::TextWrapped(Localization::Tr("Option %u of %u"), static_cast<unsigned>(trial.Index() + 1),
                           static_cast<unsigned>(trial.Total()));
        const bool preparing = trial.Status() == Advisor::State::Settling;
        ImGui::TextUnformatted(Localization::Tr(preparing ? "Preparing the image" : "Measuring frame times"));
        ImGui::Text(preparing ? Localization::Tr("Frames prepared: %u") : Localization::Tr("Samples collected: %u"),
                    static_cast<unsigned>(trial.Count()));
        if (ImGui::Button(Localization::Label("Cancel trial###nrAdvisorCancel")))
            AdvisorRuntime::Cancel(Abort::Cancelled);
    }
    else if (eligible)
    {
        ImGui::SliderInt(MenuLayout::FieldLabel(Localization::Label("Target base FPS###nrAdvisorTarget")), &target, 20,
                         240);
        if (ImGui::Button(Localization::Label("Measure NR choices###nrAdvisorStart")))
            AdvisorRuntime::Start({ originalScale, originalCadence }, target);
        ImGui::TextWrapped("%s",
                           Localization::Tr("Measures cost, not image quality. Keep the scene and camera repeatable."));
        ImGui::TextWrapped("%s", Localization::Tr("Frame generation may be paused while this menu is open."));
        ImGui::TextWrapped("%s", Localization::Tr("Stage and pass count stay unchanged during the trial."));
    }
    else
        ImGui::TextWrapped(
            "%s", Localization::Tr("Waiting for a recent measurement. Keep the game running at the current settings."));

    if (trial.Status() == Advisor::State::Aborted)
        ImGui::TextWrapped("%s", Localization::Tr("Test stopped. Your saved settings are unchanged."));
    if (trial.Results().empty())
        return;
    const auto& context = trial.BoundContext();
    const bool measuredRR = context ? context->afterRR : afterRR;
    const char* scaleKey = measuredRR ? "RRWorkingScale" : "WorkingScale";
    ImGui::Text("%s: %s", Localization::Tr("Scale setting"), scaleKey);
    ImGui::TextWrapped("%s", Localization::Tr("Slow tail: mean of the slowest five percent. The target uses mean base "
                                              "time and a tail limit of 1.5 frame budgets."));
    std::ostringstream report;
    report << Localization::Tr(trial.Status() == Advisor::State::Done      ? "Trial complete"
                               : trial.Status() == Advisor::State::Aborted ? "Trial aborted"
                                                                           : "Trial in progress")
           << "\n";
    report << Localization::Tr("NR cost advisor") << "\n"
           << Localization::Tr("Target base FPS") << ": " << trial.Target() << "\n";
    report << Localization::Tr("Scale setting") << ": " << scaleKey << "\n";
    report << Localization::Tr("Measures cost, not image quality. Keep the scene and camera repeatable.") << "\n";
    report << Localization::Tr("Frame generation may be paused while this menu is open.") << "\n";
    report << Localization::Tr("Slow tail: mean of the slowest five percent. The target uses mean base time and a tail "
                               "limit of 1.5 frame budgets.")
           << "\n";
    report << Localization::Tr("Scale / cadence | GPU median / mean / tail ms | base median / mean / tail ms | frame "
                               "share | model / carried | reason")
           << "\n";
    if (trial.Status() == Advisor::State::Done)
        ImGui::TextUnformatted(Localization::Tr("Measurements complete."));
    ImGui::TextWrapped("%s", Localization::Tr("Option = scale / cadence. GPU is NR time; Base is frame time before "
                                              "generated frames. Share is NR's part of base time."));
    if (ImGui::BeginTable("nrAdvisorResults", 5,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchSame))
    {
        const char* headings[] = { Localization::Tr("Option"), Localization::Tr("Median (ms)"),
                                   Localization::Tr("Mean (ms)"), Localization::Tr("Slowest (ms)"),
                                   Localization::Tr("Share") };
        for (const char* heading : headings)
            ImGui::TableSetupColumn(heading);
        ImGui::TableNextRow();
        for (const char* heading : headings)
        {
            ImGui::TableNextColumn();
            ImGui::TextWrapped("%s", heading);
        }
        for (const auto& result : trial.Results())
        {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextWrapped("%.0f%% / %u", result.settings.scale * 100, result.settings.cadence);
            if (!result.reason.empty())
            {
                ImGui::TableNextColumn();
                ImGui::TextWrapped("%s", Localization::Tr("Refused"));
                continue;
            }
            ImGui::TextUnformatted(Localization::Tr("GPU"));
            ImGui::TableNextColumn();
            ImGui::Text("%.2f", result.medianMs);
            ImGui::TableNextColumn();
            ImGui::Text("%.2f", result.meanMs);
            ImGui::TableNextColumn();
            ImGui::Text("%.2f", result.worst5Ms);
            ImGui::TableNextColumn();
            ImGui::Text("%.1f%%", result.share);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(Localization::Tr("Base"));
            ImGui::TableNextColumn();
            ImGui::Text("%.2f", result.frameMs);
            ImGui::TableNextColumn();
            ImGui::Text("%.2f", result.meanFrameMs);
            ImGui::TableNextColumn();
            ImGui::Text("%.2f", result.frameWorst5Ms);
        }
        ImGui::EndTable();
    }
    for (const auto& result : trial.Results())
        if (result.reason.empty())
            ImGui::TextWrapped(Localization::Tr("%.0f%% / %u: %u model evaluations, %u reused"),
                               result.settings.scale * 100, result.settings.cadence,
                               static_cast<unsigned>(result.modelCount), static_cast<unsigned>(result.carriedCount));
    for (const auto& result : trial.Results())
        if (!result.reason.empty())
            ImGui::TextWrapped("%.0f%% / %u: %s", result.settings.scale * 100, result.settings.cadence,
                               Localization::Tr(result.reason.c_str()));
    for (const auto& result : trial.Results())
        report << result.settings.scale << " / " << result.settings.cadence << " | " << result.medianMs << " / "
               << result.meanMs << " / " << result.worst5Ms << " | " << result.frameMs << " / " << result.meanFrameMs
               << " / " << result.frameWorst5Ms << " | " << result.share << "% | " << result.modelCount << " / "
               << result.carriedCount << " | " << Localization::Tr(result.reason.c_str()) << "\n";
    if (trial.Status() == Advisor::State::Done)
    {
        if (const auto recommended = trial.Recommendation())
        {
            const auto chosen = trial.Results()[*recommended].settings;
            ImGui::Text(Localization::Tr("Measured choice: %.0f%% scale, cadence %u"), chosen.scale * 100,
                        chosen.cadence);
            const bool sameContext =
                eligible && trial.ResultValid() && context && context->afterRR == afterRR &&
                (context->route & ~1u) == hostRoute && context->width == m.outputWidth &&
                context->height == m.outputHeight && context->passes == m.requestedPasses &&
                trial.Results()[0].contract != 0 && trial.Results()[0].contract == m.contractHash &&
                context->original.scale == originalScale && context->original.cadence == originalCadence;
            if (*recommended == 0)
                ImGui::TextWrapped("%s", Localization::Tr("Current settings met the target in this trial."));
            else if (!sameContext)
                ImGui::TextWrapped(
                    "%s", Localization::Tr(
                              "Wait for the original settings to settle, or run a new trial if the context changed."));
            else if (ImGui::Button(Localization::Label("Apply measured choice###nrAdvisorApply")))
            {
                if (chosen.scale != context->original.scale)
                {
                    if (context->afterRR)
                        config->DlssNrRRWorkingScale = chosen.scale;
                    else
                        config->DlssNrWorkingScale = chosen.scale;
                }
                if (chosen.cadence != context->original.cadence)
                    config->DlssNrCadence = chosen.cadence;
            }
        }
        else
            ImGui::TextWrapped("%s", Localization::Tr("No measured choice met the target. No recommendation."));
    }
    if (ImGui::Button(Localization::Label("Copy trial report###nrAdvisorCopy")))
        ImGui::SetClipboardText(report.str().c_str());
}

// A slider that only writes its value when the handle is released.
//
// Some controls -- intensity, the structure and tone strengths -- are read by the model once, when
// the feature is built, so changing one rebuilds the whole feature. Writing on every pixel of a drag
// meant a rebuild per frame, felt as the picture hitching while you scrub. The slider still tracks
// live under the cursor; only the commit that triggers the rebuild waits for release. Cheap controls
// that are just shader constants (detail, colour, paper white) do not use this -- they can afford to
// apply live.
static bool DeferredSlider(const char* label, float* current, float mn, float mx, float def, const char* fmt = "%.2f",
                           bool showReset = true)
{
    static std::unordered_map<ImGuiID, float> pending;
    const ImGuiID id = ImGui::GetID(label);

    auto it = pending.find(id);
    float value = it != pending.end() ? it->second : *current;
    bool changed = false;

    if (ImGui::SliderFloat(MenuLayout::FieldLabel(Localization::Label(label), !showReset), &value, mn, mx, fmt))
        pending[id] = value;

    if (ImGui::IsItemDeactivatedAfterEdit())
    {
        auto committed = pending.find(id);

        if (committed != pending.end())
        {
            *current = std::clamp(committed->second, mn, mx);
            pending.erase(committed);
            changed = true;
        }
    }

    if (!ImGui::IsItemActive())
        pending.erase(id);
    if (!showReset)
        return changed;

    ImGui::SameLine();

    const std::string resetId = std::string("Reset##") + label;
    if (ImGui::SmallButton(Localization::Label(resetId.c_str())))
    {
        *current = def;
        pending.erase(id); // drop any in-flight drag so the reset actually sticks
        changed = true;
    }

    return changed;
}

// Every field is either a sparse override or a live master value, never an implicit copy.
static bool PassFloat(const char* label, std::optional<float>& field, float master, float minimum)
{
    ImGui::PushID(label);
    MenuLayout::AttributeRow row(Localization::Tr(label));
    bool overrideValue = field.has_value();
    bool changed = MenuLayout::Checkbox(Localization::Label("Override###override"), &overrideValue,
                                        Localization::Tr(overrideValue ? "Explicit" : "Inherited"));
    row.Value();
    if (changed)
        field = overrideValue ? std::optional<float>(master) : std::nullopt;
    if (field)
    {
        float value = *field;
        if (DeferredSlider(label, &value, minimum, 2.0f, master, "%.2f", false))
        {
            field = value;
            changed = true;
        }
    }
    else
        ImGui::Text("%.2f", master);
    ImGui::PopID();
    return changed;
}

static bool PassChoice(const char* label, std::optional<uint32_t>& field, uint32_t master, const char* const* names,
                       int count)
{
    ImGui::PushID(label);
    MenuLayout::AttributeRow row(Localization::Tr(label));
    bool overrideValue = field.has_value();
    bool changed = MenuLayout::Checkbox(Localization::Label("Override###override"), &overrideValue,
                                        Localization::Tr(overrideValue ? "Explicit" : "Inherited"));
    row.Value();
    if (changed)
        field = overrideValue ? std::optional<uint32_t>(master) : std::nullopt;
    if (field)
    {
        int value = static_cast<int>(*field);
        if (ImGui::Combo(MenuLayout::FieldLabel(label, true), &value, names, count))
        {
            field = static_cast<uint32_t>(value);
            changed = true;
        }
    }
    else
        ImGui::TextWrapped("%s", names[std::min(master, uint32_t(count - 1))]);
    ImGui::PopID();
    return changed;
}

static void RenderPassControls(Config* config, bool vulkan, bool showIndividualSettings = true)
{
    ImGui::SeparatorText(Localization::Tr("Sequential model passes"));
    if (vulkan || config->DlssNrUseProxy.value_or_default())
    {
        ImGui::TextWrapped(Localization::Tr("This backend uses one pass with master settings. "
                                            "Sequential passes and individual settings are unavailable."));
        return;
    }

    auto snapshot = config->GetDlssNrPassSnapshot();
    int count = static_cast<int>(snapshot.Count);
    if (ImGui::SliderInt(MenuLayout::FieldLabel(Localization::Label("Requested passes###nrPassCount")), &count, 1,
                         static_cast<int>(DlssNr::PassConfig::MaxPasses)))
    {
        // A typed value below one is one, not a wrapped unsigned that bounds to the most passes.
        config->SetDlssNrPassCount(static_cast<uint32_t>(std::max(count, 1)));
        snapshot = config->GetDlssNrPassSnapshot();
    }
    // The cost where the count is chosen (bounded-chain.md, "Ten passes"): every pass is the whole model again, with
    // its own instance and history in video memory. One pass is the plain model and says nothing.
    if (snapshot.Count > 1)
        ImGui::TextDisabled(Localization::Tr("Cost: %ux the model's GPU time and %u model instances in video memory."),
                            snapshot.Count, snapshot.Count);
    const auto completedPasses = DlssNr::ActivePassCount();
    ImGui::Text(completedPasses == 1 ? Localization::Tr("Last evaluation: %u successful model pass")
                                     : Localization::Tr("Last evaluation: %u successful model passes"),
                completedPasses);
    ImGui::TextWrapped("%s", Localization::Tr(DlssNr::MultipassStatus()));
    // A statement, not a control (DEVELOPMENT.md 2.12): what raising the passes without a restart costs, for as long
    // as it costs it, because the status line above moves on.
    if (DlssNr::PreviousModelRetained())
        ImGui::TextWrapped("%s", Localization::Tr("Passes were changed without a restart, so the previous model's "
                                                  "video memory stays in use until the game closes."));
    HelpMarker("Each extra pass processes the previous answer and has its own model history. "
               "Every pass is a full model evaluation: the model's GPU time and video memory grow with the "
               "count, and ten passes cost about ten times one. Extra passes are built one at a time, half a "
               "second apart, and one the adapter's memory budget cannot hold is refused. A failed extra pass "
               "keeps the last successful answer. Requested passes are not proof of completed work; check the "
               "last evaluation and INFO log."
               "\n\nAfter single-pass NR on private D3D12 present lists, enabling this pauses NR while the old "
               "generation retires, then builds fresh tracked resources. After single-pass NR on the upscaler's "
               "output, it switches at once and the previous model's video memory stays in use until the game "
               "closes; when that does not fit, one pass keeps running. If earlier NR ran before the upscaler or "
               "on a bridge's lists, restart the application. An unavailable completion fence keeps NR paused; "
               "Retry cannot supply missing GPU evidence. Unsupported submission paths refuse extra passes.");

    if (!showIndividualSettings)
        return;

    if (snapshot.Count > 1 && DlssNr::PassClampAvailable())
    {
        bool passClamp = config->DlssNrPassClamp.value_or_default();
        if (MenuLayout::Checkbox(Localization::Label("Interpass clamp###nrPassClamp"), &passClamp))
            config->DlssNrPassClamp = passClamp;
        HelpMarker("Before pass N+1 reads pass N's answer, clamps it hue-preservingly against pass N's own input and "
                   "sanitizes NaN/Inf. D3D12 only; off is unchanged.");

        float passFeedback = DlssNr::PassClamp::SanitizeFeedback(config->DlssNrPassFeedback.value_or_default());
        if (ImGui::SliderFloat(MenuLayout::FieldLabel(Localization::Label("Pass feedback###nrPassFeedback")),
                               &passFeedback, 0.0f, 1.0f, "%.2f"))
            config->DlssNrPassFeedback = DlssNr::PassClamp::SanitizeFeedback(passFeedback);
        ImGui::SameLine();
        if (ImGui::SmallButton(Localization::Label("Reset##passFeedback")))
            config->DlssNrPassFeedback = 1.0f;
        HelpMarker("Blends each pass's answer toward that pass's own input before handing it to the next pass "
                   "(1.00 = full answer, 0.00 = pass input unchanged) and sanitizes NaN/Inf. D3D12 only.");
    }

    bool individual = snapshot.Individual;
    if (MenuLayout::Checkbox(Localization::Label("Individual pass settings###nrIndividualPassSettings"), &individual))
        config->SetDlssNrIndividualPassSettings(individual);
    HelpMarker("The Model controls above are the master settings. Unchecked overrides inherit their "
               "current values. Turning individual settings off or reducing the pass count keeps saved edits.");
    if (!individual)
        return;

    static int selected = 1;
    selected = std::clamp(selected, 1, static_cast<int>(snapshot.Count));
    if (snapshot.Count > 1)
        ImGui::SliderInt(MenuLayout::FieldLabel(Localization::Label("Edit pass###nrEditPass")), &selected, 1,
                         static_cast<int>(snapshot.Count));
    else
        ImGui::TextUnformatted(Localization::Tr("Editing pass 1"));
    const uint32_t pass = static_cast<uint32_t>(selected - 1);
    auto sparse = config->GetDlssNrPassOverrides(pass);
    const auto master = config->GetDlssNrMasterSettings();
    ImGui::PushID(selected);
    ImGui::TextUnformatted(
        Localization::Tr("Check a field to set it for this pass; uncheck it to inherit the master value."));
    bool changed = false;
    changed |= PassFloat("Intensity", sparse.Intensity, master.Intensity, 0.0f);
    changed |= PassFloat("Local structure", sparse.LocalStructure, master.LocalStructure, 0.0f);
    changed |= PassFloat("Local tone", sparse.LocalTone, master.LocalTone, 0.0f);
    // Read by the model only with the mask on; see the master slider.
    ImGui::BeginDisabled(!sparse.AutoMask.value_or(master.AutoMask));
    changed |= PassFloat("Skin structure", sparse.SkinStructure, master.SkinStructure, -1.0f);
    ImGui::EndDisabled();
    const char* presets[] = { Localization::Tr("Default"), Localization::Tr("Preset 1"), Localization::Tr("Preset 2"),
                              Localization::Tr("Preset 3") };
    const char* styles[] = { Localization::Tr("Model A (Default)"), Localization::Tr("Model B (Natural)"),
                             Localization::Tr("Model C (Cinematic)") };
    // One weight set means nothing to choose; see the master combo.
    if (DlssNr::ModelLog::ConfigCount() != 1)
        changed |= PassChoice("Model preset", sparse.Preset, master.Preset, presets, IM_ARRAYSIZE(presets));
    changed |= PassChoice("Style", sparse.Style, master.Style, styles, IM_ARRAYSIZE(styles));
    {
        ImGui::PushID("autoMask");
        MenuLayout::AttributeRow row(Localization::Tr("Auto skin mask"));
        bool maskOverride = sparse.AutoMask.has_value();
        if (MenuLayout::Checkbox(Localization::Label("Override auto skin mask###nrMaskOverride"), &maskOverride,
                                 Localization::Tr(maskOverride ? "Explicit" : "Inherited")))
        {
            sparse.AutoMask = maskOverride ? std::optional<bool>(master.AutoMask) : std::nullopt;
            changed = true;
        }
        row.Value();
        if (sparse.AutoMask)
        {
            bool mask = *sparse.AutoMask;
            if (MenuLayout::Checkbox(Localization::Label("Auto skin mask###nrPassMask"), &mask,
                                     Localization::Tr(mask ? "on" : "off")))
            {
                sparse.AutoMask = mask;
                changed = true;
            }
        }
        else
            ImGui::TextUnformatted(Localization::Tr(master.AutoMask ? "on" : "off"));
        ImGui::PopID();
    }
    if (sparse != DlssNrPassSettings {} &&
        ImGui::SmallButton(Localization::Label("Inherit all master settings###nrClearPass")))
    {
        sparse = {};
        changed = true;
    }
    if (changed)
        config->SetDlssNrPassOverrides(pass, sparse);
    ImGui::PopID();
}

// Model cadence (docs/dlssnr/design/model-cadence.md): the model on one frame in N, its edit carried in between. It
// runs after the D3D12 model call; native Vulkan has none, the driver proxy returns before the resolve, and a build
// without its shader cannot run it, so none of them is offered the control -- a cadence saved in the ini that
// does nothing here gets one line saying so instead. The frame-generation opt-in exists only for a cadence
// above 1, and so does the status line.
// The light limiter at any cadence (docs/dlssnr/design/light-limiter.md). It runs on the D3D12 resolve's answer, so
// native Vulkan and the driver proxy have nothing for it to act on, and a build without the cadence shader does not
// carry its bytecode: none of them is offered the control.
static void RenderLightLimiter(Config* config, bool nativeVulkan)
{
    if (nativeVulkan || config->DlssNrUseProxy.value_or_default() || !DlssNr::CadenceAvailable())
        return;

    ImGui::SeparatorText(Localization::Tr("Light stability"));

    const char* limiterNames[] = { Localization::Tr("Off"), Localization::Tr("Whole picture"),
                                   Localization::Tr("By region") };
    int limiter = static_cast<int>(DlssNr::LightLimit::Requested(config->DlssNrLightLimiter.value_or_default()));
    if (ImGui::Combo(MenuLayout::FieldLabel(Localization::Label("Light limiter###nrLightLimiter")), &limiter,
                     limiterNames, IM_ARRAYSIZE(limiterNames)))
        config->DlssNrLightLimiter = static_cast<uint32_t>(std::clamp(limiter, 0, 2));

    HelpMarker("Stops the model's light from breathing. The light of what is shown may move by only a little a second"
               "\nwhile the picture's own light holds still, and is let go the moment the picture itself changes.\n"
               "\nWhole picture: the mean light of the frame, at 1.5 stops a second. By region: each 32 pixel tile"
               "\nat 0.75 stops a second, which also holds a lamp that pulses in one part of the picture; it lets go"
               "\nwhere the content moves fast or the model really changed its mind. The detail finer than a tile is"
               "\nnot held.\n\nOnly what is shown changes, never the model's own history. Costs a texture and three"
               "\nsmall passes a frame while on; off costs nothing. Measure it with \"Measure the light step\" under"
               "\nCompare.");
}

// Detail stability (docs/dlssnr/design/detail-stability.md): the model's edit filtered over time. It runs on the D3D12
// resolve's answer, so native Vulkan and the driver proxy have nothing for it to act on and are not offered the
// control.
static void RenderDetailStability(Config* config, bool nativeVulkan)
{
    if (nativeVulkan || config->DlssNrUseProxy.value_or_default())
        return;

    bool stability = config->DlssNrDetailStability.value_or_default();
    if (MenuLayout::Checkbox(Localization::Label("Detail stability###nrDetailStability"), &stability))
        config->DlssNrDetailStability = stability;

    HelpMarker(
        "Stops fine detail from boiling. The model's edit is filtered over time: last frame's, moved with the"
        "\ngame's motion vectors, is clipped to the range of the current edit around the pixel and thrown away"
        "\nwhere the picture under it changed, then blended with the new one. It is not a blend of old answers:"
        "\nwhere the picture moved, the model's answer is shown as it is.\n\nNeeds the game's depth and motion."
        "\nIt stands down before the upscaler, with a model cadence above 1 and with frame generation. Costs three"
        "\ntextures and a pass a frame while on; off costs nothing. Measure it with \"Measure detail\" under"
        "\nCompare, and look for ghosting behind moving things.");

    if (!stability)
        return;

    float blend = config->DlssNrDetailStabilityBlend.value_or_default();
    if (DeferredSlider("Detail stability blend###nrDetailStabilityBlend", &blend, 0.05f, 1.0f, 0.15f))
        config->DlssNrDetailStabilityBlend = blend;

    HelpMarker(
        "How much of the new frame is let in each frame. At 0.15 the filtered history keeps a weight of 0.85; lower is"
        "\nsteadier and trails more; 1 is no filter.");

    bool hold = config->DlssNrDetailStabilityHold.value_or_default();
    if (MenuLayout::Checkbox(Localization::Label("Hold repeated frames###nrDetailStabilityHold"), &hold))
        config->DlssNrDetailStabilityHold = hold;

    HelpMarker("A frame the game shows twice (30 fps at 60 Hz) is shown exactly as it was the first time instead of the"
               "\nmodel's new opinion of it. Only pixels whose input is exactly the same are held.");
}

// Frame breaks (docs/dlssnr/design/frame-breaks.md): hold the pass off, with a status, when it alternates with the
// game's own frame. The D3D12 pass skips; native Vulkan and the driver proxy never reach it and are not offered the
// control.
static void RenderSkipStandDown(Config* config, bool nativeVulkan)
{
    if (nativeVulkan || config->DlssNrUseProxy.value_or_default())
        return;

    bool standDown = config->DlssNrSkipStandDown.value_or_default();
    if (MenuLayout::Checkbox(Localization::Label("Hold NR off when it alternates###nrSkipStandDown"), &standDown))
        config->DlssNrSkipStandDown = standDown;

    HelpMarker(
        "A frame the pass skips -- a refused recording, a gate that is still settling -- is shown as the game drew"
        "\nit, so a pass that skips every other frame alternates the model's picture with the plain one. With this"
        "\non, three such breaks inside 32 evaluations hold the pass off for one second, with a status, instead of"
        "\nalternating every frame, and the model's history is reset when it resumes. The log counts the"
        "\nalternation either way. Off changes nothing.");
}

static void RenderCadenceControls(Config* config, bool nativeVulkan)
{
    if (nativeVulkan)
        return;

    const uint32_t configured = DlssNr::Cadence::Requested(config->DlssNrCadence.value_or_default());
    const bool proxy = config->DlssNrUseProxy.value_or_default();

    if (proxy || !DlssNr::CadenceAvailable())
    {
        if (configured > 1)
            ImGui::TextDisabled(
                "%s", Localization::Tr(DlssNr::Cadence::Describe(
                          proxy ? DlssNr::Cadence::Reason::DriverProxy : DlssNr::Cadence::Reason::Unavailable, 1)));
        return;
    }

    ImGui::SeparatorText(Localization::Tr("Model cadence"));

    const char* cadenceNames[] = { Localization::Tr("Every frame"), Localization::Tr("Every 2nd frame"),
                                   Localization::Tr("Every 3rd frame"), Localization::Tr("Every 4th frame") };
    int cadence = static_cast<int>(configured) - 1;
    if (ImGui::Combo(MenuLayout::FieldLabel(Localization::Label("Model cadence###nrCadence")), &cadence, cadenceNames,
                     IM_ARRAYSIZE(cadenceNames)))
        config->DlssNrCadence = static_cast<uint32_t>(std::clamp(cadence, 0, 3) + 1);

    HelpMarker("Runs the model on one frame in N and carries its edit along the game's motion onto the frames in"
               "\nbetween. It buys frame rate and costs stability in motion: detail can pop each time the model"
               "\nruns again, and what a moving object uncovers can ghost, or show the plain frame, until then."
               "\nFrame times alternate long and short. A still scene looks as it does with every frame."
               "\n\nIt needs the game's own depth and motion, so it stands down before the upscaler, on frames"
               "\nwithout them, with Hold frame or a capture, and while frame generation is active unless allowed"
               "\nbelow. Off costs nothing.");

    if (configured <= 1)
        return;

    bool adaptive = config->DlssNrCadenceAdaptive.value_or_default();
    if (MenuLayout::Checkbox(Localization::Label("Adapt cadence to motion###nrCadenceAdaptive"), &adaptive))
        config->DlssNrCadenceAdaptive = adaptive;
    HelpMarker(
        "Shortens the interval when motion or rejected carry coverage is high; lengthens after 300 ms of calm."
        "\nCadence above is the maximum. Delayed GPU feedback cannot catch a cut on its first frame."
        "\nRequires a restart when enabled after NR has already run. Missing feedback runs the model every frame."
        "\nExperimental: measured in the moving fixture, not validated in games. Off adds no probe work.");

    // Smoothing (docs/dlssnr/design/cadence-smoothing.md) acts on the cadence's own frames, so it exists only above 1.
    bool smoothing = config->DlssNrCadenceSmoothing.value_or_default();
    if (MenuLayout::Checkbox(Localization::Label("Smooth the model's frames###nrCadenceSmoothing"), &smoothing))
        config->DlssNrCadenceSmoothing = smoothing;

    HelpMarker("Without it, each new answer of the model replaces the carried one on the frame the model runs,"
               "\nand the picture's light steps there every N frames: the pulse. With it, the new answer is walked"
               "\nin from the carried one over the whole interval, in N equal steps, and the mean light of what the"
               "\ncadence shows may move by at most 1.5 stops a second while the frame's own light holds still."
               "\n\nOnly what is shown changes: the stored edit and the model's own history stay as the model made"
               "\nthem. The previous answer stays on screen, fading, for up to N-1 frames longer, which can trail a"
               "\nlittle where things move fast. Measure it with \"Measure the light step\" under Compare.");

    bool withFrameGen = config->DlssNrCadenceWithFrameGen.value_or_default();
    if (MenuLayout::Checkbox(Localization::Label("Allow with frame generation###nrCadenceFrameGen"), &withFrameGen))
        config->DlssNrCadenceWithFrameGen = withFrameGen;

    HelpMarker("Off by default. Frame generation interpolates between frames whose cost alternates, and DLSS-G"
               "\nwas measured unable to pace through that: stutter and flashes that grow with the multiplier and"
               "\nthe cadence. Turn it on to measure it, not to play.");

    ImGui::TextWrapped("%s", Localization::Tr(DlssNr::CadenceStatus()));
}

static void RenderDetailStrength(Config* config)
{
    float transfer = config->DlssNrTransferStrength.value_or_default();
    if (ImGui::SliderFloat(MenuLayout::FieldLabel(Localization::Label("Detail strength")), &transfer, 0.0f, 2.0f,
                           "%.2f"))
        config->DlssNrTransferStrength = transfer;

    ImGui::SameLine();
    if (ImGui::SmallButton(Localization::Label("Reset##detail")))
        config->DlssNrTransferStrength = 1.0f;

    HelpMarker("How far the frame moves toward the model's picture."
               "\n\nThe model's answer is not added to the frame -- it is a complete picture of its"
               "\nown, rescaled so its luminance sits where the original says it should. This"
               "\nblends between the two, so both ends are real pictures and everything between"
               "\nthem is one too."
               "\n\n0 gives back exactly what the upscaler produced. 1 is the model's picture."
               "\n\nAbove 1 carries on past it in the same direction, which is not something the"
               "\nmodel asked for -- use it to see what it is doing, then come back down. This"
               "\nis the control to push if you want more effect: Intensity belongs to the model"
               "\nand it decides what to do with it.");
}

static void RenderModelPreset(Config* config)
{
    const auto master = config->GetDlssNrMasterSettings();
    // The preset picks one of the model's weight sets, and only the model knows how many it has.
    // 310.8 says "1 config(s) available" and falls back to that one whatever is asked, so a combo
    // there edits nothing and still rebuilds the model on every change (DEVELOPMENT.md rule 2).
    // Until the model has said, the control stays as it was.
    if (DlssNr::ModelLog::ConfigCount() == 1)
    {
        ImGui::TextDisabled("%s", Localization::Tr("Model preset: this model has one weight set, so there is "
                                                   "nothing to choose."));
        RenderActiveWeightSet();
    }
    else
    {
        ImGui::TextUnformatted(
            Localization::Tr("Read when the model is built, so a change rebuilds it after a moment."));

        static const char* nrPresetNames[] = { Localization::Label("Default"), Localization::Label("Preset 1"),
                                               Localization::Label("Preset 2"), Localization::Label("Preset 3") };
        int preset = (int) master.Preset;
        if (ImGui::Combo(MenuLayout::FieldLabel(Localization::Label("Model preset")), &preset, nrPresetNames,
                         IM_ARRAYSIZE(nrPresetNames)))
            config->SetDlssNrMasterSetting(&Config::DlssNrPreset, (uint32_t) preset);

        HelpMarker("Default leaves the choice to the model."
                   "\n\nNot the same scale as the super resolution or ray reconstruction presets --"
                   "\nthe same number means something different here."
                   "\n\n310.9.16 carries two weight sets: Preset 1 is the original September model,"
                   "\nPreset 2 the smaller October one, and Default (or any other number) falls back"
                   "\nto Preset 2. The line below is what the model says it built.");

        RenderActiveWeightSet();
    }
}

// The final floor also applies to present buffers and replace curves.
static void RenderDarkeningFloor(Config* config, bool nativeVulkan)
{
    if (!nativeVulkan && config->DlssNrUseProxy.value_or_default())
        return;
    float minimum = DlssNr::MinimumRatio(config->DlssNrMinRatio.value_or_default());
    if (ImGui::SliderFloat(MenuLayout::FieldLabel(Localization::Label("Minimum brightness")), &minimum, 0.0f, 1.0f,
                           "%.2fx"))
        config->DlssNrMinRatio = DlssNr::MinimumRatio(minimum);
    ImGui::SameLine();
    if (ImGui::SmallButton(Localization::Label("Reset##minRatio")))
        config->DlssNrMinRatio = 0.0f;
    HelpMarker("Final luminance relative to the original frame: 0.75 keeps at least 75 percent."
               "\nApplied once, after composition, including replace curves. 0 is off."
               "\nRestores darkened pixels toward the original; does not cap individual channels."
               "\nHDR uses linear buffer luminance; passthrough uses already-tone-mapped RGB."
               "\nLater game processing and temporal stabilization are outside this limit.");
}

// docs/dlssnr/design/looks.md: one click writes a named set of appearance values into the existing keys. Not a
// setting of its own -- the selector reads which look the current values are, or Custom.
static void RenderLooks(Config* config)
{
    namespace L = DlssNr::Looks;
    const auto master = config->GetDlssNrMasterSettings();
    const L::Values current { master.Intensity,
                              master.Style,
                              master.LocalStructure,
                              master.LocalTone,
                              master.SkinStructure,
                              master.AutoMask,
                              config->DlssNrColourStrength.value_or_default(),
                              config->DlssNrTransferStrength.value_or_default() };
    const int active = L::Find(current);
    const char* preview = active >= 0 ? Localization::Label(L::kLooks[active].Name) : Localization::Label("Custom");
    if (ImGui::BeginCombo(Localization::Label("Look###nrLook"), preview))
    {
        for (size_t i = 0; i < L::kLooks.size(); ++i)
        {
            const auto& look = L::kLooks[i];
            if (ImGui::Selectable(Localization::Label(look.Name), active == static_cast<int>(i)))
            {
                const auto& v = look.Value;
                config->SetDlssNrMasterSetting(&Config::DlssNrIntensity, v.Intensity);
                config->SetDlssNrMasterSetting(&Config::DlssNrStyle, v.Style);
                config->SetDlssNrMasterSetting(&Config::DlssNrLocalStructure, v.LocalStructure);
                config->SetDlssNrMasterSetting(&Config::DlssNrLocalTone, v.LocalTone);
                config->SetDlssNrMasterSetting(&Config::DlssNrSkinStructure, v.SkinStructure);
                config->SetDlssNrMasterSetting(&Config::DlssNrAutoMask, v.AutoMask);
                config->DlssNrColourStrength = v.ColourStrength;
                config->DlssNrTransferStrength = v.DetailStrength;
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", Localization::Tr(look.Help));
        }
        ImGui::EndCombo();
    }
    HelpMarker("A starting point for how NR looks, in one click: it sets the model's style and"
               "\nstrengths and the colour and detail strength, and every control still shows and"
               "\nedits what it set. Custom means the current values are not one of these."
               "\n\nPerformance settings (resolution, passes, cadence) and exposure are left alone."
               "\nWith individual pass settings on, a pass's own overrides still win for that pass.");
}

// Returns true when the simple view consumed the panel; full view continues at Processing route below.
static bool RenderSimpleView(Config* config, bool nativeVulkan, float menuResScale)
{
    bool showAll = config->DlssNrShowAllSettings.value_or_default();
    if (showAll)
    {
        if (MenuLayout::Checkbox(Localization::Label("Show all settings"), &showAll))
            config->DlssNrShowAllSettings = showAll;
        return !showAll;
    }

    ImGui::PushItemWidth(220.0f * menuResScale);
    RenderLooks(config);
    RenderDetailStrength(config);
    ImGui::PopItemWidth();
    ImGui::Spacing();
    RenderComparison(config, nativeVulkan);
    ImGui::Spacing();
    if (MenuLayout::Checkbox(Localization::Label("Show all settings"), &showAll))
        config->DlssNrShowAllSettings = showAll;
    HelpMarker("Show the full Neural Rendering panel. Hidden settings stay active and unchanged.");
    // A view change takes effect next frame: never draw both sets of controls in this frame.
    return true;
}

static void RenderDejitterControl(Config* config, bool nativeVulkan)
{
    if (nativeVulkan || !DlssNr::DejitterAvailable())
        return;

    bool dejitter = config->DlssNrDejitterMotionVectors.value_or_default();
    if (MenuLayout::Checkbox(Localization::Label("De-jitter motion vectors###nrDejitterMvs"), &dejitter))
        config->DlssNrDejitterMotionVectors = dejitter;
    HelpMarker("When the game supplies render-resolution jittered motion vectors, removes the camera jitter step since "
               "the last render frame before NR reads them. Aimed at fine detail shimmer after DLSS Super Resolution. "
               "Resets on cuts, skipped frames and size changes. D3D12 only; native Vulkan is not covered. Off is "
               "unchanged.");
}

// Post-NR picture adjustments (docs/dlssnr/design/post-adjust.md): a display colour grade over the composed output.
// D3D12 only (native Vulkan has nothing for it to act on); the build without the shader offers nothing. Every control
// at 0 is no adjustment at all, so the defaults change nothing.
static void RenderPostAdjust(Config* config, bool nativeVulkan)
{
    if (nativeVulkan || !DlssNr::PostAdjustAvailable())
        return;

    ImGui::SeparatorText(Localization::Tr("Picture adjustments"));

    const auto slider = [](const char* label, float& value, float mn, float mx)
    { return ImGui::SliderFloat(MenuLayout::FieldLabel(Localization::Label(label)), &value, mn, mx, "%.2f"); };

    float exposure = config->DlssNrPostExposure.value_or_default();
    if (slider("Exposure (EV)###nrPostExposure", exposure, -DlssNr::PostAdjust::kExposureMax,
               DlssNr::PostAdjust::kExposureMax))
        config->DlssNrPostExposure = DlssNr::PostAdjust::Clamp({ exposure, 0, 0, 0, 0, 0, 0, 0 }).Exposure;

    float brightness = config->DlssNrPostBrightness.value_or_default();
    if (slider("Brightness###nrPostBrightness", brightness, -1.0f, 1.0f))
        config->DlssNrPostBrightness = DlssNr::PostAdjust::Clamp({ 0, brightness, 0, 0, 0, 0, 0, 0 }).Brightness;

    float gamma = config->DlssNrPostGamma.value_or_default();
    if (slider("Gamma###nrPostGamma", gamma, -1.0f, 1.0f))
        config->DlssNrPostGamma = DlssNr::PostAdjust::Clamp({ 0, 0, gamma, 0, 0, 0, 0, 0 }).Gamma;

    float blacks = config->DlssNrPostBlacks.value_or_default();
    if (slider("Blacks###nrPostBlacks", blacks, -1.0f, 1.0f))
        config->DlssNrPostBlacks = DlssNr::PostAdjust::Clamp({ 0, 0, 0, blacks, 0, 0, 0, 0 }).Blacks;

    float whites = config->DlssNrPostWhites.value_or_default();
    if (slider("Whites###nrPostWhites", whites, -1.0f, 1.0f))
        config->DlssNrPostWhites = DlssNr::PostAdjust::Clamp({ 0, 0, 0, 0, whites, 0, 0, 0 }).Whites;

    float contrast = config->DlssNrPostContrast.value_or_default();
    if (slider("Contrast###nrPostContrast", contrast, -1.0f, 1.0f))
        config->DlssNrPostContrast = DlssNr::PostAdjust::Clamp({ 0, 0, 0, 0, 0, contrast, 0, 0 }).Contrast;

    float temperature = config->DlssNrPostTemperature.value_or_default();
    if (slider("Temperature###nrPostTemperature", temperature, -1.0f, 1.0f))
        config->DlssNrPostTemperature = DlssNr::PostAdjust::Clamp({ 0, 0, 0, 0, 0, 0, temperature, 0 }).Temperature;

    float saturation = config->DlssNrPostSaturation.value_or_default();
    if (slider("Saturation###nrPostSaturation", saturation, -1.0f, 1.0f))
        config->DlssNrPostSaturation = DlssNr::PostAdjust::Clamp({ 0, 0, 0, 0, 0, 0, 0, saturation }).Saturation;

    HelpMarker("A display colour grade over Neural Rendering's composed output: exposure (EV), brightness, gamma, "
               "blacks, whites, contrast, temperature and saturation, applied in that order, hue kept and highlights "
               "capped at white. All at 0 is no adjustment at all. D3D12 only.");
}

void RenderMenu(Config* config, float menuResScale)
{

    // DLSS Neural Rendering -----------------------------
    ImGui::Spacing();
    // Open by default: since the menu redesign this panel has a tab of its own, and a tab that opens on
    // a single closed header is one click for nothing
    if (auto ch = ScopedCollapsingHeader(Localization::Label("DLSS Neural Rendering"), ImGuiTreeNodeFlags_DefaultOpen);
        ch.IsHeaderOpen())
    {
        ScopedIndent indent {};
        MenuLayout::WrapText wrap;
        ImGui::Spacing();

        // Below NR's minimum NVIDIA driver NR is off for this session (DlssNr_DriverGate.h, DLSS Unlocked #60): the
        // checkbox stays visible, disabled, under the line that says why.
        const bool driverBlocked = DlssNr::DriverGate::Blocked();
        if (driverBlocked)
        {
            const auto version = DlssNr::DriverGate::DetectedVersion();
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.75f, 0.3f, 1.0f));
            ImGui::TextWrapped(
                Localization::Tr("Neural Rendering is off for this session: it needs NVIDIA driver %s or "
                                 "newer (%s or newer recommended), and this one is %s. Your settings "
                                 "are unchanged."),
                DlssNr::DriverGate::FormatVersion(DlssNr::DriverGate::kMinimumWindowsDriver).c_str(),
                DlssNr::DriverGate::FormatVersion(DlssNr::DriverGate::kRecommendedWindowsDriver).c_str(),
                DlssNr::DriverGate::FormatVersion(version).c_str());
            ImGui::PopStyleColor();
        }

        bool enabled = config->DlssNrEnabled.value_or_default();
        ImGui::BeginDisabled(driverBlocked);
        if (MenuLayout::Checkbox(Localization::Label("Enable Neural Rendering"), &enabled) && !driverBlocked)
        {
            // On is the same statement as the session guard's "Enable anyway" (it only sets the value when the guard
            // has nothing standing), so its notice does not outlive the checkbox.
            if (enabled)
                SessionGuardEnableAnyway();
            else
                config->DlssNrEnabled = false;
        }
        ImGui::EndDisabled();

        HelpMarker("Synthesises detail in the upscaler's output, before frame generation sees it."
                   "\n\nNeeds two similarly named files beside OptiScaler, one character apart:"
                   "\n  nvngx_dlssnr.dll       NVIDIA's model (~165 MB) -- you supply it"
                   "\n  nvngx.dll_dlssnr.dll   the forwarder (~115 KB) -- ships in this package"
                   "\nUndocumented and driven directly, so none of this is officially supported.");

        // The session guard's word, only while it has one (docs/dlssnr/design/session-guard.md). Off is for this
        // session: the ini keeps what the user chose, and the button is the one-click way back.
        if (const auto guard = SessionGuardNotice(); guard.action != SessionGuard::Action::None)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.75f, 0.3f, 1.0f));
            if (guard.action == SessionGuard::Action::Disable)
                ImGui::TextWrapped(
                    "%s", Localization::Tr("Neural Rendering is off for this session. Your settings are unchanged."));
            ImGui::TextWrapped("%s", Localization::Tr(SessionGuardReasonText(guard)));
            ImGui::PopStyleColor();

            // The numbers behind it, dimmed: how the session ended and how long the model had run. A standing block
            // carries none.
            if (config->DlssNrShowAllSettings.value_or_default())
            {
                switch (guard.end)
                {
                case SessionGuard::End::Crashed:
                    ImGui::TextDisabled(Localization::Tr("Exception 0x%08X after the model had run for %lld s."),
                                        guard.code, (long long) guard.ranSeconds);
                    break;
                case SessionGuard::End::ExitCode:
                    ImGui::TextDisabled(Localization::Tr("Exit code %u after the model had run for %lld s."),
                                        guard.code, (long long) guard.ranSeconds);
                    break;
                case SessionGuard::End::Vanished:
                case SessionGuard::End::DeviceRemoved:
                    ImGui::TextDisabled(Localization::Tr("The model had run for %lld s."),
                                        (long long) guard.ranSeconds);
                    break;
                default:
                    break;
                }
            }

            if (guard.action == SessionGuard::Action::Disable && !driverBlocked &&
                ImGui::SmallButton(Localization::Label("Enable anyway")))
            {
                SessionGuardEnableAnyway();
                enabled = true;
            }
        }

        // Either backend. The two keep separate state, and on a native Vulkan game the D3D12 side
        // is never touched -- so asking only that one reports "waiting for the upscaler" over a pass
        // that is demonstrably running.
        const bool vulkan = DlssNr::IsRunningVk();

        // A D3D11 game whose DLSS runs natively, where the pass cannot follow it
        // (docs/dlssnr/design/dx11-native-dlss-guides.md, step 1). "Waiting for the upscaler" would be waiting
        // for something that is not coming, so this line says why instead, and names the route that carries NR.
        const auto routeReport = enabled ? DlssNr::Dx11RouteReport() : DlssNr::Dx11Route::Report::None;
        const char* routeNotice = DlssNr::Dx11Route::ReportText(routeReport);
        if (const char* scene = DlssNr::NativeDx11SceneStatus())
            routeNotice = scene;

        // Turning the pass off does not release the model, so the feature handle stays alive and
        // IsRunning keeps answering yes. Reporting a cost from that was wrong in the way that matters
        // most: the toggle is how anyone A/Bs this, so the one moment the number is read is the one
        // moment it describes the frame before last.
        if (!enabled)
        {
            if (!driverBlocked)
                ImGui::TextDisabled(
                    "%s", config->DlssNrShowAllSettings.value_or_default()
                              ? Localization::Tr("Off. The model stays loaded, so turning this back on is immediate.")
                              : Localization::Tr("Off"));
        }
        else if (!DlssNr::IsRunning() && !vulkan)
        {
            const char* reason = DlssNr::FailureReason();

            if (reason[0] != 0)
            {
                ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.35f, 1.0f), Localization::Tr("Off for this session: %s."),
                                   Localization::Tr(reason));
                // Not after the driver gate's refusal: a retry would be refused the same way.
                if (!DlssNr::DriverGate::Refuses())
                {
                    if (ImGui::SmallButton(Localization::Label("Retry")))
                        DlssNr::RetryAfterFailure();
                }
            }
            else if (enabled && routeNotice == nullptr)
                ImGui::TextUnformatted(Localization::Tr("Waiting for the upscaler to run."));
        }
        else
        {
            // Native Vulkan retains its explicitly unconfirmed legacy timer. D3D12 measurements
            // belong to the separate panel below, which can show sample age and provenance.
            const auto ms = vulkan ? DlssNr::LastGpuTimeVk() : std::nullopt;

            // With "Apply the model" off the pass STILL RUNS (so Hold-frame A/B can toggle its edit on
            // a frozen frame) -- it only outputs the clean frame. So the cost is real, and saying so
            // stops the reading looking like a bug. Enable Neural Rendering off is what zeroes it.
            const char* runSuffix =
                !config->DlssNrApplyModel.value_or_default() ? Localization::Tr("  (model running, edit hidden)") : "";

            if (!config->DlssNrShowAllSettings.value_or_default())
                ImGui::TextColored(ImVec4(0.4f, 0.9f, 0.5f, 1.0f), Localization::Tr("Running.%s"), runSuffix);
            else if (ms.has_value())
                ImGui::TextColored(ImVec4(0.4f, 0.9f, 0.5f, 1.0f),
                                   Localization::Tr("Running%s - legacy timer %.2f ms (unconfirmed)%s"),
                                   vulkan ? Localization::Tr(" natively on Vulkan") : "", ms.value(), runSuffix);
            else if (vulkan)
                // Measured but not yet read: the first few frames are still in the query ring.
                ImGui::TextColored(ImVec4(0.4f, 0.9f, 0.5f, 1.0f),
                                   Localization::Tr("Running natively on Vulkan - %llu frames%s"), DlssNr::FramesVk(),
                                   runSuffix);
            else
                ImGui::TextColored(ImVec4(0.4f, 0.9f, 0.5f, 1.0f), Localization::Tr("Running.%s"), runSuffix);

            if (config->DlssNrShowAllSettings.value_or_default())
            {
                // The model's own count of what this path's build holds (model-vram-stats.md); a statement, shown only
                // when the model gave one.
                if (const auto vram = vulkan ? DlssNr::ModelVramBytesVk() : DlssNr::ModelVramBytes(); vram.has_value())
                {
                    ImGui::SameLine();
                    ImGui::TextDisabled(Localization::Tr("(model: %llu MiB)"), DlssNr::ModelStats::RoundedMiB(*vram));
                }

                ImGui::SameLine();
                ImGui::TextDisabled(Localization::Tr("(?)"));
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip(Localization::Tr("The native Vulkan timer is legacy and is not fence-confirmed."
                                                       "\nFor D3D12, use the separate Fence-confirmed GPU timing panel."
                                                       "\nA historical sample is not the current frame's cost."));
            }
        }

        if (routeNotice != nullptr)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.75f, 0.3f, 1.0f));
            ImGui::TextWrapped("%s", Localization::Tr(routeNotice));
            ImGui::PopStyleColor();
        }

        // The game runs its own NR through Streamline and every route stands down for it (DlssNr_SlNativeNr.h,
        // docs/dlssnr/design/streamline-native-nr.md). A statement, never a control: the game's NR is its own setting.
        if (enabled && DlssNr::SlNativeNr::Instance().Active())
        {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.75f, 0.3f, 1.0f));
            ImGui::TextWrapped("%s", Localization::Tr(DlssNr::SlNativeNr::kMenuLine));
            ImGui::PopStyleColor();
        }

        // NR's confirmed GPU cost stayed above the frame budget (DlssNr_CostAlert.h, docs/dlssnr/design/nr-cost-alert.md).
        // A statement plus a Dismiss button: one notice per session (or until the settings change), never a control
        // that lowers anything on its own.
        if (CostAlertShown())
        {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.75f, 0.3f, 1.0f));
            ImGui::TextWrapped("%s", Localization::Tr(CostAlert::kNoticeText));
            ImGui::PopStyleColor();
            if (ImGui::SmallButton(Localization::Label("Dismiss###nrCostAlertDismiss")))
                CostAlertDismiss();
        }

        // What the game profile set at start-up, so a key the ini does not show is not a mystery.
        if (const std::string profile = DlssNr::GameProfiles::Summary();
            config->DlssNrShowAllSettings.value_or_default() && !profile.empty())
        {
            ImGui::TextWrapped("%s %s", Localization::Tr("Game profile:"), profile.c_str());
            HelpMarker("Keys this game needs before Neural Rendering can run in it, applied when the game started,"
                       "\nonly where OptiScaler.ini leaves them on auto, and never written back to it. A value"
                       "\nyou set in the ini always wins. [DlssNr] GameProfiles=false turns this off.");
        }

        // Runtime activity alone cannot identify a native Vulkan backend before its first NR frame.
        const auto& state = State::Instance();
        const bool nativeVulkan =
            vulkan || (state.api == API::Vulkan && (!state.currentFeature || !state.currentFeature->IsWithDx12()));

        // Keep cancellation reachable even if a saved view preference changes during a trial.
        if (AdvisorRuntime::Active())
        {
            RenderAdvisor(config, nativeVulkan);
            return;
        }
        if (RenderSimpleView(config, nativeVulkan, menuResScale))
            return;

        RenderComparison(config, nativeVulkan);

        // The toggle can be bound to a key, and nobody would think to look for it under Keybinds
        // unless told. Dimmed, because it is a note rather than a setting.
        ImGui::TextDisabled(Localization::Tr("A key can toggle NR; assign it in Keybinds."));

        RenderDiagnosticExport(config);
        RenderAdvisor(config, nativeVulkan);
        if (AdvisorRuntime::Active())
            return;

        ImGui::Spacing();
        ImGui::SeparatorText(Localization::Tr("Processing route"));

        {
            const bool vkOnly = DlssNr::IsRunningVk();

            if (vkOnly)
                ImGui::BeginDisabled();

            static const char* hookMethodNames[] = { Localization::Label("Auto"), Localization::Label("Upscaled"),
                                                     Localization::Label("Present") };
            int hookMethod = (int) config->DlssNrHookMethod.value_or_default();
            if (hookMethod < 0 || hookMethod > 2)
                hookMethod = 1;

            if (ImGui::Combo(MenuLayout::FieldLabel(Localization::Label("Hook method")), &hookMethod, hookMethodNames,
                             IM_ARRAYSIZE(hookMethodNames)))
                config->DlssNrHookMethod = (uint32_t) hookMethod;

            if (vkOnly)
                ImGui::EndDisabled();

            HelpMarker("Where the pass runs, and what it runs on.\n\nAuto: the swapchain backbuffer, as soon "
                       "as the game's upscaler has handed over its depth and motion; the upscaler's "
                       "output until then.\n\nUpscaled: in place, immediately after the game's upscaler "
                       "has written its output. That output is linear and un-tonemapped, so the Colour "
                       "section below must map it into something the model recognises -- the paper "
                       "white is where a game that moves its exposure makes itself felt.\n\nPresent: at "
                       "the moment of present, on the swapchain's backbuffer -- the frame the game has "
                       "finished and tone-mapped, which is exactly the kind of picture the model was "
                       "trained on. There is nothing to divide and no white point to find, and with "
                       "frame generation the base frame is enhanced before the generated frames are "
                       "made from it. This is how the ReShade implementations run it, and the one a "
                       "title like KCD2 wants.\n\nA native Vulkan game ignores this. When the upscaler "
                       "runs through OptiScaler's D3D12 bridge (a Vulkan or D3D11 game) there is no "
                       "D3D12 present hook: Auto stays on the upscaler's output and Present runs "
                       "nothing, except on a D3D11 game, where Present hosts the pass on the bridge's "
                       "swapchain and takes effect after a restart.");

            if (hookMethod == 2)
            {
                bool requireDlss = config->DlssNrRequireDlss.value_or_default();
                if (MenuLayout::Checkbox(Localization::Label("Require DLSS temporal inputs"), &requireDlss))
                    config->DlssNrRequireDlss = requireDlss;

                HelpMarker("Present needs the game's depth and motion to reproject its history, and uses "
                           "them only on the frame they were captured for. With this on, a frame that "
                           "has none -- none captured yet, or one that cannot be shown to be its own -- "
                           "is shown as the game rendered it. With it off, the pass runs on dummy "
                           "temporals -- constant depth, no motion -- and treats the scene as standing "
                           "still, which is right for a title whose upscaler is not DLSS.");

                bool synthMotion = config->DlssNrSynthMotion.value_or_default();
                if (MenuLayout::Checkbox(Localization::Label("Synthesized motion"), &synthMotion))
                    config->DlssNrSynthMotion = synthMotion;

                HelpMarker("Experimental. Only for frames with no motion from the game (no upscaler to take "
                           "it from). Instead of telling the model nothing moved, the motion is estimated "
                           "from this frame and the last, so its history follows a moving camera rather "
                           "than ghosting behind it. The estimate is coarse at thin edges and text and "
                           "costs a little GPU time; depth stays constant. \"No history without motion\" "
                           "below no longer applies to a frame that has it.");

                bool uiProtection = config->DlssNrUiProtection.value_or_default();
                if (MenuLayout::Checkbox(Localization::Label("Protect the HUD"), &uiProtection))
                    config->DlssNrUiProtection = uiProtection;

                HelpMarker("Experimental. Pixels that stay exactly the same while the scene around them moves "
                           "are taken for interface and handed back untouched through the model's own UI "
                           "correction, so text and HUD lines stay crisp. A HUD is only found once the camera "
                           "has moved behind it, and it stays protected for about a second and a half after "
                           "the scene stops. A still, detailed patch next to motion can be taken for HUD; it "
                           "is then shown as the game drew it.");

                bool zeroGuideReset = config->DlssNrZeroGuideReset.value_or_default();
                if (MenuLayout::Checkbox(Localization::Label("No history without motion"), &zeroGuideReset))
                    config->DlssNrZeroGuideReset = zeroGuideReset;

                HelpMarker("Only for frames that run on dummy temporals. The model is told nothing moved, "
                           "so a moving camera leaves ghosts and doubled edges where things used to be. "
                           "On, it starts its history over every frame: no ghosts, but none of its "
                           "temporal smoothing either. Frames with the game's own depth and motion "
                           "are not affected.");
            }

            if (hookMethod != 1)
            {
                bool presentSync =
                    config->DlssNrPresentSync.value_or(DlssNr::g_presentSyncWaits.load(std::memory_order_relaxed));
                if (MenuLayout::Checkbox(Localization::Label("Present sync"), &presentSync))
                    config->DlssNrPresentSync = presentSync;

                HelpMarker("Waits for the backbuffer write-back to finish before the flip. Frame "
                           "generation needs it: without it a paced flip can show an unfinished picture. "
                           "Left on auto it waits only when frame generation could be involved, because "
                           "otherwise the wait just holds the game back. Ticking or unticking this box "
                           "forces it either way.");
            }

            // "upscaled: active on the upscaler's output" is not true of native D3D11 DLSS, which the pass cannot
            // follow; the route line above says so, and this one would contradict it.
            if (!vkOnly && routeReport != DlssNr::Dx11Route::Report::NoPass)
            {
                const char* status = DlssNr::HookStatus();
                // Amber when Present declined under the game's DLSS-G: the pass the user asked for is not running.
                if (status != nullptr && status[0] != '\0' && DlssNr::PresentBoundary::g_lastDeclined.load())
                    ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.3f, 1.0f), "%s", status);
                else if (status != nullptr && status[0] != '\0')
                    ImGui::TextUnformatted(status);

                // The guides the present route ran on over the last second, and what the identity rules refused
                // (present-real-guides.md, step 1). Read-only, and only while a present host is deciding: not on the
                // upscaled route (HookMethod=1, Auto's), unless a D3D11 bridge host built at HookMethod=2 still runs,
                // and not with the pass off.
                const std::string guides = DlssNr::PresentGuidesLine();
                if (!guides.empty())
                    ImGui::TextWrapped("%s", guides.c_str());
            }
        }

        ImGui::Spacing();
        ImGui::PushItemWidth(220.0f * menuResScale);

        // Native Vulkan uses strict Stage-1 admission; keep requested placement distinct from successful work.
        if (vulkan)
        {
            if (config->DlssNrStage.value_or_default() == 1)
            {
                ImGui::TextDisabled(Localization::Tr("Stage: before the upscaler requested (native Vulkan)"));
                HelpMarker("Experimental native Vulkan NGX input route. Unsupported inputs keep the original Color;"
                           "\nthere is no after-upscale NR fallback. One outstanding recording is admitted."
                           "\nRequires startup opt-in, proven layouts/ownership and an unchanged ready generation."
                           "\nRebuilds and missing evidence skip NR. DOOM Eternal validation is still pending.");
            }
            else
                ImGui::TextDisabled(Localization::Tr("Stage: after the upscaler (native Vulkan)"));
        }
        else if (config->DlssNrHookMethod.value_or_default() == 2)
        {
            ImGui::TextDisabled(Localization::Tr("Stage: swapchain present (bypasses upscaler stages)"));
        }
        else
        {
            static const char* stageNames[] = { Localization::Label("After the upscaler"),
                                                Localization::Label("Before the upscaler (experimental)") };
            int stage = config->DlssNrStage.value_or_default() == 1 ? 1 : 0;
            if (ImGui::Combo(MenuLayout::FieldLabel(Localization::Label("Stage")), &stage, stageNames,
                             IM_ARRAYSIZE(stageNames)))
            {
                config->DlssNrStage = static_cast<uint32_t>(stage);
                DlssNr::RetryAfterFailure();
            }
            HelpMarker("Before: runs Neural Rendering on the game's render-resolution color, then"
                       "\nupscales the edited copy. This may reduce GPU cost, but can introduce shimmer"
                       "\nand unstable detail on moving edges. Compare the picture in motion."
                       "\n\nExperimental on D3D12 and the D3D12 bridges. Ray reconstruction, Hold frame,"
                       "\nthe driver proxy, and unsupported inputs use the after-upscale path."
                       "\nChanging render dimensions pauses NR until they stay stable for 500 ms."
                       "\nThe original game color is used while the model is being built or skipped.");
            if (enabled && stage == 1)
                ImGui::TextWrapped(Localization::Tr("%s"), Localization::Tr(DlssNr::BeforeUpscaleStatus()));

            bool applyAfterRR = config->DlssNrApplyAfterRR.value_or_default();
            if (MenuLayout::Checkbox(Localization::Label("Apply after Ray Reconstruction###nrApplyAfterRR"),
                                     &applyAfterRR))
                config->DlssNrApplyAfterRR = applyAfterRR;

            HelpMarker("Runs Neural Rendering over native Ray Reconstruction (DLSSD) output."
                       "\n\nDisabled by default: Ray Reconstruction already synthesizes denoised output."
                       "\nEnable if you want to run DLSS-NR over the final RR result at configured scale.");

            if (applyAfterRR)
            {
                // Ticking the box is not the same as being on the route, and the two controls below
                // only govern when the route is actually taken -- the code that chooses reads
                // frame.AfterRayReconstruction, not this checkbox (shaders/dlssnr/DlssNr_Dx12.cpp:2344).
                // In a title running without ray reconstruction these read live, accept any value, and
                // change nothing, while "Model resolution" further down is the one in charge. That
                // asymmetry cost a session: an ini with RRWorkingScale=0.50 produced 209 samples at
                // scale 1.0 and the only way to see why was to read the stage out of the log. The
                // opposite case already greys its slider and says so; say so here too.
                // The observed route, not the built feature. RunningAfterRayReconstruction() only
                // becomes true after a feature is created successfully, while the working resolution
                // is chosen from the frame's route before that -- so a creation that failed for an
                // excessive scale would leave that flag false, and greying these out would block the
                // one control that could recover it.
                const bool onRrRoute = DlssNr::ObservedRayReconstructionRoute();

                if (!onRrRoute)
                {
                    ImGui::TextDisabled(Localization::Tr(
                        "Not on this route right now: the game is not running Ray Reconstruction, so "
                        "\"Model resolution\" below is what governs. These two take effect if it starts."));
                    ImGui::BeginDisabled();
                }

                int rrPasses = static_cast<int>(config->DlssNrRRPasses.value_or_default());
                if (ImGui::SliderInt(MenuLayout::FieldLabel(Localization::Label("RR Passes###nrRRPasses")), &rrPasses,
                                     1, 3))
                    config->DlssNrRRPasses = static_cast<unsigned int>(std::clamp(rrPasses, 1, 3));

                // The engine clamps this to 0.25..2.0, the same range the after-upscale slider offers;
                // stopping the control at 1.0 hid half of what the route accepts. Above 1 the model
                // supersamples -- its input is enlarged, denoised, and sampled back down -- so it buys
                // edge stability, not detail, and the cost grows with the area.
                //
                // The commit waits for the drag to end, for the same reason the after-upscale slider
                // below does: every distinct value is a different working size, and a different
                // working size tears down the scratch textures and rebuilds the model. This one was
                // left writing on each pixel of the drag, and a Cyberpunk log shows exactly the
                // symptom that lesson was learned from -- "working resolution is settling (500 ms);
                // no model reconstruction" while the scale moved. The slider still reads live; only
                // the commit waits.
                static float pendingRrScale = -1.0f;

                // What the route will use, as with "Model resolution" below: auto depends on the GPU.
                const bool autoRrScale = !config->DlssNrRRWorkingScale.has_value();
                float rrScale = pendingRrScale >= 0.0f ? pendingRrScale : DlssNr::RRWorkingScale();

                if (ImGui::SliderFloat(
                        MenuLayout::FieldLabel(Localization::Label("RR Working scale###nrRRWorkingScale")), &rrScale,
                        0.25f, 2.0f, autoRrScale && pendingRrScale < 0.0f ? "%.2fx (auto)" : "%.2fx"))
                    pendingRrScale = rrScale;

                if (ImGui::IsItemDeactivatedAfterEdit() && pendingRrScale >= 0.0f)
                {
                    config->DlssNrRRWorkingScale = std::clamp(pendingRrScale, 0.25f, 2.0f);
                    pendingRrScale = -1.0f;
                }

                if (!autoRrScale && pendingRrScale < 0.0f)
                {
                    ImGui::SameLine();

                    if (ImGui::SmallButton(Localization::Label("Auto###nrRRWorkingScaleAuto")))
                        config->DlssNrRRWorkingScale = std::optional<float> {};
                }

                if (rrScale > 1.001f)
                    ImGui::TextDisabled(Localization::Tr(
                        "Above 1x the model supersamples: no new detail, and cost grows with the area. "
                        "Ray Reconstruction already denoises this frame."));

                if (!onRrRoute)
                    ImGui::EndDisabled();
            }
        }

        // Any percentage, rather than a handful of steps somebody chose in advance. The lower bound
        // is 25%: below that the model is working on so little of the picture that its answer no
        // longer survives being enlarged onto it.
        // Applied when the handle is let go, not while it is moving.
        //
        // Every distinct value here is a different working size, and a different working size tears
        // down the scratch textures and rebuilds the model. Writing it on each pixel of a drag meant
        // dozens of rebuilds in a second, which is felt as the whole frame hitching. The slider still
        // reads live; only the commit waits.
        static int pendingScale = -1;

        // What the pass will use, not the key: auto depends on the GPU (DlssNr_WorkingScale.h), and a
        // slider reading 100% while the model ran at 50% would be a control that lies. Until the pass has
        // seen its device, auto reads as 100%.
        const bool autoScale = !config->DlssNrWorkingScale.has_value();
        int scalePercent = pendingScale >= 0 ? pendingScale : (int) lroundf(DlssNr::WorkingScale() * 100.0f);

        // On the ray-reconstruction route the model works at RRWorkingScale, and this slider is not
        // read at all. Leaving it live was worse than hiding it: it moved, it accepted 200%, and the
        // cost did not change, so the only way to find out it governed nothing was to read the log.
        // The route decides, not the ApplyAfterRR checkbox -- ticking that in a title without ray
        // reconstruction leaves this slider in charge.
        if (DlssNr::RunningAfterRayReconstruction())
        {
            ImGui::TextDisabled(Localization::Tr("Model resolution: set by RR Working scale on this route"));
        }
        else
        {
            // With peripheral compression running the model works on a packed input, this scale times the
            // packed extent, and the value says so rather than reading as the model's whole size.
            const bool packedModel = PeripheryRunning(config);
            const char* scaleFormat = autoScale && pendingScale < 0
                                          ? (packedModel ? "%d%% (auto, packed)" : "%d%% (auto)")
                                          : (packedModel ? "%d%% (packed)" : "%d%%");
            if (ImGui::SliderInt(MenuLayout::FieldLabel(Localization::Label("Model resolution")), &scalePercent, 25,
                                 200, scaleFormat))
                pendingScale = scalePercent;

            if (ImGui::IsItemDeactivatedAfterEdit() && pendingScale >= 0)
            {
                config->DlssNrWorkingScale = std::clamp(pendingScale, 25, 200) / 100.0f;
                pendingScale = -1;
            }

            // The way back to auto, once the slider has been moved. Only while there is a set value to
            // clear: auto means something different per GPU, so it is not just another percentage.
            if (!autoScale && pendingScale < 0)
            {
                ImGui::SameLine();

                if (ImGui::SmallButton(Localization::Label("Auto###nrWorkingScaleAuto")))
                    config->DlssNrWorkingScale = std::optional<float> {};
            }
        }

        if (scalePercent > 100)
            ImGui::TextDisabled(
                Localization::Tr("Supersampling %.2fx: the model runs ABOVE native, then\n"
                                 "is sampled back down. Experimental, and costly -- time grows with the area."),
                scalePercent / 100.0f);

        if (scalePercent > 100)
        {
            static const char* dsNames[] = { Localization::Label("FSR1"),        Localization::Label("Bicubic"),
                                             Localization::Label("Catmull-Rom"), Localization::Label("Lanczos2"),
                                             Localization::Label("Lanczos3"),    Localization::Label("Kaiser2"),
                                             Localization::Label("Kaiser3"),     Localization::Label("MAGIC") };
            int ds = (int) config->DlssNrScalingDownscaler.value_or_default();
            if (ds < 0 || ds >= IM_ARRAYSIZE(dsNames))
                ds = (int) Scaler::Lanczos3;

            if (ImGui::Combo(MenuLayout::FieldLabel(Localization::Label("Downscaler (NR)")), &ds, dsNames,
                             IM_ARRAYSIZE(dsNames)))
                config->DlssNrScalingDownscaler = (Scaler) ds;

            HelpMarker("The filter that averages the model's above-native answer back to display size --"
                       "\nthis is what turns supersampling into LESS noise rather than more. Sharper"
                       "\nfilters (Lanczos3, Kaiser3) keep the most detail; softer ones (Bicubic,"
                       "\nCatmull-Rom) are gentler on ringing. Independent of the Output Scaling"
                       "\ndownscaler, so the two can differ and run at the same time.");
        }

        HelpMarker("What fraction of the frame the model works at. Cost falls with the square of"
                   "\nthis, so half resolution is roughly a quarter of the time."
                   "\n\nThe frame is never reduced. Only the model's contribution is computed small"
                   "\nand enlarged, so the picture underneath is untouched whatever this says."
                   "\n\nWhat it trades: the shading the model adds is broad and survives enlargement;"
                   "\nthe fine structure it synthesises does not, and softens. Worth having when the"
                   "\npass costs more than you want to pay for the detail it returns."
                   "\n\nThe frame itself stays at full detail whatever this says -- only the"
                   "\nmodel's own work is done small."
                   "\n\nauto is full size on RTX 40 and later and half size on RTX 20 and 30: an RTX 3060"
                   "\nmeasured 25 times an RTX 4090's per-pixel cost. Moving the slider replaces"
                   "\nit; Auto puts it back.");

        // docs/dlssnr/design/pause-without-frame-gen.md. D3D12 and the bridges only: native Vulkan has no such
        // admission.
        if (!nativeVulkan)
        {
            bool pause = config->DlssNrPauseWithoutFrameGen.value_or_default();
            if (MenuLayout::Checkbox(
                    Localization::Label("Pause when the game turns frame generation off###nrPauseNoFg"), &pause))
                config->DlssNrPauseWithoutFrameGen = pause;
            HelpMarker("Many games turn their own DLSS frame generation off in menus, dialogue and"
                       "\ncutscenes, and lift the frame cap with it, so NR runs at the full uncapped rate."
                       "\nThis skips NR there and resumes the moment frame generation comes back."
                       "\n\nOnly after the game's frame generation was seen on, after half a second off,"
                       "\nand never while this menu is open (the menu turns frame generation off itself).");
        }

        RenderDejitterControl(config, nativeVulkan);

        RenderPostAdjust(config, nativeVulkan);

        RenderPeriphery(config);

        // Meaningful only when the model runs BELOW the frame's size. At 100% -- and above, where
        // supersampling composites its down-legged answer at native -- the residual collapses to the
        // model's own picture and the two modes are identical, so the control says so by going grey.
        {
            // Peripheral compression composes a packed-and-unpacked answer even at 100, through the residual.
            const bool packed = PeripheryRunning(config);
            const bool reduced = DlssNr::WorkingScale() < 0.999f || packed;

            // "+ DLSS" (Transfer 2) is D3D12 only: native Vulkan does not offer it, and an ini that asks for it
            // there is shown as asked, with a line saying what runs instead (docs/dlssnr/design/dlss-enlargement.md).
            const auto& apiState = State::Instance();
            const bool nativeVk = vulkan || (apiState.api == API::Vulkan &&
                                             (!apiState.currentFeature || !apiState.currentFeature->IsWithDx12()));

            if (!reduced)
                ImGui::BeginDisabled();

            // Index and value through one table (DlssNr_Enlarge.h): index 2 is still Transfer 3, as before 2
            // existed; anything the shader does not know runs Classic, and shows as it.
            static const char* enlargeNames[] = { Localization::Label("Classic"),
                                                  Localization::Label("Matched residual"),
                                                  Localization::Label("Matched residual, sharp"),
                                                  Localization::Label("Matched residual + DLSS") };
            static_assert(IM_ARRAYSIZE(enlargeNames) == Enlarge::kMenuEntries);
            const uint32_t transfer = config->DlssNrTransfer.value_or_default();
            int enlarge = Enlarge::MenuIndex(transfer);
            const int offered =
                nativeVk && transfer != Enlarge::kTransferDlss ? Enlarge::kMenuEntries - 1 : Enlarge::kMenuEntries;

            if (ImGui::Combo(MenuLayout::FieldLabel(Localization::Label("Enlargement")), &enlarge, enlargeNames,
                             offered))
                config->DlssNrTransfer = Enlarge::MenuTransfer(enlarge);

            if (!reduced)
                ImGui::EndDisabled();

            HelpMarker("How the model's work is brought back up when it ran below the frame's size."
                       "\n\nClassic composes the model's small picture directly against the full-size"
                       "\nframe. Those two disagree by the shrink's blur as well as by the model's edit,"
                       "\nand the composition cannot tell them apart -- it reads the blur as brightness"
                       "\nthe frame has and the model never saw. The lower the model resolution the"
                       "\nlarger that error, and it is the colour shift that shows up at half size."
                       "\n\nMatched residual carries up only the model's difference and lays it on the"
                       "\nframe's own proxy, so both pictures being compared are full size and the only"
                       "\nthing that came from the small raster is the edit itself."
                       "\n\nMatched residual, sharp is the same, with the model's difference enlarged by"
                       "\na sharper filter (Catmull-Rom, held to its neighbours so it cannot ring), so"
                       "\nmore of the fine structure the model drew at the small size survives."
                       "\n\nMatched residual + DLSS hands the model's difference to a private DLSS Super"
                       "\nResolution, which builds it up over frames and so can return detail finer"
                       "\nthan the small raster holds. D3D12 only, and it needs nvngx_dlss.dll. Where it"
                       "\ncannot run -- native Vulkan, before the upscaler, no real depth and motion,"
                       "\nwhile it starts -- Matched residual runs, and the line below says why."
                       "\n\nNo effect at full size or above: there is no residual to carry and all four are"
                       "\nidentical (supersampling brings its answer down to frame size before this)."
                       "\n\nFrom hhkbble's multi-pass work on this fork; the DLSS enlargement is wilsjo2's.");

            if (packed && DlssNr::WorkingScale() >= 0.999f)
                ImGui::TextDisabled("%s", Localization::Tr("Peripheral compression is running, so this applies at "
                                                           "full model resolution too."));

            // While "+ DLSS" is selected and the pass runs: what the resolve was last sent, and why. With the pass
            // off or not running, the panel above already says why, and the last reason would be a stale one.
            const bool proxyRoute = config->DlssNrUseProxy.value_or_default();

            if (transfer == Enlarge::kTransferDlss && enabled && (nativeVk || DlssNr::IsRunning()))
            {
                const auto status = DlssNr::EnlargeStatus();
                const char* line = Localization::Tr("Waiting for the first frame.");

                switch (nativeVk || packed || proxyRoute ? Enlarge::Why::NotYet : status.why)
                {
                case Enlarge::Why::NotYet:
                case Enlarge::Why::NotSelected:
                    break;
                case Enlarge::Why::Vulkan:
                    line = Localization::Tr("D3D12 only: native Vulkan runs Matched residual.");
                    break;
                case Enlarge::Why::Proxy:
                    line =
                        Localization::Tr("The driver proxy runs the model without the resolve: nothing is enlarged.");
                    break;
                case Enlarge::Why::Periphery:
                    line = Localization::Tr("Peripheral compression is running: Matched residual runs.");
                    break;
                case Enlarge::Why::FullSize:
                    line = Localization::Tr("The model runs at full size or above: nothing to enlarge, Matched "
                                            "residual runs.");
                    break;
                case Enlarge::Why::TooSmall:
                    line = Localization::Tr("The model is below a third of the frame, further than DLSS enlarges: "
                                            "Matched residual runs.");
                    break;
                case Enlarge::Why::BeforeUpscale:
                    line = Localization::Tr("Before the upscaler: Matched residual runs.");
                    break;
                case Enlarge::Why::NoGuides:
                    line = Localization::Tr("No real depth and motion here: Matched residual runs.");
                    break;
                case Enlarge::Why::GuidesUnmatched:
                    line = Localization::Tr("The guides could not be brought to the model's size: Matched residual "
                                            "runs.");
                    break;
                case Enlarge::Why::ModelView:
                    line = Localization::Tr("Debug view shows the model output: Matched residual runs.");
                    break;
                case Enlarge::Why::WarmingUp:
                    line = Localization::Tr("Starting DLSS: Matched residual until it is ready.");
                    break;
                case Enlarge::Why::Failed:
                    line = Localization::Tr("DLSS failed (see the log): Matched residual until Retry.");
                    break;
                case Enlarge::Why::Running:
                    line = Localization::Tr("Running: DLSS enlarges the model's edit.");
                    break;
                }

                if (nativeVk)
                    line = Localization::Tr("D3D12 only: native Vulkan runs Matched residual.");
                else if (packed)
                    line = Localization::Tr("Peripheral compression is running: Matched residual runs.");
                else if (proxyRoute)
                    line =
                        Localization::Tr("The driver proxy runs the model without the resolve: nothing is enlarged.");

                ImGui::TextDisabled("%s", line);

                // The failure is held for the session; this is the way back, and it is only drawn when there is
                // a failure to clear. It rebuilds the private DLSS alone, not the model or its history.
                if (!nativeVk && !packed && !proxyRoute && status.why == Enlarge::Why::Failed)
                {
                    ImGui::SameLine();
                    if (ImGui::SmallButton(Localization::Label("Retry###nrEnlargeRetry")))
                        DlssNr::RetryEnlargement();
                }
            }
        }

        ImGui::SeparatorText(Localization::Tr("Model appearance"));

        ImGui::TextWrapped(
            "%s", Localization::Tr("Look sets a group of appearance values. Custom means you changed that recipe."));
        RenderLooks(config);
        ImGui::TextWrapped("%s",
                           Localization::Tr("Model preset chooses the weight set. Style chooses the model variant."));
        RenderModelPreset(config);

        auto master = config->GetDlssNrMasterSettings();

        static const char* nrStyleNames[] = { Localization::Label("Model A (Default)"),
                                              Localization::Label("Model B (Natural)"),
                                              Localization::Label("Model C (Cinematic)") };
        int style = (int) master.Style;

        if (style > 2)
            style = 2;

        if (ImGui::Combo(MenuLayout::FieldLabel(Localization::Label("Style")), &style, nrStyleNames,
                         IM_ARRAYSIZE(nrStyleNames)))
            config->SetDlssNrMasterSetting(&Config::DlssNrStyle, (uint32_t) style);

        HelpMarker("Neural Rendering Model selection (DLSSNR.Style):"
                   "\n\nModel A (Default): standard reference neural model with default local tone and structure."
                   "\n\nModel B (Natural): subtle contrast (-0.25) and saturation (-0.10) compensation. Preserves "
                   "natural skin tones and softens harsh highlights."
                   "\n\nModel C (Cinematic): gentle saturation adjustment (-0.15) for filmic presentation."
                   "\n\nTuning changes apply instantly on the live frame with seamless temporal reset.");

        ImGui::TextWrapped("%s", Localization::Tr("Intensity is the strength requested inside the model."));
        if (DeferredSlider("Intensity", &master.Intensity, 0.0f, 2.0f, 1.0f))
            config->SetDlssNrMasterSetting(&Config::DlssNrIntensity, master.Intensity);

        HelpMarker("The model's own strength control, applied inside it. Distinct from detail"
                   "\nstrength above, which scales the result afterwards.");

        if (DeferredSlider("Local structure", &master.LocalStructure, 0.0f, 2.0f, 1.0f))
            config->SetDlssNrMasterSetting(&Config::DlssNrLocalStructure, master.LocalStructure);

        if (DeferredSlider("Local tone", &master.LocalTone, 0.0f, 2.0f, 1.0f))
            config->SetDlssNrMasterSetting(&Config::DlssNrLocalTone, master.LocalTone);

        bool autoMask = master.AutoMask;
        if (MenuLayout::Checkbox(Localization::Label("Auto skin mask"), &autoMask))
            config->SetDlssNrMasterSetting(&Config::DlssNrAutoMask, autoMask);

        HelpMarker("Lets the model find skin itself rather than treating the frame uniformly.");

        // With the mask off the model sets its effective skin strength to -1 whatever it is given
        // (310.8, read in its own parameter handling), so the slider would edit nothing. Above the
        // slider now, since the slider depends on it.
        ImGui::BeginDisabled(!autoMask);
        if (DeferredSlider("Skin structure", &master.SkinStructure, -1.0f, 2.0f, -1.0f))
            config->SetDlssNrMasterSetting(&Config::DlssNrSkinStructure, master.SkinStructure);
        ImGui::EndDisabled();

        HelpMarker("-1 means follow local structure, and is the model's own default -- it is not a"
                   "\nstrength of zero. 0 and above set skin independently of the rest of the frame."
                   "\n\nRead only with the auto skin mask on; with it off the model ignores this.");

        ImGui::SeparatorText(Localization::Tr("Result strength"));
        ImGui::TextWrapped("%s", Localization::Tr("Detail strength blends the result: 0 is the original frame, 1 is "
                                                  "the model answer. Colour strength adjusts colour transfer."));

        RenderDetailStrength(config);

        float colour = config->DlssNrColourStrength.value_or_default();
        if (ImGui::SliderFloat(MenuLayout::FieldLabel(Localization::Label("Colour strength")), &colour, 0.0f, 4.0f,
                               "%.2f"))
            config->DlssNrColourStrength = colour;

        ImGui::SameLine();
        if (ImGui::SmallButton(Localization::Label("Reset##colour")))
            config->DlssNrColourStrength = 1.0f;

        HelpMarker("Whether the model's colour arrives with its light."
                   "\n\n0 keeps the game's own hue exactly -- every pixel is the original colour with"
                   "\nonly its brightness carrying the model's verdict. Game-accurate colour, with"
                   "\nthe detail. 1 brings the model's colour as well, in its own hue, clamped into"
                   "\nAP1 so nothing unreachable is asked for."
                   "\n\nThis cannot shift hue on its own: it interpolates between two finished"
                   "\npictures rather than adding a colour difference to one, which is what used to"
                   "\nlet a warm subject come back green."
                   "\n\nAbove 1 it OVER-SATURATES: the colour keeps its hue but grows more vivid,"
                   "\nand rolls off at the edge of what the display can show rather than clipping"
                   "\ninto a flat blown patch. 1 is the model's own colour; push past it for punch.");

        // The residual limit (docs/dlssnr/design/residual-limit.md) bounds the composition's ratio. The replace curves
        // skip the composition, and on D3D12 the driver proxy returns before the resolve, so neither has anything for
        // it to act on and neither is offered it (DEVELOPMENT.md rule 2).
        const uint32_t reversibleNow = config->DlssNrReversibleMode.value_or_default();
        if (reversibleNow != 2 && reversibleNow != 4 && (vulkan || !config->DlssNrUseProxy.value_or_default()))
        {
            float residualLimit = DlssNr::ResidualLimitStops(config->DlssNrResidualLimit.value_or_default());
            if (ImGui::SliderFloat(MenuLayout::FieldLabel(Localization::Label("Residual limit")), &residualLimit, 0.0f,
                                   kDlssNrResidualLimitMax,
                                   residualLimit > 0.0f ? Localization::Tr("%.2f stops") : Localization::Tr("Off")))
                config->DlssNrResidualLimit = DlssNr::ResidualLimitStops(residualLimit);

            ImGui::SameLine();
            if (ImGui::SmallButton(Localization::Label("Reset##residualLimit")))
                config->DlssNrResidualLimit = 0.0f;

            HelpMarker("The most the model may move any pixel's light, either way, in stops: 0.5 allows"
                       "\nat most 1.41x brighter or darker, 1 at most 2x. Off at 0, the composition as"
                       "\nit always was."
                       "\n\nAimed at blotches and flicker: a patch of wall the model brightens by a stop"
                       "\none frame and not the next. It bounds the model's real corrections the same"
                       "\nway, so start high and lower it until the blotches go. It sits inside the"
                       "\nhighlight guard and can only narrow it.");
        }

        // Experimental. 0 off (soft knee), 1 Neutwo + our composition, 2 Neutwo + pure-inverse replace,
        // 3 hybrid+composed, 4 hybrid+replace (identity midtones + unclipped highlights). Always shown.
        static const char* reversibleNames[] = { Localization::Label("Off (soft knee)"),
                                                 Localization::Label("Neutwo proxy + composed"),
                                                 Localization::Label("Neutwo proxy + replace"),
                                                 Localization::Label("Hybrid proxy + composed"),
                                                 Localization::Label("Hybrid proxy + replace") };
        int reversible = (int) config->DlssNrReversibleMode.value_or_default();
        if (reversible < 0 || reversible > 4)
            reversible = 0;
        if (ImGui::Combo(MenuLayout::FieldLabel(Localization::Label("Reversible proxy (experimental)")), &reversible,
                         reversibleNames, IM_ARRAYSIZE(reversibleNames)))
            config->DlssNrReversibleMode = (uint32_t) reversible;

        HelpMarker("What the model is shown, and how its answer comes back."
                   "\n\nOff (soft knee): the default. It rolls highlights off so hard the model"
                   "\ncannot resolve detail in them -- fine in soft-lit scenes, weak in bright ones."
                   "\n\nNeutwo composed: an unclipped curve so the model sees highlight detail, then"
                   "\neverything above (Detail/Colour strength, highlight guard, palette). It wins in"
                   "\nbright scenes, but the curve compresses MIDTONES too, so in soft-lit content it"
                   "\ncan be worse than Off. It also shifts paper white -- re-check it when you switch."
                   "\n\nHybrid composed: the best of both, and the one to use. Identity in the"
                   "\nmidtones -- as good as Off there -- and the unclipped roll only in the"
                   "\nhighlights, so it recovers the detail Off crushes without giving up the"
                   "\nmidtones Neutwo does. It barely shifts paper white."
                   "\n\nReplace: the raw model straight back through the exact inverse, none of the"
                   "\ncomposition -- no guard, no palette, no strengths. Gorgeous where there are no"
                   "\nbright lights, but they FLASH in motion. A reference, not a daily setting."
                   "\n\nHybrid replace: the raw model like Replace, but on the hybrid curve -- the"
                   "\ndecode is identity in the midtones, so the flashing is confined to genuine"
                   "\nbright highlights instead of everywhere. Most of Replace's detail, far more"
                   "\nstable. If you love the Replace look but the flicker bothers you, use this."
                   "\n\nOff is byte-identical to before.");

        RenderPassControls(config, nativeVulkan);
        RenderGpuTiming(config, nativeVulkan);

        // The output stabilizer (docs/dlssnr/design/output-stabilizer.md) runs after the D3D12 resolve. Native Vulkan
        // has none, and the driver proxy returns before the resolve, so on either it has nothing to act on and is not
        // offered -- as the pass controls and the GPU timing are not.
        if (!nativeVulkan && !config->DlssNrUseProxy.value_or_default())
        {
            ImGui::SeparatorText(Localization::Tr("Output stabilizer"));

            float stabilizerStrength = config->DlssNrStabilizerStrength.value_or_default();
            if (DeferredSlider("Stabilizer strength###nrStabilizerStrength", &stabilizerStrength, 0.0f, 1.0f, 0.0f))
                config->DlssNrStabilizerStrength = stabilizerStrength;

            HelpMarker("Holds still parts of the picture still. Where the frame the model was shown did not"
                       "\nchange, keep what was shown last frame and let the model's new answer in slowly;"
                       "\nwhere it changed, show the model's answer as it is. Aimed at the model re-deciding"
                       "\nstill content -- a slope that brightens and darkens with nothing moving."
                       "\n\n0 is off and costs nothing. 1 holds a still pixel outright. It stands down on the"
                       "\nbefore-upscale stage, where the frame is jittered and every pixel moves.");

            // The tolerance means nothing while the stabilizer is off.
            if (stabilizerStrength > 0.0f)
            {
                float stabilizerTolerance = config->DlssNrStabilizerTolerance.value_or_default();
                if (DeferredSlider("Stabilizer tolerance###nrStabilizerTolerance", &stabilizerTolerance, 0.01f, 0.20f,
                                   0.05f))
                    config->DlssNrStabilizerTolerance = stabilizerTolerance;

                HelpMarker("How far the model's input may drift, relative to its brightness, before a pixel"
                           "\ncounts as moved. Lower follows subtle lighting changes sooner; higher tolerates"
                           "\nmore flicker in the input before letting go.");
            }
        }

        RenderLightLimiter(config, nativeVulkan);
        RenderDetailStability(config, nativeVulkan);
        RenderCadenceControls(config, nativeVulkan);
        RenderSkipStandDown(config, nativeVulkan);

        ImGui::SeparatorText(Localization::Tr("Brightness and exposure"));

        if (RenderPresentHdr(config))
        {
            // Converted present frames: the block just drawn carries the one white control that applies to them.
            RenderDarkeningFloor(config, nativeVulkan);
        }
        else if (config->DlssNrHookMethod.value_or_default() == 2)
        {
            RenderDarkeningFloor(config, nativeVulkan);
            const auto hdr = DlssNr::GetPresentHdrStatus();
            if (hdr.available && hdr.seen)
                ImGui::TextDisabled(
                    Localization::Tr("HDR present conversion is inactive; the game's original frame is shown."));
            else
                ImGui::TextDisabled(
                    Localization::Tr("Hook method is set to Present: the swapchain backbuffer is already\n"
                                     "tone-mapped and display-referred sRGB. White point and exposure mapping\n"
                                     "controls are bypassed."));
        }
        else
        {
            ImGui::TextDisabled(
                Localization::Tr("The model was trained on finished, sRGB-encoded frames. The upscaler's\n"
                                 "output is not one: it is linear and open-ended. These decide how it is\n"
                                 "mapped into something the model recognises. A frame the game reports as\n"
                                 "already tone-mapped is passed over untouched and none of this applies."));

            {
                // Logarithmic, because the useful range is not linear. A quarter to 240: the low end because
                // a frame the game already tone mapped wants roughly 1, the high end because there is no
                // principled ceiling -- this is a divisor on an open-ended linear buffer, and how far up a
                // given game needs to go is a property of that game's exposure, not of anything we can bound.
                // One tester was still improving at 100. A linear slider over that span would spend nine
                // tenths of its travel on values nobody needs and never reach the ones they do.
                // One dropdown, because there is one answer.
                //
                // This was two checkboxes that could both be on, and every attempt to stop that was a patch
                // on a shape that should not have existed. Greying deadlocked -- each disabled the other, so
                // once both were set the only way out was a button the notice never mentioned. Clearing
                // worked but silently undid a setting somebody had made. Both were ways to stop an illegal
                // state being REACHED; a single choice cannot reach it, because there is only one value to
                // be in.
                //
                // Each option also says whether it can actually do anything in THIS game, in colour, so the
                // choice is made on what is available rather than on what sounds best.
                {
                    const auto ex = DlssNr::GameExposureStatus();
                    const bool vk = DlssNr::IsRunningVk();
                    const bool haveExposure = vk ? DlssNr::ExposureOfferedVk() : ex.everOffered;

                    const float anchorNow = DlssNr::ExposureScan::BestValue();
                    const bool haveAnchor = !DlssNr::ExposureScan::Anchors().empty();

                    static const char* sourceNames[] = { Localization::Label("Paper white only"),
                                                         Localization::Label("The game's own exposure"),
                                                         Localization::Label("A buffer the scan found") };

                    int source = (int) config->DlssNrWhitePointSource.value_or_default();

                    if (source < 0 || source > 2)
                        source = 0;

                    if (ImGui::Combo(MenuLayout::FieldLabel(Localization::Label("White point from")), &source,
                                     sourceNames, IM_ARRAYSIZE(sourceNames)))
                    {
                        config->DlssNrWhitePointSource = (uint32_t) source;

                        // Nothing else to set. The scan asks the source whether it is wanted, so choosing
                        // it here is the whole of switching it on -- there is no second flag to keep in
                        // step, and so no way for the two to disagree.
                    }

                    HelpMarker("Where the number that divides the frame comes from."
                               "\n\nPaper white only -- the slider below and nothing else. Right for a"
                               "\ngame whose exposure never moves, wrong the moment it does: one"
                               "\nconstant cannot serve a cave and a field."
                               "\n\nThe game's own exposure -- read from the texture the game hands"
                               "\nthe upscaler. The best source there is, because it is decided"
                               "\nupstream and nothing this pass does can move it. Not every game"
                               "\nsupplies one."
                               "\n\nA buffer the scan found -- for games that compute an exposure and"
                               "\nnever pass it on. A GUESS: candidates are matched by shape, and in"
                               "\nGTA V the best one tracks the real exposure but at its own scale,"
                               "\nwhich the anchor's ratio cancels. Needs anchoring once, and checking"
                               "\nafterwards.");

                    // Availability, in colour, for the option currently chosen.
                    if (source == 1)
                    {
                        const bool latched = vk ? DlssNr::ExposureLatchedVk() : ex.latched;
                        if (!vk && ex.seenFrames == 0)
                            ImGui::TextDisabled(Localization::Tr("Waiting for a frame..."));
                        else if (latched)
                            ImGui::TextColored(
                                ImVec4(0.9f, 0.6f, 0.25f, 1.0f),
                                Localization::Tr("This game's exposure is not usable here; paper white is in use."));
                        else if (!haveExposure)
                            ImGui::TextColored(
                                ImVec4(0.9f, 0.6f, 0.25f, 1.0f),
                                Localization::Tr("This game supplies no exposure -- paper white is in use. Try "
                                                 "the scan instead."));
                        else if (vk)
                            ImGui::TextColored(
                                ImVec4(0.45f, 0.8f, 0.45f, 1.0f),
                                Localization::Tr("This game supplies an exposure and it is being read."));
                        else if (ex.exposure > 1e-6f)
                        {
                            const float trim = std::clamp(config->DlssNrWhitePointTrim.value_or_default(), 0.01f, 4.0f);
                            ImGui::TextColored(ImVec4(0.45f, 0.8f, 0.45f, 1.0f),
                                               Localization::Tr("Game exposure %.4f  ->  white point %.2f%s"),
                                               ex.exposure, ex.preExposure / ex.exposure * trim,
                                               ex.offeredNow ? "" : Localization::Tr("  (held: absent this frame)"));
                        }
                        else
                            ImGui::TextDisabled(Localization::Tr("Reading the exposure..."));
                    }
                    else if (source == 2)
                    {
                        // "Nothing found" and "found several, none of them moving" are different states,
                        // and this said the first for both. In GTA V the log carried eight candidates while
                        // the panel claimed there were none, which reads as the scan being broken when what
                        // it actually needs is for the light to change.
                        if (anchorNow <= 0.0f)
                        {
                            if (DlssNr::ExposureScan::Where() == DlssNr::ExposureScan::Verdict::NeedsRestart)
                            {
                                ImGui::TextColored(ImVec4(0.9f, 0.6f, 0.25f, 1.0f),
                                                   Localization::Tr("The exposure scan needs a restart: Neural "
                                                                    "Rendering was off when the game started."));
                            }
                            else
                            {
                                const unsigned int watching = (unsigned int) DlssNr::ExposureScan::Report().size();

                                if (watching == 0)
                                    ImGui::TextColored(
                                        ImVec4(0.9f, 0.6f, 0.25f, 1.0f),
                                        Localization::Tr("Nothing in this game is shaped like an exposure."));
                                else
                                    ImGui::TextColored(
                                        ImVec4(0.9f, 0.6f, 0.25f, 1.0f),
                                        Localization::Tr("Watching %u, none moving yet -- go between light and shade."),
                                        watching);
                            }
                        }
                        else if (!haveAnchor)
                            ImGui::TextColored(
                                ImVec4(0.9f, 0.6f, 0.25f, 1.0f),
                                Localization::Tr("Found one. Set paper white below until the picture looks "
                                                 "right, then press Anchor here."));
                        // Once anchored, the scan -> white point readout sits above the sliders below; it is
                        // not repeated up here.
                    }
                    else if (haveExposure)
                    {
                        ImGui::TextColored(
                            ImVec4(0.45f, 0.8f, 0.45f, 1.0f),
                            Localization::Tr("This game supplies an exposure -- the option above would use it."));
                    }

                    // The governor limits the white point applied from the game's exposure (exposure-governor.md). It
                    // exists on D3D12 only: the Vulkan route reads the exposure by its own meter and is unchanged.
                    if (source == 1 && !vk)
                    {
                        bool governor = config->DlssNrExposureGovernor.value_or_default();
                        if (MenuLayout::Checkbox(Localization::Label("Steady exposure###nrExposureGovernor"),
                                                 &governor))
                            config->DlssNrExposureGovernor = governor;

                        HelpMarker("Limits how fast the white point taken from the game's exposure may move: up to 4"
                                   "\nstops a second when the picture brightens, 0.5 when it relaxes, held inside a"
                                   "\nsmall band, held through a black frame or a loading screen, and taken from the"
                                   "\ngame again after its own history reset. It stops the whole picture pumping when"
                                   "\nthe game's exposure hunts. The game's own reading is untouched.\n\nIt uses the"
                                   "\nmeter's reading, a few frames late, instead of the zero-latency read, so a sudden"
                                   "\nflash reaches the model a few frames later than without it. Off keeps the white"
                                   "\npoint exactly as it was.");
                    }
                }

                // A measured suggestion for paper white used to sit here and has been withdrawn.
                //
                // It took the 90th percentile of per-tile peak luminance from the untouched frame, which is a
                // statement about scene content rather than about the buffer's scale. In Nioh 3, where the
                // right answer is about 240, it offered 8 -- because most tiles are shadow and the percentile
                // sits wherever most tiles are. The guard meant to catch that compared each tile against the
                // frame's own brightest, which is scale-free and therefore passes on a black screen: the same
                // relative-threshold mistake the white point meter was removed for, made a second time.
                //
                // A wrong number offered confidently is worse than no number, so nothing is offered. What
                // replaces it has to be a measurement of the game's own exposure rather than of its scenery:
                // the exposure texture where a game supplies one, and otherwise the ratio between the
                // scene-referred buffer and the finished frame, which is that exposure by definition.

                // Two controls, not one control with two meanings.
                //
                // These are different quantities. The manual path wants an absolute divisor on an open-ended
                // linear buffer -- Nioh 3 needs about 240 -- and the exposure path wants a multiplier on a
                // number the game already supplied, where 1 is correct and anything far from it says the read
                // is wrong rather than that somebody prefers it.
                //
                // They used to share one stored value, narrowed to 0.25..4 when the toggle was on. That kept
                // a ruinous value unreachable but left two worse problems: moving the slider in one mode
                // silently destroyed the number found in the other, and there was no way back to "just take
                // the game's answer" short of knowing that the number for it was 1. Separate values fix both.
                // Switching modes is now non-destructive in both directions.
                // The trim belongs to both automatic sources, since both end in "the game's number times a
                // little". Only the manual source gets the absolute slider.
                // One slider per source, each remembering its own number.
                //
                // A trim on the game's exposure and a trim on a buffer the scan found are trims on different
                // things, and a value found against one means nothing against the other. Sharing them meant
                // changing source silently carried a number across, so a picture that had been tuned came
                // back wrong for a reason nothing on screen explained.
                //
                // The scan before it is anchored is the exception, and it has to be: anchoring captures an
                // absolute white point, so there must be an absolute slider to set. Showing a trim there
                // asked people to "set paper white below" next to a control that was not paper white.
                const int wpSource = (int) config->DlssNrWhitePointSource.value_or_default();

                // Which anchor row the paper-white slider edits, or -1 for the live unanchored point. Menu-
                // local and not persisted; the anchor block below sets it when a row is clicked. Declared
                // here because both the slider (this block) and the table (below) read it in the same frame.
                static int selectedAnchor = -1;
                auto anchors = DlssNr::ExposureScan::Anchors();
                if (selectedAnchor >= (int) anchors.size())
                    selectedAnchor = -1;

                if (wpSource == 2)
                {
                    const bool editingRow = selectedAnchor >= 0 && selectedAnchor < (int) anchors.size();

                    // The single scan -> white point readout, above the sliders it explains.
                    if (!anchors.empty())
                    {
                        const float liveScan = DlssNr::ExposureScan::BestValue();

                        if (liveScan > 0.0f)
                        {
                            const float w = DlssNr::ExposureScan::AnchoredWhitePoint(
                                liveScan, config->DlssNrScanInverted.value_or_default(),
                                config->DlssNrScanTrim.value_or_default());

                            ImGui::TextColored(ImVec4(0.45f, 0.8f, 0.45f, 1.0f),
                                               Localization::Tr("Scan %.5f  ->  white point %.2f   (points: %u)"),
                                               liveScan, w, (unsigned) anchors.size());
                        }
                    }

                    // Paper white shows only when there is a point to set: before the first anchor, or when a
                    // row is selected to edit. Once points exist and none is selected, the white point is fixed
                    // by the anchors and only the trim adjusts the live picture -- so the trim takes the
                    // slider's place, the same shape as the game-exposure source.
                    const bool showPaperWhite = anchors.empty() || editingRow;

                    if (showPaperWhite)
                    {
                        float pw = editingRow ? anchors[selectedAnchor].white
                                              : config->DlssNrWhitePointScale.value_or_default();

                        char lbl[96];
                        if (editingRow)
                            snprintf(lbl, sizeof(lbl), Localization::Tr("Paper white (editing point %d)"),
                                     selectedAnchor + 1);
                        else
                            snprintf(lbl, sizeof(lbl), "%s", Localization::Tr("Paper white"));

                        if (ImGui::SliderFloat(MenuLayout::FieldLabel(lbl), &pw, 0.01f, 2000.0f, "%.2fx",
                                               ImGuiSliderFlags_Logarithmic))
                        {
                            if (editingRow)
                            {
                                DlssNr::ExposureScan::AnchorSetWhite(selectedAnchor, pw);
                                config->DlssNrScanAnchors = DlssNr::ExposureScan::SerializeAnchors();
                            }
                            else
                                config->DlssNrWhitePointScale = pw;
                        }

                        HelpMarker("The white point for the selected calibration point, or -- with no row"
                                   "\nselected -- the value the next Anchor press captures."
                                   "\n\nSet it until the picture looks right here, then Anchor. Move to very"
                                   "\ndifferent light and do it again: two points fix the buffer's real"
                                   "\nrelationship and the white point holds between them. Click a row below"
                                   "\nto come back and adjust that point; click it again to let go.");
                    }

                    // The trim multiplies the interpolated result, and in the steady state it is the control
                    // that stands in for paper white: adjust it until the picture looks right in the current
                    // light, then Anchor bakes that trimmed value into a new point and resets the trim to 1.
                    if (!anchors.empty())
                    {
                        float trim = config->DlssNrScanTrim.value_or_default();

                        if (ImGui::SliderFloat(MenuLayout::FieldLabel(Localization::Label("Trim (x the scan)")), &trim,
                                               0.01f, 4.0f, "%.2fx", ImGuiSliderFlags_Logarithmic))
                            config->DlssNrScanTrim = std::clamp(trim, 0.01f, 4.0f);

                        ImGui::SameLine();

                        if (ImGui::SmallButton(Localization::Label("Reset##scantrim")))
                            config->DlssNrScanTrim = 1.0f;

                        HelpMarker("A multiplier on the scan's white point, and the control you adjust between"
                                   "\nanchor points: dial it until the picture looks right in the current"
                                   "\nlight, then press Anchor here -- it captures the trimmed value as a new"
                                   "\npoint and resets the trim to 1.");
                    }
                }
                else if (wpSource == 1)
                {
                    const bool ofScan = false;

                    float trim = ofScan ? config->DlssNrScanTrim.value_or_default()
                                        : config->DlssNrWhitePointTrim.value_or_default();

                    if (ImGui::SliderFloat(MenuLayout::FieldLabel(Localization::Label(
                                               ofScan ? "Trim (x the scan)" : "Trim (x the game's exposure)")),
                                           &trim, 0.01f, 4.0f, "%.2fx", ImGuiSliderFlags_Logarithmic))
                    {
                        if (ofScan)
                            config->DlssNrScanTrim = std::clamp(trim, 0.01f, 4.0f);
                        else
                            config->DlssNrWhitePointTrim = std::clamp(trim, 0.01f, 4.0f);
                    }

                    ImGui::SameLine();

                    // Deliberately always present rather than greyed at 1. The point of it is that the safe
                    // value is one click away without having to know what the safe value is.
                    if (ImGui::SmallButton(Localization::Label("Reset##wptrim")))
                    {
                        if (ofScan)
                            config->DlssNrScanTrim = 1.0f;
                        else
                            config->DlssNrWhitePointTrim = 1.0f;
                    }

                    HelpMarker("A multiplier on the exposure the game supplied. 1.00x takes its number"
                               "\nexactly, and that is the right answer here."
                               "\n\nThis is not a fudge factor. If a game needs the trim far from 1 to look"
                               "\nright, that is evidence the exposure being read is wrong for that game,"
                               "\nnot that the game wants trimming. Somewhere around 0.8 to 1.25 is honest"
                               "\ntuning; reaching for 4 means something upstream is broken and the trim is"
                               "\nhiding it."
                               "\n\nYour manual paper white is kept separately and comes back untouched if"
                               "\nyou switch the option above off.");
                }
                else
                {
                    // Logarithmic, because the useful range is not linear. A quarter to 2000: the low end
                    // because a frame the game already tone mapped wants roughly 1, the high end because
                    // there is no principled ceiling -- this is a divisor on an open-ended linear buffer, and
                    // how far up a given game needs to go is a property of that game's exposure rather than
                    // of anything that can be bounded here. One tester was still improving at 100.
                    float wpScale = config->DlssNrWhitePointScale.value_or_default();

                    if (ImGui::SliderFloat(MenuLayout::FieldLabel(Localization::Label("Paper white")), &wpScale, 0.01f,
                                           2000.0f, "%.2fx", ImGuiSliderFlags_Logarithmic))
                        config->DlssNrWhitePointScale = wpScale;

                    HelpMarker("What the frame is divided by before the model sees it. There is no other white"
                               "\npoint; this is the whole of it."
                               "\n\nThe model was trained on finished frames where white sits at 1. The"
                               "\nupscaler's output is linear and open-ended, so something has to say where"
                               "\nwhite is -- and where the game's DLSS buffer is linear HDR, that number is"
                               "\nrarely anywhere near 1. Measured in Monster Hunter Wilds it takes 16 or more"
                               "\nbefore the model's detail reaches the frame at all, and the value that suits"
                               "\na shaded camp is still too small for the same game out in daylight."
                               "\n\nToo low and almost every pixel trips the soft knee: the model is shown a"
                               "\nflat near-white picture, its answer is scaled away, and only its hue"
                               "\nsurvives -- which reads as a colour cast rather than as lost detail. Too"
                               "\nhigh and it is shown an underexposed one, its answer degrades, and this same"
                               "\nnumber multiplies that error on the way out."
                               "\n\nRaise it until the picture stops improving. Past that point it does not"
                               "\nplateau, it gets worse in the other direction."
                               "\n\nThis was once a multiplier on a measured white point. The measurement is"
                               "\ngone: it read scene brightness rather than where white belongs, handed the"
                               "\nmodel a picture three times too dark, and left the highlight path nothing to"
                               "\ngive back."
                               "\n\nAt strength zero the frame is still bit-identical whatever this says.");
                }

                // Highlight guard, directly under the white point / trim -- it bounds the model's edit and
                // belongs with the exposure controls it works alongside.
                float maxRatio = config->DlssNrMaxRatio.value_or_default();
                if (ImGui::SliderFloat(MenuLayout::FieldLabel(Localization::Label("Highlight guard")), &maxRatio, 1.0f,
                                       8.0f, "%.1fx"))
                    config->DlssNrMaxRatio = maxRatio;

                ImGui::SameLine();
                if (ImGui::SmallButton(Localization::Label("Reset##guard")))
                    config->DlssNrMaxRatio = 2.0f;

                HelpMarker("The most the pass may move any pixel, as a multiple of what it already was, in"
                           "\nboth directions -- a pixel may not be brightened past this nor darkened past"
                           "\nits reciprocal. Lights are where the model has least to say and rescaling its"
                           "\nanswer does the most damage; 2x leaves detail intact while stopping a strip"
                           "\nlight turning into a string of coloured cells. Raise it only if bright areas"
                           "\nlook clipped.");

                RenderDarkeningFloor(config, nativeVulkan);

                // Highlight recovery (docs/dlssnr/design/hdr-highlight-recovery.md), beside the guard because both
                // decide how highlights come back. Only where it can act: a linear HDR buffer, which the encode
                // compresses, and a route that runs the resolve. On a frame the game already tone mapped, before
                // anything has run, and under the driver proxy (D3D12 only; it returns before the resolve) there is
                // nothing for it to do, so there is no control (DEVELOPMENT.md rule 2).
                if (nativeVulkan ? DlssNr::LinearHdrVk()
                                 : !config->DlssNrUseProxy.value_or_default() && DlssNr::BufferIsLinearHdr())
                {
                    bool recovery = config->DlssNrHighlightRecovery.value_or_default();
                    if (MenuLayout::Checkbox(Localization::Label("Highlight recovery"), &recovery))
                        config->DlssNrHighlightRecovery = recovery;

                    HelpMarker("NVIDIA's highlight recovery, from RTX Remix. The model is shown everything"
                               "\nbrighter than paper white squeezed into the top of its range, so its"
                               "\nverdict there -- above all its colour -- is made without knowing how"
                               "\nbright the pixel really is. This hands pixels that were very bright (one"
                               "\nto eight times paper white) back to the game's own frame, a little at"
                               "\nfirst and wholly at the top, so a fire keeps its orange and a coloured"
                               "\nlight keeps its brightness."
                               "\n\nIt costs some of the model's detail in bright areas. Shadows and"
                               "\nmidtones are untouched. Off is the composition as it always was."
                               "\n\nOnly offered on a linear HDR buffer, the one case where the model was"
                               "\nshown a compressed picture.");
                }

                // Directly under the white point, because that is the number it moves and the number the
                // anchor captures. It used to sit under Inspect, a whole section away from the slider it
                // reads, which left "Anchor here" looking like a control for something else entirely.
                {
                    // No checkbox here any more.
                    //
                    // The dropdown above says whether the scan is the white point's source, and that is
                    // the only reason anybody using this would want it running. A second control could
                    // only agree with the dropdown or contradict it, and both were on offer: it began as
                    // a redundant question and became a way to switch off the thing the chosen source
                    // depended on.
                    //
                    // The ini key survives as a developer override for the one case a user has no reason
                    // to want -- running the scan in a game that supplies a REAL exposure, so the log can
                    // compare the two. That is validation, and validation does not need a widget.
                    //
                    // Worth keeping written down, since the panel no longer says it: the scan matches
                    // buffers by SHAPE, and shape is a weak filter. In GTA V -- a game that supplies a
                    // real exposure, so the right answer sat visible beside it -- the best candidate was
                    // a 1x1 R32_FLOAT that climbed in a straight line for seventeen minutes while the
                    // true exposure held still. Their ratio moved 14x. That is an accumulator, not an
                    // eye adaptation.

                    // Only where it means something. The lamp reads the scan, so offering it beside a
                    // white point that comes from the game's own exposure is offering a control that
                    // cannot light up.
                    bool meter = config->DlssNrScanMeter.value_or_default();

                    if (config->DlssNrWhitePointSource.value_or_default() == 2 &&
                        MenuLayout::Checkbox(Localization::Label("Show the light meter on screen"), &meter))
                        config->DlssNrScanMeter = meter;

                    HelpMarker("A lamp in the corner: red for dark, green for full light, and the"
                               "\nshades between, with the reading beside it."
                               "\n\nIt is how you see at a glance that the scan is TRACKING rather"
                               "\nthan merely running. Walk into shade and it should slide toward"
                               "\nred; step out and it should go green. If it moves the wrong way,"
                               "\nthat is what the setting above is for."
                               "\n\nPurely a readout. It changes nothing.");

                    // [DlssNr] ScanMatch (docs/dlssnr/design/exposure-scan-match.md): which buffer the scan offers.
                    // Only where it acts -- the scan is the source -- and where its meter can run: the pulse pass's
                    // reduction reads the game's frame, and it is not built without its bytecode or behind the driver
                    // proxy, which returns before the pass writes (the pulse metric's own rule, below).
                    if (config->DlssNrWhitePointSource.value_or_default() == 2 && DlssNr::PulseAvailable() &&
                        !config->DlssNrUseProxy.value_or_default())
                    {
                        bool match = config->DlssNrScanMatch.value_or_default();

                        if (MenuLayout::Checkbox(Localization::Label("Choose the buffer by matching it to the light"),
                                                 &match))
                            config->DlssNrScanMatch = match;

                        HelpMarker("Off: the buffer whose value travels widest drives the white point, as before."
                                   "\nA counter or a timer travels widest of all, and then the picture drifts."
                                   "\n\nOn: the buffer whose value follows the light of the game's own frame the"
                                   "\nway an exposure does -- a little behind it, as eyes adapt -- and nothing"
                                   "\nuntil that is sure, which takes about half a minute of walking between"
                                   "\nlight and shade. Timers, frozen values and the frame's own brightness"
                                   "\nare turned down. Paper white is used until then."
                                   "\n\nAnchors set under one rule may need setting again under the other."
                                   "\nCosts one small measuring pass a frame. Adapted from janblade's fork.");

                        const std::string matchLine = DlssNr::ExposureScan::MatchLine();

                        if (match && DlssNr::ExposureScan::Scanning() && !matchLine.empty())
                            ImGui::TextDisabled("%s", matchLine.c_str());
                    }

                    // Shown when the scan is actually running, whichever way it got switched on.
                    if (DlssNr::ExposureScan::Scanning())
                    {
                        // Anchoring: one press, then it never needs touching again.
                        //
                        // The absolute white point cannot come out of a buffer whose units are unknown.
                        // Every value AFTER the first can: only the ratio against the anchor is used, so
                        // whatever the number means, it cancels. That is why this is a button and not a
                        // measurement -- the one thing a person can supply that no amount of cleverness
                        // can is "this looks right to me".
                        int which = 0;
                        float low = 0.0f, high = 0.0f;
                        const float live = DlssNr::ExposureScan::BestValue(&which, &low, &high);

                        const bool isSource = config->DlssNrWhitePointSource.value_or_default() == 2;

                        // Anchor captures (currentScan, currentPaperWhite) and ADDS a row -- it does not
                        // replace. One row is the old single-anchor ratio law; add a second in different
                        // light and the white point is interpolated between the points, so it holds across
                        // the whole range instead of only near one anchor. Greyed unless the scan is the
                        // chosen source and it currently has a value to capture.
                        ImGui::BeginDisabled(live <= 0.0f || !isSource);

                        if (ImGui::Button(Localization::Label("Anchor here")))
                        {
                            // What to capture. Before the first point, the paper white above (an absolute value
                            // with the wide range a fresh game needs). After that, the EFFECTIVE white point the
                            // picture is showing right now -- the interpolated value times the Trim the user just
                            // dialed in -- so a second point in different light captures the trimmed look, not a
                            // frozen paper white (which would make two equal whites and a flat, non-tracking
                            // curve). The trim is reset afterwards: the new point, which the picture now passes
                            // through exactly, must not be multiplied by it a second time.
                            const float captureWhite =
                                anchors.empty()
                                    ? std::max(0.01f, config->DlssNrWhitePointScale.value_or_default())
                                    : std::max(0.01f, DlssNr::ExposureScan::AnchoredWhitePoint(
                                                          live, config->DlssNrScanInverted.value_or_default(),
                                                          config->DlssNrScanTrim.value_or_default()));

                            if (DlssNr::ExposureScan::AnchorAdd(live, captureWhite))
                            {
                                config->DlssNrScanAnchors = DlssNr::ExposureScan::SerializeAnchors();
                                config->DlssNrScanTrim = 1.0f;
                                selectedAnchor = -1;
                            }
                        }

                        ImGui::EndDisabled();

                        HelpMarker("Make the picture look right, then press this -- it captures the current look"
                                   "\nas a point. For the first point use the Paper white slider above; for"
                                   "\nevery point after, move to different light and use the Trim, which the"
                                   "\nAnchor then bakes into a new point."
                                   "\n\nThe first press calibrates one point -- the white point then"
                                   "\nfollows the scan by ratio from there, as before. Walk into very"
                                   "\ndifferent light, set paper white again, and press it again: the"
                                   "\nsecond point pins down the buffer's real curve and everything"
                                   "\nbetween the two is right, not just near one anchor. Up to eight."
                                   "\n\nThe table is per game and shareable: one person calibrates a game"
                                   "\nand the numbers are the same for everyone who takes the profile.");

                        if (!isSource)
                            ImGui::TextDisabled(
                                Localization::Tr("(the scan is only watching -- the white point above comes "
                                                 "from somewhere else)"));

                        if (!anchors.empty())
                        {
                            // The row nearest the live scan value (in log space) is the one driving the
                            // picture right now; mark it so the user can see which calibration is in effect.
                            int active = 0;
                            float bestDist = 1e30f;
                            const float liveLog = std::log(std::max(live, 1e-6f));

                            for (size_t i = 0; i < anchors.size(); ++i)
                            {
                                const float d = std::fabs(std::log(std::max(anchors[i].scan, 1e-6f)) - liveLog);
                                if (d < bestDist)
                                {
                                    bestDist = d;
                                    active = (int) i;
                                }
                            }

                            for (size_t i = 0; i < anchors.size(); ++i)
                            {
                                ImGui::PushID((int) i);

                                // Delete first, so its click is never swallowed by the row-wide Selectable.
                                if (ImGui::SmallButton(Localization::Label("x")))
                                {
                                    DlssNr::ExposureScan::AnchorRemove((int) i);
                                    config->DlssNrScanAnchors = DlssNr::ExposureScan::SerializeAnchors();
                                    if (selectedAnchor == (int) i)
                                        selectedAnchor = -1;
                                    else if (selectedAnchor > (int) i)
                                        --selectedAnchor;
                                    ImGui::PopID();
                                    continue;
                                }

                                ImGui::SameLine();

                                const bool sel = (int) i == selectedAnchor;
                                char row[96];
                                snprintf(row, sizeof(row), Localization::Tr("%s scan %.4f  ->  white %.2f%s"),
                                         ((int) i == active && isSource) ? ">" : "  ", anchors[i].scan,
                                         anchors[i].white, sel ? Localization::Tr("   [editing]") : "");

                                // Click selects the row (slider edits it); click again deselects (slider
                                // returns to the live unanchored point).
                                if (ImGui::Selectable(row, sel))
                                    selectedAnchor = sel ? -1 : (int) i;

                                ImGui::PopID();
                            }

                            ImGui::TextDisabled(
                                Localization::Tr("Click a row to edit it with the slider above; click it again"
                                                 " to control the live point. > is the point in use now."));
                        }

                        // The direction flag only means anything with a single point; with two or more the
                        // direction the white point moves is already fixed by the data.
                        if (anchors.size() == 1)
                        {
                            bool inverted = config->DlssNrScanInverted.value_or_default();
                            if (MenuLayout::Checkbox(Localization::Label("The number runs the other way"), &inverted))
                                config->DlssNrScanInverted = inverted;

                            HelpMarker("Flip this if the picture gets worse in the direction it should be"
                                       "\ngetting better. Most engines store an exposure that falls as"
                                       "\nthe scene brightens; some store its reciprocal, and a buffer"
                                       "\nfound by shape does not say which. Add a second anchor point in"
                                       "\ndifferent light and this is decided for you, so it disappears.");
                        }

                        // The scan -> white point readout is shown above the sliders now, not here.

                        // Everything below is read-out rather than control: what the scan is looking at and
                        // how to tell whether it found the right thing. Folded away because the two decisions
                        // that matter -- anchor, and which way the number runs -- are above it.
                        if (ImGui::TreeNode(Localization::Label("Advanced")))
                        {

                            const auto found = DlssNr::ExposureScan::Report();
                            const char* why = DlssNr::ExposureScan::Status();

                            if (found.empty())
                            {
                                ImGui::TextDisabled(
                                    Localization::Tr("%s"),
                                    why != nullptr && why[0] != 0 ? why : Localization::Tr("nothing matched yet."));
                            }
                            else
                            {
                                for (size_t i = 0; i < found.size(); ++i)
                                {
                                    const auto& c = found[i];

                                    if (c.reads == 0)
                                    {
                                        ImGui::TextDisabled(Localization::Tr("%zu. %s -- not read yet"), (size_t) c.id,
                                                            c.shape.c_str());
                                        continue;
                                    }

                                    // Moving is the whole signal, so it is the thing that is coloured.
                                    ImGui::TextColored(
                                        c.moves ? ImVec4(0.45f, 0.8f, 0.45f, 1.0f) : ImVec4(0.6f, 0.6f, 0.6f, 1.0f),
                                        Localization::Tr("%zu. %s = %.5f  (seen %.5f..%.5f) %s"), (size_t) c.id,
                                        c.shape.c_str(), c.latest, c.lowest, c.highest,
                                        c.moves ? Localization::Tr("MOVES") : Localization::Tr("flat so far"));
                                }

                                ImGui::TextDisabled(
                                    Localization::Tr("Walk from shade into daylight. A real exposure moves."));
                                ImGui::TextDisabled(
                                    Localization::Tr("One that only ever climbs is a counter, not an exposure."));
                            }

                            ImGui::TreePop();
                        }
                    }
                }
            }
        }

        ImGui::SeparatorText(Localization::Tr("Measurements and diagnostics"));

        RenderReplayRecorder(config, nativeVulkan);

        // "Measure detail" (D3D12 only, under Compare)
        if (!nativeVulkan)
        {
            const auto mStatus = DlssNr::GetDetailMeasureStatus();
            if (mStatus.running)
            {
                char progressText[64];
                snprintf(progressText, sizeof(progressText), "Measuring detail (%u of %u)...", mStatus.samples,
                         mStatus.total);
                ImGui::ProgressBar(mStatus.progress, ImVec2(-FLT_MIN, 0.0f), progressText);
                if (ImGui::SmallButton(Localization::Label("Cancel##measureDetail")))
                    DlssNr::CancelMeasureDetail();
            }
            else
            {
                if (DlssNr::DetailMeasureAvailable())
                {
                    if (ImGui::Button(Localization::Label("Measure detail")))
                        DlssNr::StartMeasureDetail();

                    HelpMarker(
                        "Measures NR's output on the scene on screen at the current settings for 60 evaluations, "
                        "against the game's own frame (ideally with Hold frame on):\n"
                        "  - Detail: fine band detail added (sigma ~1.2 px vs ~3 px)\n"
                        "  - Flicker: frame-to-frame output change beyond input change\n"
                        "  - Colour: saturation change and warmth shift\n"
                        "  - Shadows: darkening and crushed share\n"
                        "Results are compared against the previous measurement.");
                }

                if (mStatus.endReason != nullptr)
                    ImGui::TextDisabled("%s", Localization::Tr(mStatus.endReason));

                if (mStatus.initFailed)
                {
                    ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s",
                                       Localization::Tr("Measure detail: failed to initialize compute pass"));
                }
            }

            if (mStatus.latest.samples > 0)
            {
                ImGui::TextWrapped("%s", mStatus.detailWords.c_str());
                ImGui::TextWrapped("%s", mStatus.flickerWords.c_str());
                ImGui::TextWrapped("%s", mStatus.colourWords.c_str());
                ImGui::TextWrapped("%s", mStatus.shadowWords.c_str());
                if (mStatus.hasPrevious && !mStatus.compareWords.empty())
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.4f, 0.8f, 1.0f, 1.0f));
                    ImGui::TextWrapped("%s", mStatus.compareWords.c_str());
                    ImGui::PopStyleColor();
                }
            }

            // The pulse metric (docs/dlssnr/design/pulse-metric.md), beside the other measurement. It runs after the
            // D3D12 resolve, so it is not offered under the driver proxy, which returns before it, nor in a build
            // without its shader (DEVELOPMENT.md rule 2). The reading is shown only while it is on.
            if (DlssNr::PulseAvailable() && !config->DlssNrUseProxy.value_or_default())
            {
                bool pulse = config->DlssNrPulseMetric.value_or_default();
                if (MenuLayout::Checkbox(Localization::Label("Measure the light step###nrPulseMetric"), &pulse))
                    config->DlssNrPulseMetric = pulse;

                HelpMarker("How far the picture's light moves from one frame to the next because of the edit: the"
                           "\nchange of log2(output light / frame light), in stops, averaged over two seconds."
                           "\nFrames where the model ran and frames where model cadence carried its edit are kept"
                           "\napart, so the step on the model's frames against the carried ones is the cadence's"
                           "\npulse as a number. A still scene reads cleanest; a pan adds its own changes."
                           "\n\nOne small measuring pass a frame while on. Also logged every 10 seconds.");

                if (pulse)
                {
                    const auto pStatus = DlssNr::GetPulseStatus();
                    if (pStatus.failed)
                        ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s",
                                           Localization::Tr("Light step: the measuring pass could not be built."));
                    else if (pStatus.running)
                        ImGui::TextWrapped("%s", pStatus.words.c_str());
                }
            }
        }

        // The last entry only while peripheral compression is switched on, on D3D12: without it there is no packed
        // input, and the pass hands DebugView 4 to the shader unchanged, which composes the frame as it does at 0
        // -- so that is how the combo shows it, rather than as an entry it does not list.
        static const char* debugNames[] = { Localization::Label("Off"),
                                            Localization::Label("Proxy (what the model sees)"),
                                            Localization::Label("Model output (raw)"),
                                            Localization::Label("Difference (amplified)"),
                                            Localization::Label("Packed model input") };
        const bool packedView = config->DlssNrPeripheryCompression.value_or_default() && !nativeVulkan;
        const int storedView = (int) config->DlssNrDebugView.value_or_default();
        int debugView = !packedView && storedView == 4 ? 0 : storedView;
        if (ImGui::Combo(MenuLayout::FieldLabel(Localization::Label("Debug view")), &debugView, debugNames,
                         packedView ? IM_ARRAYSIZE(debugNames) : IM_ARRAYSIZE(debugNames) - 1))
            config->DlssNrDebugView = (uint32_t) debugView;

        HelpMarker("Proxy is the picture handed to the model -- if that looks wrong, the white point"
                   "\nis wrong and nothing downstream can be judged."
                   "\n\nDifference shows what the model actually changed, amplified twenty times and"
                   "\ncentred on grey. A flat grey frame there means it is doing nothing.");

        if (packedView && debugView == 4)
            ImGui::TextDisabled("%s", Localization::Tr("Packed model input: what the model was handed, edges squeezed, "
                                                       "stretched over the frame."));

        ImGui::PopItemWidth();
    }
}

} // namespace DlssNr
