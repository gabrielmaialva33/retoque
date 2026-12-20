#pragma once

#include "SysUtils.h"
#include "State.h"
#include "dlssnr/DlssNr_PassSettings.h"

#include <atomic>
#include <mutex>

#include <optional>
#include <filesystem>

enum HasDefaultValue
{
    WithDefault,
    NoDefault,
    SoftDefault // Change always gets saved to the config
};

template <class T, HasDefaultValue defaultState = WithDefault> class CustomOptional : public std::optional<T>
{
  private:
    T _defaultValue;
    std::optional<T> _configIni;
    bool _volatile;

  public:
    CustomOptional(T defaultValue)
        requires(defaultState != NoDefault)
        : std::optional<T>(), _defaultValue(std::move(defaultValue)), _configIni(std::nullopt), _volatile(false)
    {
    }

    CustomOptional()
        requires(defaultState == NoDefault)
        : std::optional<T>(), _defaultValue(T {}), _configIni(std::nullopt), _volatile(false)
    {
    }

    // Prevents a change from being saved to ini
    constexpr void set_volatile_value(const T& value)
    {
        if (!_volatile)
        { // make sure the previously set value is saved
            if (this->has_value())
                _configIni = this->value();
            else
                _configIni = std::nullopt;
        }
        _volatile = true;
        std::optional<T>::operator=(value);
    }

    // Prevents the reset from being saved to ini
    constexpr void reset_volatile()
    {
        if (!_volatile)
        {
            if (this->has_value())
                _configIni = this->value();
            else
                _configIni = std::nullopt;
        }
        _volatile = true;
        std::optional<T>::reset();
    }

    // Use this when first setting a CustomOptional
    constexpr void set_from_config(const std::optional<T>& opt)
    {
        if (!this->has_value())
        {
            _configIni = opt;
            std::optional<T>::operator=(opt);
        }
    }

    constexpr CustomOptional& operator=(const T& value)
    {
        _volatile = false;
        std::optional<T>::operator=(value);
        return *this;
    }

    constexpr CustomOptional& operator=(T&& value)
    {
        _volatile = false;
        std::optional<T>::operator=(std::move(value));
        return *this;
    }

    constexpr CustomOptional& operator=(const std::optional<T>& opt)
    {
        _volatile = false;
        std::optional<T>::operator=(opt);
        return *this;
    }

    constexpr CustomOptional& operator=(std::optional<T>&& opt)
    {
        _volatile = false;
        std::optional<T>::operator=(std::move(opt));
        return *this;
    }

    // Needed for string literals for some reason
    constexpr CustomOptional& operator=(const char* value)
        requires std::same_as<T, std::string>
    {
        _volatile = false;
        std::optional<T>::operator=(T(value));
        return *this;
    }

    constexpr T value_or_default() const&
        requires(defaultState != NoDefault)
    {
        return this->has_value() ? this->value() : _defaultValue;
    }

    constexpr T value_or_default() &&
        requires(defaultState != NoDefault)
    {
        return this->has_value() ? std::move(this->value()) : std::move(_defaultValue);
    }

    constexpr std::optional<T> value_for_config()
        requires(defaultState == WithDefault)
    {
        if (_volatile)
        {
            if (_configIni != _defaultValue)
                return _configIni;

            return std::nullopt;
        }

        if (!this->has_value() || *this == _defaultValue)
            return std::nullopt;

        return this->value();
    }

    constexpr std::optional<T> value_for_config()
        requires(defaultState != WithDefault)
    {
        if (_volatile)
            return _configIni;

        if (this->has_value())
            return this->value();

        return std::nullopt;
    }

    constexpr T value_for_config_or(T other)
    {
        auto option = value_for_config();

        if (option.has_value())
            return option.value();
        else
            return other;
    }
};

constexpr inline int UnboundKey = -1;
constexpr uint32_t NV_PRESET_LATEST = 0x00FFFFFF;

enum FpsOverlayPos : uint32_t
{
    FpsOverlayPos_TopLeft,
    FpsOverlayPos_TopRight,
    FpsOverlayPos_BottomLeft,
    FpsOverlayPos_BottomRight,
    FpsOverlayPos_TopCenter,
    FpsOverlayPos_BottomCenter,
    FpsOverlayPos_Custom, // FpsOverlayPosX/Y
    FpsOverlayPos_COUNT,
};

enum FpsOverlayShadow : uint32_t
{
    FpsOverlayShadow_Off,
    FpsOverlayShadow_Shadow,
    FpsOverlayShadow_Outline,
    FpsOverlayShadow_COUNT,
};

enum FpsOverlay : uint32_t
{
    FpsOverlay_JustFPS,
    FpsOverlay_Simple,
    FpsOverlay_Detailed,
    FpsOverlay_DetailedGraph,
    FpsOverlay_Full,
    FpsOverlay_FullGraph,
    FpsOverlay_LowLatencyTimings,
    FpsOverlay_Custom, // FpsOverlayRows and FpsOverlayFpsRow
    FpsOverlay_COUNT,
};

// What the FPS row shows with the FPS
enum FpsOverlayFpsRow : uint32_t
{
    FpsOverlayFpsRow_JustFps,   // Only the number
    FpsOverlayFpsRow_FrameTime, // The API, frame time, frame generation and upscaler
    FpsOverlayFpsRow_Average,   // The API, average FPS, frame generation and upscaler
    FpsOverlayFpsRow_COUNT,
};

// Output scaling downscaler
enum class Scaler : uint32_t
{
    FSR1 = 0,
    Bicubic = 1,
    CatmullRom = 2,
    Lanczos2 = 3,
    Lanczos3 = 4,
    Kaiser2 = 5,
    Kaiser3 = 6,
    Magic = 7,
    Count
};

enum class ForceReflex : uint32_t
{
    InGame,
    ForceDisable,
    ForceEnable,
    Count
};

enum class LFX1Mode : uint32_t
{
    Conservative,
    Aggressive,
    ReflexIDs,
    Count
};

enum class LowLatencyInput : uint32_t
{
    None,
    Auto,
    AntiLag2,
    Reflex,
    XeLL,
    UeLowLatency,
    OptiScaler, // OptiScaler's own Streamline (DLSSG output) when the game has no low latency of its own
    _
};

enum class LowLatencyMode : uint32_t
{
    None,
    Auto,
    LatencyFlex1, // The original LatencyFleX
    AntiLag2,
    XeLL,
    AntiLagVk,
    Reflex,
    FpsLimiter,
    LatencyFlex2, // OptiScaler's LatencyFleX 2, D3D12, D3D11 on DXVK and Vulkan
    _
};

// What fills the parts of the screen that nothing else covers, the values are the shaders' EdgeMode
enum class ReprojectionFill : uint32_t
{
    Debug = 0,
    StrechEdge = 1,
    Image = 2, // the image as it was rendered, not moved
    SoftEdge = 4,
};

template <> struct EnumConfig<ReprojectionFill>
{
    static constexpr auto default_value = ReprojectionFill::Image;

    static constexpr std::pair<ReprojectionFill, std::string_view> mapping[] = {
        { ReprojectionFill::StrechEdge, "strech" },
        { ReprojectionFill::Image, "image" },
        { ReprojectionFill::Debug, "debug" },
        { ReprojectionFill::SoftEdge, "soft" }
    };
};

// How the DLSS-NR model is reached on the D3D12 route ([DlssNr] ModelLoader). See
// dlssnr/DlssNr_DirectRuntime.h.
enum class NrModelLoader : uint32_t
{
    Forwarder, // nvngx.dll_dlssnr.dll makes the calls
    Direct,    // OptiScaler makes them, answering the model's caller check itself
};

template <> struct EnumConfig<NrModelLoader>
{
    static constexpr auto default_value = NrModelLoader::Forwarder;

    static constexpr std::pair<NrModelLoader, std::string_view> mapping[] = { { NrModelLoader::Forwarder, "forwarder" },
                                                                              { NrModelLoader::Direct, "direct" } };
};

// How the moved image, the frame generation and cache fills and the edge fill meet, the values are the shaders'
// EdgeBlend
enum class ReprojectionBlend : uint32_t
{
    None,
    Dithering,
    Noise,
    Crossfade,
};

template <> struct EnumConfig<ReprojectionBlend>
{
    static constexpr auto default_value = ReprojectionBlend::Dithering;

    static constexpr std::pair<ReprojectionBlend, std::string_view> mapping[] = {
        { ReprojectionBlend::None, "none" },
        { ReprojectionBlend::Dithering, "dithering" },
        { ReprojectionBlend::Noise, "noise" },
        { ReprojectionBlend::Crossfade, "crossfade" }
    };
};

// What the presented frame gets warped to
enum class ReprojectionSource : uint32_t
{
    Auto,   // Mouse, Camera while 3rd person is detected
    Mouse,  // rotation from the mouse movement
    Camera, // the newest camera the game has given
};

template <> struct EnumConfig<ReprojectionSource>
{
    static constexpr auto default_value = ReprojectionSource::Auto;

    static constexpr std::pair<ReprojectionSource, std::string_view> mapping[] = {
        { ReprojectionSource::Auto, "auto" },
        { ReprojectionSource::Mouse, "mouse" },
        { ReprojectionSource::Camera, "camera" }
    };
};

// How much of the camera movement the warp to a newer game camera follows
enum class ReprojectionCameraTranslation : uint32_t
{
    Full,
    OrbitOnly, // only the movement that comes from the rotation around the orbit pivot
    None,
};

template <> struct EnumConfig<ReprojectionCameraTranslation>
{
    static constexpr auto default_value = ReprojectionCameraTranslation::Full;

    static constexpr std::pair<ReprojectionCameraTranslation, std::string_view> mapping[] = {
        { ReprojectionCameraTranslation::Full, "full" },
        { ReprojectionCameraTranslation::OrbitOnly, "orbit" },
        { ReprojectionCameraTranslation::None, "none" }
    };
};

enum class MenuTheme : uint32_t
{
    Dark,
    Light,
    Modern, // Comes with its own colors, font and sizes
};

template <> struct EnumConfig<MenuTheme>
{
    static constexpr auto default_value = MenuTheme::Dark;

    static constexpr std::pair<MenuTheme, std::string_view> mapping[] = { { MenuTheme::Dark, "dark" },
                                                                          { MenuTheme::Light, "light" },
                                                                          { MenuTheme::Modern, "modern" } };
};

class Config
{
  public:
    Config();

    // Init flags
    CustomOptional<bool, NoDefault> DepthInverted;
    CustomOptional<bool, NoDefault> AutoExposure;
    CustomOptional<bool, NoDefault> HDR;
    CustomOptional<bool, NoDefault> JitterCancellation;
    CustomOptional<bool, NoDefault> DisplayResolution;
    CustomOptional<bool, NoDefault> DynamicResolution;
    CustomOptional<bool, NoDefault> DisableReactiveMask;
    CustomOptional<float> DlssReactiveMaskBias { 0.45f };

    // Logging
    CustomOptional<bool> LogToFile { false };
    CustomOptional<bool> LogD3D12Dred { false };
    CustomOptional<bool> LogToConsole { false };
    CustomOptional<bool> LogToDebug { false };
    CustomOptional<bool> LogToNGX { false };
    CustomOptional<bool> OpenConsole { false };
    CustomOptional<bool> DebugWait { false }; // not in ini
    CustomOptional<int> LogLevel { 0 };
    CustomOptional<std::wstring> LogFileName { L"OptiScaler.log" };
    CustomOptional<bool> LogSingleFile { true };
    CustomOptional<bool> LogAsync { false };
    CustomOptional<int> LogAsyncThreads { 4 };
    CustomOptional<bool> CreateDumps { false };

    // XeSS
    CustomOptional<bool> XeSSUnrealDepth { true };
    CustomOptional<bool> BuildPipelines { true };
    CustomOptional<int32_t> NetworkModel { 0 };
    CustomOptional<bool> CreateHeaps { true };

    // --- DLSS 5 Neural Rendering (retoque/dlssnr) --- removable as one block -----------------
    // DLSS Neural Rendering: a detail-synthesis pass over the upscaler's output. Off by default -- it is
    // an undocumented feature driven directly through its snippet, not something NVIDIA exposes.
    CustomOptional<bool> DlssNrEnabled { false };
    // Session guard: after a session that ended without closing while NR ran, keep NR off for the next
    // launch (this session only, the ini is not rewritten) and say why. See dlssnr/DlssNr_Session.h.
    CustomOptional<bool> DlssNrSessionGuard { false };
    // When another DLSS 5 neural producer is loaded in this process (a ReShade add-on such as renodx-dlss5, or
    // AMDLSS5), hand NR to it for this session instead of running a second neural pass over the same frame. See
    // dlssnr/DlssNr_Consumers.h. False keeps ours running beside it (the frame gets two passes).
    CustomOptional<bool> DlssNrYieldToAddons { true };
    // The keys a game needs before NR can run in it at all (HookMethod=2 for a D3D11 game with no upscaler, the
    // Vulkan present host for DOOM Eternal, ...), applied at start-up only where the user's ini leaves them unset,
    // and never written back. Also finds Proton's nvapi64.dll for a prefix Proton gave none. Only with NR on. See
    // dlssnr/DlssNr_GameProfiles.h and docs/dlssnr/design/game-profiles.md.
    CustomOptional<bool> DlssNrGameProfiles { true };
    CustomOptional<bool> DlssNrShowAllSettings { false }; // Menu preference only.
    // D3D12 DRED (auto-breadcrumbs and page-fault tracking) for chasing a device removal; costs a little on
    // every command list, so off by default. See dlssnr/DlssNr_Dred.h.
    CustomOptional<bool> DlssNrDred { false };
    // Optional NR after native Ray Reconstruction (DX12).
    CustomOptional<bool> DlssNrApplyAfterRR { false };
    CustomOptional<unsigned int> DlssNrRRPasses { 1 };
    // Unset (auto) follows the same GPU rule as WorkingScale: read it through DlssNr::RRWorkingScale()
    // (dlssnr/DlssNr_WorkingScale.h). SoftDefault for the same reason: an explicit 1.0 on a card where
    // auto is 0.5 must survive a save. docs/dlssnr/design/working-scale-auto.md has the change.
    CustomOptional<float, SoftDefault> DlssNrRRWorkingScale { 1.0f };
    // docs/dlssnr/design/pause-without-frame-gen.md: skip the pass while the game has turned its own DLSS-G off
    // (menus, cutscenes), once it was seen on. Never while our menu is open.
    CustomOptional<bool> DlssNrPauseWithoutFrameGen { false };
    // docs/dlssnr/design/release-when-off.md: with NR switched off, retire the model feature and textures still in
    // video memory once NR has been off 3 s and memory is tight (under 1 GiB of DXGI budget headroom, or DLSS-G
    // reported eWarnOutOfVRAM in the last 10 s), through the retirement path a rebuild already uses; re-enabling
    // NR rebuilds them on the next frame. Quick toggles never free. D3D12 only; native Vulkan stays resident.
    CustomOptional<bool> DlssNrReleaseWhenOff { false };
    // Toggles the pass in game. Unbound by default -- a key that does something unexpected is worse
    // than one that does nothing.
    CustomOptional<int> DlssNrToggleKey { UnboundKey };
    // 0 Auto, 1 Upscaled, 2 Present (swapchain backbuffer). Default 1.
    CustomOptional<uint32_t> DlssNrHookMethod { 1 };
    // Present hook: require DLSS temporal inputs or fall back to zero/dummy guides. Default false.
    CustomOptional<bool> DlssNrRequireDlss { false };
    CustomOptional<bool> DlssNrPresentGuideGrowth { false };
    CustomOptional<bool> DlssNrPresentSlGuides { false };
    // Startup-only D3D12 observer: constant (default) or log; never hands depth to NR.
    CustomOptional<std::string> DlssNrPresentDepth { std::string("constant") };
    // Present hosts on zero guides: start the model's history over every frame. Default false.
    CustomOptional<bool> DlssNrZeroGuideReset { false };
    // Present hosts with no game guides: estimate motion from the frames themselves and hand it to the
    // model instead of zero motion (synthesized-motion.md). Experimental. Default false.
    CustomOptional<bool> DlssNrSynthMotion { false };
    // Present hosts: keep the model off pixels that stay still while the scene around them moves -- the
    // interface -- through its UI correction (hud-protection.md). Experimental. Default false.
    CustomOptional<bool> DlssNrUiProtection { false };
    // Mask inspection, slice 0 (character-inspector.md): off (default) or log. log says, in the log only, which
    // protections a recorded D3D12 present frame was sent with; it reads no pixel and changes none. Any other text
    // is off, and the text asked for is what is saved, never what it resolved to.
    CustomOptional<std::string> DlssNrMaskInspection { std::string("off") };
    // Below the frame's size (WorkingScale < 1): resample depth and motion to the model's working size
    // instead of handing it frame-size guides for a smaller colour (reduced-scale-guides.md). Needs the
    // guide resample's bytecode; without it the frame-size guides stay. Default true.
    CustomOptional<bool> DlssNrMatchGuides { true };
    // Express the game's motion-vector scale in pixels of the motion texture the model is handed,
    // measured against the size the vectors come in (render size for low-resolution vectors).
    // false restores working / frame, which shrank every low-resolution vector below 100%. Default true.
    CustomOptional<bool> DlssNrRenderMotionScale { true };
    // Which estimator SynthMotion uses: auto, ffx (the FidelityFX optical-flow port on the shader cores),
    // nvofa (NVIDIA's Optical Flow Accelerator through nvofapi64.dll; falls back to ffx when that is
    // missing). auto means ffx for now. Read when the estimator is built.
    CustomOptional<std::string> DlssNrSynthMotionSource { std::string("auto") };
    // Present hook: wait for GPU completion before flip. Default true.
    CustomOptional<bool, NoDefault> DlssNrPresentSync; // unset: auto, see DlssNr_PresentSync.h
    // Present hosts (D3D12 swapchain and the D3D11 bridge): convert an HDR10 (PQ, Rec.2020) or scRGB swapchain's frame
    // into linear light for the pass and back again, instead of declining it. Off by default until a measured run on
    // real HDR; off, the frame and the decline texts are what they were. docs/dlssnr/design/hdr-present-conversion.md.
    CustomOptional<bool> DlssNrHdrPresent { false };
    CustomOptional<uint32_t> DlssNrPreset { 0 };
    CustomOptional<float> DlssNrIntensity { 1.0f };
    // 0 default (standard), 1 natural, 2 cinematic -- the model's own processing profiles.
    CustomOptional<uint32_t> DlssNrStyle { 0 };
    CustomOptional<float> DlssNrLocalStructure { 1.0f };
    CustomOptional<float> DlssNrLocalTone { 1.0f };
    // -1 means follow local structure, which is the model's own default. It is not a strength of zero.
    CustomOptional<float> DlssNrSkinStructure { -1.0f };
    CustomOptional<bool> DlssNrAutoMask { true };

    // How much of the model's edit reaches the frame. Separated because detail synthesis is a luminance
    // edit and any colour shift is usually the part you do not want, and allowed past 1.0 because
    // exaggerating an edit is the only honest way to see whether there is one.
    CustomOptional<float> DlssNrTransferStrength { 1.0f };
    CustomOptional<float> DlssNrColourStrength { 1.0f };

    // The RenoDX reversible proxy mode. 0 = today's soft-knee encode + our composition (default,
    // byte-identical); 1 = unclipped Neutwo proxy + our composition; 2 = Neutwo proxy + pure-inverse
    // replace. An in-game A/B and a way back. Default 0 = byte-identical to before.
    CustomOptional<uint32_t> DlssNrReversibleMode { 0 };

    // Whether the model's edit is applied. Off keeps the pass running (so Hold frame works) but shows
    // the clean upscaler frame -- for A/B'ing NR on/off on a frozen frame. Default true.
    CustomOptional<bool> DlssNrApplyModel { true };

    // Frame hold: freeze the NR pass's input so a live setting change re-renders the SAME frame -- the
    // only clean way to A/B our settings. A live testing toggle, not really a saved preference; off by
    // default. See docs/dlssnr/design/frame-hold.md.
    CustomOptional<bool> DlssNrHoldFrame { false };

    // The output stabilizer: holds a pixel's shown picture while the model's input there did not change,
    // and shows the model's answer as it is where it did. Strength 0 is off -- nothing allocated, nothing
    // dispatched; 1 holds a still pixel outright. Tolerance is how far the input may drift, relative to
    // its brightness, before a pixel counts as moved. D3D12 only. See docs/dlssnr/design/output-stabilizer.md.
    CustomOptional<float> DlssNrStabilizerStrength { 0.0f };
    CustomOptional<float> DlssNrStabilizerTolerance { 0.05f };

    // Model cadence: run the model on one frame in N and carry its edit along the game's motion onto the
    // frames in between. An FPS option that costs stability in motion, not an accumulator. 1 is every
    // frame -- off, nothing allocated, nothing dispatched; 2..4 are allowed, anything else reads as 1.
    // It stands down while frame generation is active unless CadenceWithFrameGen is true, because frame
    // times then alternate long and short and DLSS-G cannot pace through that. D3D12 only. See
    // docs/dlssnr/design/model-cadence.md.
    CustomOptional<uint32_t> DlssNrCadence { 1 };
    CustomOptional<bool> DlssNrCadenceWithFrameGen { false };

    // Smoothing for model cadence, on its own frames only: a new model answer is walked in from the carried edit over
    // the whole interval instead of replacing it at once, and the mean light of what the cadence shows may move by at
    // most 1.5 stops a second while the frame's own light holds still. Display only; the stored edit and the model's
    // history stay the model's own. Off by default, and it only acts once Cadence is above 1, also off by default.
    // See docs/dlssnr/design/cadence-smoothing.md.
    CustomOptional<bool> DlssNrCadenceSmoothing { false };
    // Adaptive cadence: Cadence becomes the longest interval, shortened when sampled motion or rejected carry is high
    // and lengthened again after 300 ms of calm. D3D12 only; needs tracked recording from startup. Off by default.
    // See docs/dlssnr/design/cadence-adaptive.md.
    CustomOptional<bool> DlssNrCadenceAdaptive { false };

    // The pulse metric: the light step per frame -- the change, in stops, of log2(output light / frame light) from one
    // frame to the next -- split into model frames and carried frames, so model cadence's pulse is a number. One
    // small reduction a frame while on, read back a few frames late; off builds and records nothing. Shown in the
    // menu and logged at most every 10 s. D3D12 only. See docs/dlssnr/design/pulse-metric.md.
    CustomOptional<bool> DlssNrPulseMetric { false };

    // The exposure governor: with WhitePointSource=1 the white point the pass applies moves toward the one the game's
    // exposure implies at 4 stops a second up and 0.5 down, holds inside a 0.15 stop band, holds through a frame whose
    // exposure reads as a black frame or a loading screen, and starts again from the game's reset. The game's reading
    // is untouched; only what is applied is limited. It takes the white point from the CPU meter (a few frames late)
    // instead of the shader's zero-latency read. D3D12 only. Off by default, which is the white point as it was.
    // See docs/dlssnr/design/exposure-governor.md.
    CustomOptional<bool> DlssNrExposureGovernor { false };

    // The light limiter at any cadence: the cadence smoothing's limiter, which held the mean light of what the cadence
    // shows to 1.5 stops a second while the frame's own light holds still, on the answer of any frame -- so a default
    // single pass on every frame has it too. 0 off; 1 the whole picture's light; 2 the light of each 32 pixel tile
    // (Skynizz's anti light pop-in: 0.75 stops a second where the tile's own light held still, released by a real
    // change or by motion), the band a tile wide and the detail finer than it untouched. Display only: the model's own
    // history stays the model's. Anything else reads as 0. D3D12 only. Off allocates and dispatches nothing. See
    // docs/dlssnr/design/light-limiter.md.
    CustomOptional<uint32_t> DlssNrLightLimiter { 0 };

    // Detail stability: a temporal filter on the model's edit (log of its answer over its input) with the history
    // reprojected by the game's motion vectors, clipped to the current 3x3 and rejected where the input moved under it,
    // so fine detail that the model re-decides every frame stops boiling. Blend is the weight of the current frame per
    // frame (0.05 to 1, 0.15 by default; 1 is no filter). Hold repeats shows an input frame that repeats exactly as it
    // was before. It needs the game's depth and motion and stands down before the upscaler, with a cadence above 1 and
    // with frame generation. Display only: the model's own history stays the model's. D3D12 only. Off by default, which
    // changes nothing. This is not the temporal filtering of the answer that README.md records as a dead end: see
    // docs/dlssnr/design/detail-stability.md.
    CustomOptional<bool> DlssNrDetailStability { false };
    CustomOptional<float> DlssNrDetailStabilityBlend { 0.15f };
    CustomOptional<bool> DlssNrDetailStabilityHold { false };

    // When the pass skips frames between frames it runs on -- a refused recording, a settling gate, anything that
    // leaves the game's own frame in place -- the picture alternates the model's with the plain one. With this on, an
    // alternation (three runs of skipped frames between runs of the pass inside 32 evaluations) holds the pass off for
    // one second, with a status, instead of alternating every frame; the history is reset when it resumes. The
    // alternation is counted and logged either way. D3D12 only. Off by default, which changes nothing. See
    // docs/dlssnr/design/frame-breaks.md.
    CustomOptional<bool> DlssNrSkipStandDown { false };

    // Batched resource barriers in the NR passes (docs/dlssnr/design/lean-barriers.md). On, adjacent D3D12
    // transition barriers are issued as one ResourceBarrier(count, barriers) call and adjacent Vulkan image
    // layout transitions as one vkCmdPipelineBarrier call, with the same barriers, states, order and
    // synchronisation stages as the single calls. Off (the default) each barrier is recorded exactly as
    // before, so the default path is byte-identical; the key exists to A/B the recording-side saving in game.
    CustomOptional<bool> DlssNrLeanBarriers { false };

    // The most the pass may multiply or divide a pixel by. A detail pass has no business restyling a
    // light source, whatever the model returns.
    CustomOptional<float> DlssNrMaxRatio { 2.0f };
    CustomOptional<float> DlssNrMinRatio { 0.0f };

    // NVIDIA's highlight recovery, from RTX Remix: after the composition, pixels that were very bright and
    // that the encode compressed hard are blended back toward the frame -- so the model's verdict on a pixel
    // whose brightness it was never shown (above all its colour) does not reach it. Linear HDR buffers only;
    // nothing on a frame the game already tone mapped. Off by default, which is the composition as it was.
    // docs/dlssnr/design/hdr-highlight-recovery.md.
    CustomOptional<bool> DlssNrHighlightRecovery { false };

    // The residual limit: how far, in stops, the model may move any pixel's light, either way, on the luminance ratio
    // the composition applies -- a flat bound inside the guard, against blotches and flicker where the model re-decides
    // a patch by a lot. 0 is off, which is the composition as it was; up to 2. Not applied by the replace curves
    // (ReversibleMode 2 and 4), which skip the composition. docs/dlssnr/design/residual-limit.md.
    CustomOptional<float> DlssNrResidualLimit { 0.0f };

    // How a model that worked below the frame's size is brought back. 0 classic, 1 matched
    // residual, 3 matched residual with a sharp (Catmull-Rom) enlargement of the edit, 2 matched residual
    // with the edit enlarged by a private DLSS Super Resolution -- the meaning upstream's multi-pass PR
    // gives it. 2 is D3D12 and its bridges only; native Vulkan, and any frame its DLSS cannot run on, get 1
    // (docs/dlssnr/design/dlss-enlargement.md). Only has an effect when Model resolution is under 100%.
    CustomOptional<uint32_t> DlssNrTransfer { 1 };

    // Measure the white point from the frame instead of taking it from the slider. On a frame the
    // game already tone mapped there is nothing to measure and this has no effect.
    //
    // Off by default, because it is not finished. The pass writes its result back into the same buffer
    // the meter reads, so with the pass running the meter is partly measuring its own output and the
    // two chase each other: Enshrouded, one session, 1545 samples spanning 0.01 to 97.9 with 57 jumps
    // beyond 1.5x in a single frame. Measured in the same spot seconds apart, 41.31 with the pass off
    // against 0.46 with it on. That is visible as the picture pumping and occasionally flickering.
    //
    // The slider is the supported control until the loop is broken. This stays as an opt-in so the
    // behaviour can still be looked at.

    // Take the white point from the game's own exposure texture instead of measuring or guessing.
    // Off by default until it has been seen to work in more than one game.
    CustomOptional<bool> DlssNrWhitePointFromExposure { true };

    // Ask the model, once, whether it will run on Direct3D 11 without the bridge.
    //
    // Off by default and deliberately so. Everything else this pass does reads memory it already owns;
    // this one initialises an NVIDIA subsystem on the game's live D3D11 device, in a process where the
    // D3D12 NGX instance is already running. It should return an error code and nothing more, but
    // "should" is doing work in that sentence and it ships into games nobody can test first.
    CustomOptional<bool> DlssNrProbeD3D11 { false };

    // 0 off, 1 the picture the model was shown, 2 its raw answer, 3 what it changed, amplified.
    CustomOptional<uint32_t> DlssNrDebugView { 0 };

    // Showing the pass against itself, without having to toggle it and remember what the last frame
    // looked like. 0 off, 1 side by side, 2 a wipe.
    //
    // Side by side squeezes the whole frame into each half, so it is a comparison rather than
    // something to play in. The wipe cuts one frame and resamples nothing, so it is; the split is a
    // stored setting and stays where it was put once the menu closes.
    CustomOptional<uint32_t> DlssNrCompare { 0 };
    CustomOptional<float> DlssNrCompareSplit { 0.5f };

    // Side by side only. 1 fits the whole frame at its right shape and accepts the bars; 2 fills
    // the half and crops the sides off instead.
    CustomOptional<float> DlssNrCompareZoom { 1.0f };

    // Which side the edited frame sits on, in both comparison modes.
    CustomOptional<bool> DlssNrCompareSwap { false };

    // Labels drawn onto the two sides of a comparison, so a screenshot still says which is which.
    // Drawn into the frame's own plane with a clip per side: in the wipe they are revealed and hidden
    // by the split exactly as the images are, and there is nothing to drag.
    CustomOptional<bool> DlssNrCompareTags { false };
    CustomOptional<float> DlssNrTagScale { 1.5f };

    // The fraction of the frame's resolution the model works at. The frame itself is never reduced --
    // only the model's contribution is computed small and enlarged, so the picture underneath is
    // untouched whatever this is set to. 1.0 is full resolution and behaves exactly as before.
    // Unset (auto) is not 1.0 everywhere: read it through DlssNr::WorkingScale(), which resolves auto
    // for the GPU (dlssnr/DlssNr_WorkingScale.h). SoftDefault because of that: an explicit 1.0 on a card
    // where auto is 0.5 must survive a save, and the WithDefault rule would write it back as auto.
    CustomOptional<float, SoftDefault> DlssNrWorkingScale { 1.0f };

    // Peripheral compression (docs/dlssnr/design/peripheral-compression.md): the model's input packed denser in
    // the centre than at the edges, its answer unpacked before the composition. D3D12, after the upscaler or
    // at present, not above Model resolution 100 and not with UseProxy. Off by default. The centre band
    // (percent of each axis kept at full density) and the work extent (percent of each axis the packed input
    // spans, before Model resolution) apply to both axes; work x 2 must be at least 100 + centre.
    CustomOptional<bool> DlssNrPeripheryCompression { false };
    CustomOptional<uint32_t> DlssNrPeripheryCenter { 80 };
    CustomOptional<uint32_t> DlssNrPeripheryWork { 90 };

    // Filter used for NR supersampling (working scale > 1): the model runs above native, and this is
    // the downscaler that averages its answer back to native. Independent of OutputScalingDownscaler
    // so NR and Output Scaling can run different filters at once. Lanczos3 is the sharp default.
    CustomOptional<Scaler> DlssNrScalingDownscaler { Scaler::Lanczos3 };

    // Where in the frame the model runs.
    //
    //   0  after the upscaler, over the finished display-resolution frame. The original design.
    //   1  before the upscaler, over the game's render-resolution colour. The model's edit is
    //      written to a private copy of that colour, and the upscaler is handed the copy in place
    //      of the game's buffer. The frame the model works on is then the render size rather than
    //      the display size, so its cost and memory fall with the upscaling ratio squared.
    //
    // Stage 1 is an experiment. The model is shown a jittered, pre-antialiasing frame it was not
    // trained on, and whatever it synthesises is then enlarged by the upscaler. Whether that looks
    // acceptable is exactly the question it exists to answer. Ray reconstruction evaluates are left
    // on stage 0 regardless: their colour input is undenoised.
    //
    // D3D12 and the two bridges only. Native Vulkan stays on stage 0.
    CustomOptional<uint32_t> DlssNrStage { 0 };

    // Where the pass runs used to have two keys: HookMethod above, and a DlssNrDx11BridgeHost that
    // gated the D3D11-to-D3D12 bridge. They named one quantity and split it by graphics API, so
    // configuring it correctly meant knowing which D3D version a title uses. HookMethod 2 now means
    // "at present" for both, and with_dx12/dx11_with_dx12_sc.cpp picks the transport. An ini that
    // still carries Dx11BridgeHost is inert rather than wrong.

    // The Vulkan present host (docs/dlssnr/design/nr-vulkan-present-host.md), stage 2. With Enabled, at start-up:
    // install a narrow interception of Vulkan creation, queue calls and present of its own, also under [Vulkan]
    // SkipHooks or the marker (which keep the rest of the vulkan-1.dll bundle off). At swapchain creation it adds
    // TRANSFER_SRC/TRANSFER_DST where the surface offers them; at present it copies the image into a work image of
    // its own and back unchanged, waiting on the application's semaphores and handing the present one of its own.
    // No NR yet. Not a placement control like HookMethod; it chooses whether this host exists. Read once, when
    // vulkan-1.dll is hooked. See dlssnr/DlssNr_VkPresentHost.h.
    CustomOptional<bool> DlssNrVulkanPresentHost { false };
    // Stage 4 (nr-vulkan-present-host.md): the pacer trace, and the pacer experiment's submission-only arm beside frame
    // generation. Read with the host, at start-up.
    CustomOptional<bool> DlssNrVulkanPresentTrace { false };
    CustomOptional<bool> DlssNrVulkanPresentFgTransport { false };

    // Ask the driver's own nvngx.dll whether it will dispatch Neural Rendering, once per session.
    //
    // Everything here drives the model's DLL directly through a forwarder, because the model refuses
    // callers whose module path does not contain "nvngx.dll". But the model ships inside the driver
    // store, and NVIDIA does not ship a feature DLL that no dispatcher can reach -- so the driver's
    // nvngx.dll may well know feature 18 already. If it does, the forwarder is unnecessary, the
    // signature question disappears, and users stop needing a 165 MB copy in every game folder.
    //
    // Off by default: it is a diagnostic, not a feature.
    CustomOptional<bool> DlssNrProxyProbe { false };

    // Run Neural Rendering through the driver's own nvngx.dll rather than through the forwarder.
    //
    // This is how DLSS itself is called. The forwarder exists only because driving the model
    // directly trips its caller check, and a probe showed the driver dispatches feature 18 already:
    // asking for 18 answers differently from asking for a feature that does not exist. OptiScaler
    // also already tells the driver where to look, since NVNGX_FeatureInfo_Paths carries the game
    // and OptiScaler folders into Init_Ext.
    //
    // Off until it is shown to produce the same picture. If it does, the forwarder can go.
    CustomOptional<bool> DlssNrUseProxy { false };

    // Which module makes the calls into the model on the D3D12 route (after-upscale pass, present pass,
    // D3D11 bridge host). "forwarder" is nvngx.dll_dlssnr.dll, as it has always been. "direct" makes
    // them from OptiScaler itself and satisfies the model's caller check by answering its own
    // GetModuleFileName imports (wilsjo2's technique), so the forwarder DLL is not needed for that
    // route. Native Vulkan and the D3D11 probe keep the forwarder either way. Forwarder by default
    // until direct has been measured in games. See dlssnr/DlssNr_DirectRuntime.h.
    CustomOptional<NrModelLoader> DlssNrModelLoader { NrModelLoader::Forwarder };

    // Which model file Retoque's loaders use (retoque/dlssnr/DlssNr_ModelFile.h): auto is nvngx_dlssnr.dll found as
    // always; otherwise a file name or relative path beside OptiScaler or the game, or an absolute path. Read at
    // start-up only (DlssNrModelFileAtStart); a change applies at the next start. Not written to the log's
    // parameter list, since it may be a path of the user's own.
    CustomOptional<std::string> DlssNrModelFile { std::string("auto") };
    // Native D3D11 POST-SR transport is startup opt-in; reload/save applies next launch.
    CustomOptional<bool> DlssNrDx11SceneStage { false };
    bool DlssNrDx11SceneStageAtStart() const { return _dlssNrDx11SceneStageAtStart; }

    const std::string& DlssNrModelFileAtStart() const { return _dlssNrModelFileAtStart; }

    // Look for the exposure the game computed but never handed to the upscaler.
    //
    // Off by default, and it has to be. Reading a resource the game owns means assuming what state
    // it is in, and unlike depth and motion vectors -- where NGX documents the contract -- a buffer
    // found by its shape comes with no promise at all. UNORDERED_ACCESS is the reasonable
    // assumption, since every candidate got here by having a UAV made on it, but it is an
    // assumption, and nobody who has not asked for the scan should be carrying that risk.
    //
    // It decides nothing either way. It watches and it reports, because the last two times a number
    // was inferred here it went straight into the interface and was wrong.
    CustomOptional<bool> DlssNrScanExposure { false };

    // Anchoring the scan: the white point that looked right, and the scan's value at that moment.
    //
    // The absolute white point cannot be derived from a buffer whose units are unknown. What CAN be
    // derived is every value after the first: if the scan's number halves, the scene got twice as
    // bright, and the white point follows -- whatever the number actually means, because only the
    // ratio is used and the units cancel.
    //
    // So the user sets it once, in one lighting condition, and presses a button. After that it stays
    // correct through every cave and every noon without being touched again. Which is also the shape
    // that makes per-game profiles work: one person anchors a game, everybody else gets the number.
    //
    // Zero means not anchored, and then nothing happens at all.
    // A lamp in the corner showing what the scan currently thinks the light is doing: red for dark,
    // green for full light, and the shades between. Off by default; it is for watching the thing
    // work, not for playing with.
    // Where the white point comes from. One control, because there is one answer.
    //
    //   0  the paper white slider, and nothing else
    //   1  the exposure the game hands the upscaler
    //   2  a buffer the scan found, anchored to a white point the user chose once
    //
    // This replaces two independent checkboxes that could both be on. They were made exclusive by
    // greying, which deadlocked -- each disabled the other, so once both were set the only way out
    // was a button the notice never mentioned -- and then by clearing, which silently undid a
    // setting the user had made. Both were attempts to stop an illegal state being REACHED. A single
    // choice cannot reach it: there is nothing to keep consistent, because there is only one value.
    CustomOptional<uint32_t> DlssNrWhitePointSource { 1 };

    CustomOptional<bool> DlssNrScanMeter { false };

    CustomOptional<float> DlssNrScanAnchorValue { 0.0f };      // legacy single anchor, migrated then unused
    CustomOptional<float> DlssNrScanAnchorWhitePoint { 0.0f }; // legacy single anchor, migrated then unused

    // The multi-point anchor table, serialised as "scan:white;scan:white;..." ascending. See
    // docs/dlssnr/design/multi-point-anchoring.md. Replaces the single pair above; a pre-existing single
    // anchor is migrated into a one-row table on first load.
    CustomOptional<std::string> DlssNrScanAnchors { std::string() };

    // Whether the scan's number rises or falls with the light.
    //
    // A found buffer carries no contract. Most engines store an exposure -- a multiplier that goes
    // DOWN as the scene gets brighter -- but some store its reciprocal, and nothing in the buffer
    // says which. Rather than guess and be silently wrong in half the games, this is one click: if
    // the picture moves the wrong way, flip it.
    CustomOptional<bool> DlssNrScanInverted { false };

    // Which scan candidate drives the white point: off (the default), the one with the widest travel, as ever; on,
    // the one whose value follows the light of the game's frame the way an exposure does, fitted on log scales with
    // eye-adaptation lag, and nothing until that fit is sure. Opt-in, D3D12, and it runs the pulse pass's measuring
    // reduction to read the frame's light. docs/dlssnr/design/exposure-scan-match.md; adapted from janblade's fork.
    CustomOptional<bool> DlssNrScanMatch { false };

    // The trim on an exposure-derived white point, kept apart from the manual divisor on purpose.
    //
    // These are two different quantities that happened to share one slider: the manual path wants an
    // absolute divisor on an open-ended linear buffer, which in Nioh 3 is about 240, and the exposure
    // path wants a multiplier on a number the game already supplied, where anything far from 1 is
    // a sign the read is wrong rather than a preference. Sharing one stored value meant touching the
    // slider in one mode silently destroyed the number found in the other.
    //
    // 1.0 is the identity: take the game's exposure exactly as given. That is the "safe value", and
    // it is safe by construction rather than by being written down somewhere.
    CustomOptional<float> DlssNrWhitePointTrim { 1.0f };

    // The scan's trim, kept apart from the exposure texture's.
    //
    // They are trims on different things and a value found against one is meaningless against the
    // other. Sharing one slider meant switching source silently carried a number across, so a
    // picture that had been tuned came back wrong for a reason nothing on screen explained.
    CustomOptional<float> DlssNrScanTrim { 1.0f };

    // Bounded, opt-in sequential model passes. Native Vulkan uses the master single pass.
    CustomOptional<uint32_t> DlssNrPasses { 1 };
    CustomOptional<bool> DlssNrIndividualPassSettings { false };
    // D3D12 interpass hand-off between sequential model passes (docs/dlssnr/design/2026-11-22-interpass-clamp.md):
    // PassClamp restores each pass's output hue-preservingly against that pass's own input; PassFeedback blends
    // toward that input (1.0 = unchanged). Both off by default.
    CustomOptional<bool> DlssNrPassClamp { false };
    CustomOptional<float> DlssNrPassFeedback { 1.0f };
    // De-jitter render-resolution motion vectors handed to post-upscale NR on D3D12
    // (docs/dlssnr/design/2026-11-22-dejitter-motion-vectors.md). Off by default.
    CustomOptional<bool> DlssNrDejitterMotionVectors { false };

    // Post-NR picture adjustments (docs/dlssnr/design/post-adjust.md): a display colour grade over the composed
    // output, evaluated analytically in one small D3D12 compute pass after composition, SDR and linear HDR. Every
    // control at 0 (its default) is no adjustment at all -- nothing is built, uploaded or dispatched, and the pass is
    // not offered on native Vulkan. Exposure is in EV (-3..+3); the rest are -1..+1. D3D12 only.
    CustomOptional<float> DlssNrPostExposure { 0.0f };
    CustomOptional<float> DlssNrPostBrightness { 0.0f };
    CustomOptional<float> DlssNrPostGamma { 0.0f };
    CustomOptional<float> DlssNrPostBlacks { 0.0f };
    CustomOptional<float> DlssNrPostWhites { 0.0f };
    CustomOptional<float> DlssNrPostContrast { 0.0f };
    CustomOptional<float> DlssNrPostTemperature { 0.0f };
    CustomOptional<float> DlssNrPostSaturation { 0.0f };

    // Opt-in timestamp collection. Interval counts each GPU timing stream's own eligible events (NR evaluations,
    // Present-route recordings, guide captures), never presented frames; the Present CPU stream does not use it.
    struct DlssNrGpuTimingSettings
    {
        bool Enabled = false;
        uint32_t Interval = 30;
    };
    CustomOptional<bool> DlssNrGpuTiming { false };
    CustomOptional<uint32_t> DlssNrGpuTimingInterval { 30 };
    DlssNrGpuTimingSettings GetDlssNrGpuTimingSettings() const;
    // Lock-free mirror of DlssNrGpuTiming, stored wherever the setting is written. Per-frame call sites check it
    // before taking the settings lock, so with timing off they read nothing and fill no sample metadata. A hint
    // only: GetDlssNrGpuTimingSettings() stays authoritative.
    bool DlssNrGpuTimingRequested() const { return _dlssNrGpuTimingRequested.load(std::memory_order_relaxed); }
    void SetDlssNrGpuTimingEnabled(bool enabled);
    void SetDlssNrGpuTimingInterval(uint32_t interval);

    DlssNrPassSnapshot GetDlssNrPassSnapshot() const;
    DlssNrResolvedPassSettings GetDlssNrPassSettings(uint32_t passIndex) const;
    DlssNrResolvedPassSettings GetDlssNrMasterSettings() const;
    DlssNrPassSettings GetDlssNrPassOverrides(uint32_t passIndex) const;
    void SetDlssNrPassOverrides(uint32_t passIndex, DlssNrPassSettings settings);
    void ClearDlssNrPassOverrides(uint32_t passIndex);
    uint32_t GetDlssNrPassCount() const;
    void SetDlssNrPassCount(uint32_t count);
    void SetDlssNrIndividualPassSettings(bool enabled);

    // Short transactions only. Never hold this lock while acquiring the NR renderer lock.
    template <class T> void SetDlssNrMasterSetting(CustomOptional<T> Config::* member, T value)
    {
        const std::lock_guard lock(_dlssNrPassSettingsMutex);
        this->*member = value;
    }

    // Multiplies the (auto or manual) white point before the encode: what the model considers "white".
    // Higher means highlights sit lower on the curve and the model treats them as less extreme.
    CustomOptional<float> DlssNrWhitePointScale { 1.0f };

    // Kernel-variant census and per-group GPU timing of the DLSS-NR model (docs/dlssnr/design/vit-skip.md).
    // Samples 3 consecutive evaluations out of every 240, logging execution breakdown.
    CustomOptional<bool> DlssNrKernelProfile { false };

    // --- end DLSS 5 Neural Rendering -------------------------------------------------------------

    // --- LSFG study (retoque/lsfg, branch study/lsfg-d3d12) --- removable as one block --------------
    // Lossless Scaling's frame generation (LSFG 3.1) as FSR-FG's interpolator: with FGOutput=fsrfg, LSFG replaces
    // FFX's interpolation and FFX keeps the swapchain, pacing and UI composition: x2 (Multiplier below for x3/x4). Off
    // by default; off, FSR-FG runs exactly as before. tools/lsfg-study/OPTI_INTEGRATION.md, option (b).
    CustomOptional<bool> LsfgEnabled { false };
    // LSFG's flow scale: the size of its internal pyramids relative to the frame. 0.25..1.0, clamped.
    CustomOptional<float> LsfgFlowScale { 1.0f };
    // The performance variants (half the feature channels): cheaper, softer motion.
    CustomOptional<bool> LsfgPerformanceMode { false };
    // Folder holding the precompiled DXIL, one <resource id>.cso per shader, converted on this machine from the
    // user's own lsfg-vk.dll (tools/lsfg-study/convert.py). Unset: LSFG refuses and FFX interpolates.
    CustomOptional<std::wstring, NoDefault> LsfgShaderDir;
    // Path to lsfg-vk.dll (or Lossless.dll, or the Lossless Scaling folder). Unset: auto-detects from Steam
    // library folders and Wine Z: drive paths.
    CustomOptional<std::wstring, NoDefault> LsfgDllPath;
    // 2 (x2, FFX's swapchain, as above), 3 or 4: one or two more generated frames per real frame, presented by our
    // fork of FFX's swapchain (retoque/lsfg/presenter, tools/lsfg-study/MFG_PRESENTER.md). Which swapchain runs is
    // decided when the first FG swapchain is created: started at 3 or 4, every value applies at the next frame (2 as
    // N = 1 through the fork); started at 2, 3 and 4 take a restart. In the LSFG menu. Anything else is ignored.
    CustomOptional<int> LsfgMultiplier { 2 };
    // --- end LSFG study ----------------------------------------------------------------------------

    // DLSS
    CustomOptional<bool> DLSSEnabled { true };
    CustomOptional<bool> RenderPresetOverride { false };
    CustomOptional<uint32_t> RenderPresetForAll { 0 };
    CustomOptional<uint32_t> RenderPresetDLAA { 0 };
    CustomOptional<uint32_t> RenderPresetUltraQuality { 0 };
    CustomOptional<uint32_t> RenderPresetQuality { 0 };
    CustomOptional<uint32_t> RenderPresetBalanced { 0 };
    CustomOptional<uint32_t> RenderPresetPerformance { 0 };
    CustomOptional<uint32_t> RenderPresetUltraPerformance { 0 };

    // DLSSD
    CustomOptional<bool> DLSSDSm86Passthrough { true };
    CustomOptional<bool> DLSSDRenderPresetOverride { false };
    CustomOptional<uint32_t> DLSSDRenderPresetForAll { 0 };
    CustomOptional<uint32_t> DLSSDRenderPresetDLAA { 0 };
    CustomOptional<uint32_t> DLSSDRenderPresetUltraQuality { 0 };
    CustomOptional<uint32_t> DLSSDRenderPresetQuality { 0 };
    CustomOptional<uint32_t> DLSSDRenderPresetBalanced { 0 };
    CustomOptional<uint32_t> DLSSDRenderPresetPerformance { 0 };
    CustomOptional<uint32_t> DLSSDRenderPresetUltraPerformance { 0 };

    // Nukems
    CustomOptional<bool> NvngxFGMakeDepthCopy { false };

    // Libraries
    CustomOptional<std::wstring, NoDefault> MainDllPath;
    CustomOptional<std::wstring, NoDefault> FfxDx12Path;
    CustomOptional<std::wstring, NoDefault> FfxDx12SRPath;
    CustomOptional<std::wstring, NoDefault> FfxDx12FGPath;
    CustomOptional<std::wstring, NoDefault> FfxDx12RRPath;
    CustomOptional<std::wstring, NoDefault> FfxDx12RCPath;
    CustomOptional<std::wstring, NoDefault> FfxVkPath;
    CustomOptional<std::wstring, NoDefault> FfxVkSRPath;
    CustomOptional<std::wstring, NoDefault> FfxVkFGPath;
    CustomOptional<std::wstring, NoDefault> XeSSLibrary;
    CustomOptional<std::wstring, NoDefault> XeFGLibrary;
    CustomOptional<std::wstring, NoDefault> XeLLLibrary;
    CustomOptional<std::wstring, NoDefault> XeSSDx11Library;
    CustomOptional<std::wstring, NoDefault> NvngxPath;
    CustomOptional<std::wstring, NoDefault> NVNGX_DLSS_Library;
    CustomOptional<std::wstring, NoDefault> DLSSFeaturePath;
    CustomOptional<std::wstring, NoDefault> NvapiDllPath;

    // Sharpness
    CustomOptional<SharpenShader> SharpnessShader { SharpenShader::RCAS };
    CustomOptional<bool> OverrideSharpness { false };
    CustomOptional<float> Sharpness { 0.4f };

    // RCAS
    CustomOptional<bool> RcasEnabled { false };
    CustomOptional<bool> ContrastEnabled { false };
    CustomOptional<float> Contrast { 0.0f };

    // DA Sharpening
    CustomOptional<float, NoDefault> DADepthScale;
    CustomOptional<float, NoDefault> DADepthBias;
    CustomOptional<bool, NoDefault> DAClampOutput;

    // BaBa Neural Sharpening
    CustomOptional<int> BabaNeuralModel { 0 };             // 0 = Model A (standard), 1 = Model B (edge-enhanced)
    CustomOptional<float> BabaNeuralEdgeResponse { 0.0f }; // -1 smooth edges, +1 enhance edges
    CustomOptional<int> BabaNeuralDebugView { 0 };         // 0 = normal, 1 = sharpening map, 2 = residual map

    // OptiSharpen
    // 0 = Natural D10, 1 = B50-E1, 2 = Crisp D10 p50, 3 = GT-16-Rich (fp32 on Dx11, fp16 packed on Dx12 / Vulkan)
    CustomOptional<int> OptiSharpenModel { 0 };
    CustomOptional<int> OptiSharpenDebugView { 0 }; // 0 = normal, 1 = sharpening map, 2 = change magnitude

    // MAS
    CustomOptional<bool> MotionSharpnessEnabled { false };
    CustomOptional<bool> MotionSharpnessDebug { false };
    CustomOptional<float> MotionSharpness { 0.2f };
    CustomOptional<float> MotionThreshold { 0.0f };
    CustomOptional<float> MotionScaleLimit { 10.0f };

    // Magnifier
    CustomOptional<bool> MagnifierEnabled { false };
    CustomOptional<float> MagnifierSize { 15.f }; // % of screen Height
    CustomOptional<int> MagnifierZoomFactor { 4 };
    CustomOptional<float> MagnifierBorderSize { 0.3f };   // % of screen Height
    CustomOptional<float> MagnifierCursorOffsetX { 0.f }; // Pixels
    CustomOptional<float> MagnifierCursorOffsetY { 0.f }; // Pixels
    CustomOptional<float, NoDefault> MagnifierStaticPosX; // % of screen Width, static pos enabled if both are defined
    CustomOptional<float, NoDefault> MagnifierStaticPosY; // % of screen Height

    // Menu
    CustomOptional<float, NoDefault> MenuScale;
    CustomOptional<float, NoDefault> MenuHeight; // Unscaled, no value means default height
    CustomOptional<bool, SoftDefault> OverlayMenu { true };
    CustomOptional<int> ShortcutKey { VK_INSERT };
    CustomOptional<bool> ExtendedLimits { false };
    CustomOptional<bool> ShowFps { false };
    /// 0 Top Left, 1 Top Right, 2 Bottom Left, 3 Bottom Right
    CustomOptional<FpsOverlayPos> FpsOverlayPosition { FpsOverlayPos_TopLeft };
    /// 0 Only FPS, 1 +Avg FPS & Upscaler info 2 +Frame Time,
    /// 3 +Upscaler Time, 4 +Frame Time Graph, 5 +Upscaler Time Graph
    /// 6 +Low latency timings, 7 Custom rows
    CustomOptional<FpsOverlay> FpsOverlayType { FpsOverlay_FullGraph };
    CustomOptional<int> FpsShortcutKey { VK_PRIOR };
    CustomOptional<int> FpsCycleShortcutKey { VK_NEXT };
    CustomOptional<bool> FpsOverlayHorizontal { false };
    CustomOptional<bool> FpsOverlayShowRatio { false };
    // Extra hardware rows in the FPS overlay (Simple and above), off by default. Each hides itself when its sensor
    // source is unavailable; under Proton a missing Windows sensor reads as no value rather than zeros.
    CustomOptional<bool> FpsOverlayShowGpuTemp { false };
    CustomOptional<bool> FpsOverlayShowGpuHotspot { false };
    CustomOptional<bool> FpsOverlayShowGpuPower { false };
    CustomOptional<bool> FpsOverlayShowGpuUsage { false };
    CustomOptional<bool> FpsOverlayShowCpuTemp { false };
    CustomOptional<bool> FpsOverlayShowCpuHotspot { false };
    CustomOptional<bool> FpsOverlayShowCpuUsage { false };
    CustomOptional<bool> FpsOverlayCompactLabels { false };
    CustomOptional<bool> FpsOverlayHideAverages { false };
    CustomOptional<bool> FpsOverlayHideApi { false };
    CustomOptional<bool> FpsOverlayHideUpscaler { false };
    // Rows of the Custom overlay type in their order, comma separated keys, hidden ones start with -.
    // No value means the default overlay type's rows
    CustomOptional<std::string, NoDefault> FpsOverlayRows;
    CustomOptional<FpsOverlayFpsRow> FpsOverlayFpsRowType { FpsOverlayFpsRow_Average }; // Of the Custom type
    CustomOptional<float, NoDefault> FpsOverlayRowSpacing; // No value means the default spacing
    // Milliseconds the values that change every frame are kept, 0 updates them every frame
    CustomOptional<float> FpsOverlayUpdateInterval { 0.0f };
    CustomOptional<float> FpsOverlayAlpha { 0.45f };
    CustomOptional<float, NoDefault> FpsScale; // No value means same as MenuScale
    CustomOptional<float> FpsOverlayGraphHeight { 1.0f };
    // Position for FpsOverlayPos_Custom, 0.0 left/top to 1.0 right/bottom
    CustomOptional<float> FpsOverlayPosX { 0.0f };
    CustomOptional<float> FpsOverlayPosY { 0.0f };
    // Font file in the Windows fonts folder or a full path, no value means the menu font
    CustomOptional<std::string, NoDefault> FpsOverlayFont;
    CustomOptional<float, NoDefault> FpsOverlayFontSize; // No value means the menu font size
    CustomOptional<float> FpsOverlayLetterSpacing { 0.0f };
    // Labels are the names like FPS:, values their numbers
    CustomOptional<float> FpsOverlayLabelScale { 1.0f };
    CustomOptional<float> FpsOverlayValueScale { 1.0f };
    // 0xRRGGBB, used when the overlays don't use the theme colors
    CustomOptional<uint32_t> FpsOverlayLabelColor { 0xEAEAEA };
    CustomOptional<uint32_t> FpsOverlayValueColor { 0xFFFFFF };
    CustomOptional<uint32_t> FpsOverlayGraphColor { 0x00FF00 };
    CustomOptional<uint32_t> FpsOverlayBGColor { 0x000000 };
    CustomOptional<FpsOverlayShadow> FpsOverlayShadowType { FpsOverlayShadow_Shadow };
    CustomOptional<float> FpsOverlayShadowStrength { 0.4f };
    CustomOptional<uint32_t> FpsOverlayShadowColor { 0x000000 };
    CustomOptional<float> FpsOverlayRounding { 2.0f };
    CustomOptional<float> MenuRounding { 2.0f };
    CustomOptional<bool> UseHQFont { true };
    CustomOptional<bool> DisableSplash { false };
    CustomOptional<float> FontSize { 14.0f };
    CustomOptional<std::wstring, NoDefault> TTFFontPath;
    CustomOptional<int> FGShortcutKey { VK_END };
    CustomOptional<MenuTheme> Theme { MenuTheme::Dark };
    CustomOptional<bool> OverlaysUseTheme { false };
    CustomOptional<float> MenuAccentColorR { 0.00f };
    CustomOptional<float> MenuAccentColorG { 0.40f };
    CustomOptional<float> MenuAccentColorB { 0.77f };
    CustomOptional<float> MenuBGColorR { 0.0f };
    CustomOptional<float> MenuBGColorG { 0.0f };
    CustomOptional<float> MenuBGColorB { 0.0f };
    CustomOptional<float> MenuBGColorA { 0.93f };
    CustomOptional<bool> MenuBlur { false };
    CustomOptional<float> MenuBlurStrength { 1.0f };
    CustomOptional<bool> CustomTabEnabled { true };
    CustomOptional<std::string> CustomTabCards {
        "upscaler,sharpness,fg_selection,fg_fsrfg,fg_xefg,fg_dlssg,fg_flipmeter,"
        "fg_reprojection,fg_optifg,fg_nvngx,fg_fsrfg_inputs,fg_sl_inputs,framerate"
    }; // Comma separated ids of the boxes

    // Hooks
    CustomOptional<bool> HookOriginalNvngxOnly { false };
    CustomOptional<bool> EarlyHooking { false };
    CustomOptional<bool, SoftDefault> UseNtdllHooks { true };

    // Upscale Ratio Override
    CustomOptional<bool> UpscaleRatioOverrideEnabled { false };
    CustomOptional<float> UpscaleRatioOverrideValue { 1.3f };

    // DRS
    CustomOptional<bool> DrsMinOverrideEnabled { false };
    CustomOptional<bool> DrsMaxOverrideEnabled { false };

    // Quality Overrides
    CustomOptional<bool> QualityRatioOverrideEnabled { false };
    CustomOptional<float> QualityRatio_DLAA { 1.0f };
    CustomOptional<float> QualityRatio_UltraQuality { 1.3f };
    CustomOptional<float> QualityRatio_Quality { 1.5f };
    CustomOptional<float> QualityRatio_Balanced { 1.7f };
    CustomOptional<float> QualityRatio_Performance { 2.0f };
    CustomOptional<float> QualityRatio_UltraPerformance { 3.0f };

    // ProcessFilter
    CustomOptional<std::wstring, NoDefault> TargetProcess;
    CustomOptional<std::wstring> ProcessExclusionList = {
        L"crashpad_handler.exe|crashreport.exe|crashreporter.exe|crs-handler.exe|crs-uploader.exe|crs-video.exe|"
        L"unitycrashhandler64.exe|idtechlauncher.exe|cefviewwing.exe|ace-setup64.exe|ace-service64.exe|"
        L"qtwebengineprocess.exe|platformprocess.exe|bugsplathd64.exe|bssndrpt64.exe|pspcsdkappmgr.exe|pspcsdkcore.exe|"
        L"pspcsdkstttts.exe|pspcsdktelemetry.exe|pspcsdkui.exe|pspcsdkupdatechecker.exe|pspcsdkvoicechat.exe|"
        L"pspcsdkwebview.exe|windhawk.exe|vscodium.exe|crash_reporter.exe|steamerrorreporter64.exe|crashreportclient."
        L"exe|edcefcrashpadprocess.exe|edcefrenderprocess.exe|unicrashreporter.exe"
    };

    // Hotfixes
    CustomOptional<bool> CheckForUpdate { true };
    CustomOptional<bool, SoftDefault> DisableOverlays { false };

    CustomOptional<bool> SimulateWaitableObject { false };

    CustomOptional<float, NoDefault> MipmapBiasOverride; // disabled by default
    CustomOptional<bool> MipmapBiasFixedOverride { false };
    CustomOptional<bool> MipmapBiasScaleOverride { false };
    CustomOptional<bool> MipmapBiasOverrideAll { false };

    CustomOptional<int, NoDefault> AnisotropyOverride; // disabled by default
    CustomOptional<bool> AnisotropyModifyComp { true };
    CustomOptional<bool> AnisotropyModifyMinMax { true };
    CustomOptional<bool> AnisotropySkipPointFilter { true };

    CustomOptional<int, NoDefault> RoundInternalResolution; // disabled by default

    CustomOptional<int, NoDefault> SkipFirstFrames; // disabled by default
    CustomOptional<bool, SoftDefault> RestoreComputeSignature { false };
    CustomOptional<bool, SoftDefault> RestoreGraphicSignature { false };
    CustomOptional<bool, SoftDefault> ExtendedStateRestore { false };

    CustomOptional<bool> UsePrecompiledShaders { true };

    CustomOptional<bool> UseGenericAppIdWithDlss { false };
    CustomOptional<bool> PreferDedicatedGpu { true };
    CustomOptional<bool> PreferFirstDedicatedGpu { false };

    CustomOptional<int32_t, NoDefault> ColorResourceBarrier;    // disabled by default
    CustomOptional<int32_t, NoDefault> MVResourceBarrier;       // disabled by default
    CustomOptional<int32_t, NoDefault> DepthResourceBarrier;    // disabled by default
    CustomOptional<int32_t, NoDefault> ExposureResourceBarrier; // disabled by default
    CustomOptional<int32_t, NoDefault> MaskResourceBarrier;     // disabled by default
    CustomOptional<int32_t, NoDefault> OutputResourceBarrier;   // disabled by default

    CustomOptional<bool, SoftDefault> CreateD3D12DeviceForLuma { false };

    // Upscalers
    CustomOptional<Upscaler, SoftDefault> Dx11Upscaler { Upscaler::FSR22 };
    CustomOptional<Upscaler, SoftDefault> Dx12Upscaler { Upscaler::XeSS };
    CustomOptional<Upscaler, SoftDefault> VulkanUpscaler { Upscaler::FSR22 };

    // Output Scaling
    CustomOptional<bool> OutputScalingEnabled { false };
    CustomOptional<float> OutputScalingMultiplier { 1.5f };
    CustomOptional<Scaler> OutputScalingDownscaler { Scaler::FSR1 };

    // FSR
    CustomOptional<bool> FsrDebugView { false };
    CustomOptional<int> FfxUpscalerIndex { 0 };
    // Custom upscaler name (misc/CustomProviders.h) of each API, stored in the API's upscaler setting in place of
    // the upscaler it runs as, empty for the regular upscalers
    CustomOptional<std::string, NoDefault> CustomUpscalerDx11;
    CustomOptional<std::string, NoDefault> CustomUpscaler;
    CustomOptional<std::string, NoDefault> CustomUpscalerVk;
    // Folder in custom with a dlssd for the game's ray reconstruction, RRUpscaler in the ini, empty for auto
    CustomOptional<std::string, NoDefault> CustomRRUpscaler;
    // Regular upscaler running the game's ray reconstruction without denoising, RRUpscaler in the ini, empty for DLSSD
    CustomOptional<Upscaler, NoDefault> RRRegularUpscaler;
    // Regular upscalers can be picked for ray reconstruction, which is then offered to the game without a DLSSD
    CustomOptional<bool> RRAllowRegularUpscalers { false };

    // UpscalerIndex of [FSR] for the regular FFX upscaler, of [<name>] for a custom one
    CustomOptional<int>& FfxUpscalerIndexFor(const std::string& custom)
    {
        if (custom.empty())
            return FfxUpscalerIndex;

        // Entries never move, the reference stays valid outside the lock
        std::scoped_lock lock(_customIndexMutex);
        return _ffxCustomUpscalerIndex.try_emplace(custom, 0).first->second;
    }
    CustomOptional<int> FfxFGIndex { 0 };
    CustomOptional<bool> FsrUseMaskForTransparency { true };
    CustomOptional<bool> FsrNonLinearColorSpace { false };
    CustomOptional<bool> FsrNonLinearSRGB { false };
    CustomOptional<bool> FsrNonLinearPQ { false };
    CustomOptional<bool> FsrAgilitySDKUpgrade { false };

    // Stability preset values
    CustomOptional<float> FsrVelocity { 0.5f };
    CustomOptional<float> FsrReactiveScale { 0.333f };
    CustomOptional<float> FsrShadingScale { 0.5f };
    CustomOptional<float> FsrAccAddPerFrame { 0.333f };
    CustomOptional<float> FsrMinDisOccAcc { 0.0f };

    // FSR4
    // Overrides the FSR 4 support detected for the GPU
    CustomOptional<FSR4Support> Fsr4GpuSupport { FSR4Support::None };
    CustomOptional<uint32_t, NoDefault> Fsr4Preset;
    CustomOptional<FSR4Model, NoDefault> Fsr4Model;
    CustomOptional<bool> Fsr4EnableWatermark { false };
    CustomOptional<bool, SoftDefault> Fsr4DoNotLoadAmdxc64 { false };

    // FSR Common
    CustomOptional<float> FsrVerticalFov { 60.0f };
    CustomOptional<float> FsrHorizontalFov { 0.0f }; // off by default
    CustomOptional<float> FsrCameraNear { 0.1f };
    CustomOptional<float> FsrCameraFar { 100000.0f };
    CustomOptional<bool, SoftDefault> FsrUseFsrInputValues { true };

    // dx11wdx12
    CustomOptional<bool> Dx11DelayedInit { false };
    CustomOptional<bool, SoftDefault> DontUseNTShared { true };

    // vulkanwdx12
    CustomOptional<bool> VulkanUseCopyForInputs { false };
    CustomOptional<bool> VulkanUseCopyForOutput { false };
    CustomOptional<bool> VulkanSkipHooks { false }; // [Vulkan] SkipHooks: no vulkan-1.dll hooks at all

    // NVAPI Override
    CustomOptional<bool> DisableFlipMetering { false };
    CustomOptional<bool> DisableOTA { false };

    // Spoofing
    CustomOptional<bool, SoftDefault> DxgiSpoofing { true };
    CustomOptional<bool> DxgiFactoryWrapping { false };
    CustomOptional<bool, SoftDefault> StreamlineSpoofing { true };
    CustomOptional<int, NoDefault> DxgiVRAM; // disabled by default
    CustomOptional<bool, SoftDefault> VulkanSpoofing { false };
    CustomOptional<bool, SoftDefault> VulkanExtensionSpoofing { false };
    CustomOptional<int, NoDefault> VulkanVRAM; // disabled by default
    CustomOptional<bool> SpoofHAGS { false };
    CustomOptional<bool> SpoofFeatureLevel { false };
    CustomOptional<uint32_t> SpoofedVendorId { VendorId::Nvidia };
    CustomOptional<uint32_t> SpoofedDeviceId { 0x2684 };
    CustomOptional<uint32_t, NoDefault> TargetVendorId;
    CustomOptional<uint32_t, NoDefault> TargetDeviceId;
    CustomOptional<std::wstring> SpoofedGPUName { L"NVIDIA GeForce RTX 4090" };
    CustomOptional<bool> UESpoofIntelAtomics64 { false };
    CustomOptional<bool> SpoofRegistry { false };
    CustomOptional<bool> SpoofUser32 { false };
    CustomOptional<std::wstring> SpoofedDriver { L"32.0.15.9155" };

    // Plugins
    CustomOptional<std::wstring, NoDefault> PluginPath;
    CustomOptional<bool> LoadSpecialK { false };
    CustomOptional<bool> LoadReShade { false };
    CustomOptional<bool> LoadAsiPlugins { false };
    CustomOptional<int> LateAsiPluginsDelay { 30 };

    // Frame Generation
    CustomOptional<FGInput> FGInput { FGInput::NoFG };
    CustomOptional<FGOutput> FGOutput { FGOutput::NoFG };
    CustomOptional<FGNvngxReplacement> FGNvngxReplacement { FGNvngxReplacement::Nukems };
    CustomOptional<bool> FGDrawUIOverFG { false };
    CustomOptional<bool> FGUIPremultipliedAlpha { true };
    CustomOptional<bool, SoftDefault> FGDisableHudless { false };
    CustomOptional<bool> FGDisableUI { false };
    CustomOptional<bool> FGSkipReset { false };
    // FGInput::Synthesized only: the synthesized motion field as FG's motion vectors, the fast-motion
    // response's cap (median px per base frame, 0 = no cap) and incoherence rule (share of neighbouring
    // motion samples that disagree, 0..1, 0 = off), and the low-fps floor (base fps, 0 = off). See
    // docs/dlssnr/design/synthesized-frame-generation.md, "Motion into FG, and emulator behaviour".
    CustomOptional<bool> FGSynthesizedMotion { false };
    CustomOptional<float> FGSynthesizedFastMotion { 0.0f };
    CustomOptional<float> FGSynthesizedIncoherence { 0.0f };
    CustomOptional<float> FGSynthesizedMinFps { 0.0f };
    // FGInput::Synthesized only: the HUD mask as near depth (acts only with FGSynthesizedMotion) and as an FFX UI
    // layer. See synthesized-frame-generation.md, "The HUD: near depth and a UI layer".
    CustomOptional<bool> FGSynthesizedHudDepth { true };
    CustomOptional<bool> FGSynthesizedHudLayer { false };
    // With FGSynthesizedHudLayer: the band around the detected HUD that the layer shows from the real frame, in px,
    // 0..24, its outer half feathered. See synthesized-frame-generation.md, "The HUD layer's own mask".
    CustomOptional<int> FGSynthesizedHudMargin { 16 };
    CustomOptional<int> FGAllowedFrameAhead { 1 };
    CustomOptional<bool> FGDepthValidNow { false };
    CustomOptional<bool> FGVelocityValidNow { false };
    CustomOptional<bool> FGHudlessValidNow { false };
    CustomOptional<bool> FGOnlyAcceptFirstHudless { false };
    CustomOptional<bool, SoftDefault> FGPreserveSwapChain { true };
    CustomOptional<bool, SoftDefault> FGSkipResizeBuffers { false };
    CustomOptional<bool> FGModifyBufferState { false };
    CustomOptional<bool> FGModifySCIndex { false };
    CustomOptional<float> FGHudCutoff { 0.0f };
    CustomOptional<FrameTimeSource> FTInput { FrameTimeSource::Input };
    CustomOptional<bool> FGReprojectionEnabled { false }; // WIP Not saved or loaded

    // OptiFG
    // Unset (auto) follows the game's DLSSG state when FG Input is DLSSG, use IsFGEnabled() to read
    CustomOptional<bool, SoftDefault> FGEnabled { false };
    CustomOptional<bool> FGUseMutexForSwapchain { true };
    CustomOptional<bool> FGResourceFlip { false };
    CustomOptional<bool> FGResourceFlipOffset { false };
    CustomOptional<bool> FGHudlessFlip { false };
    CustomOptional<bool, SoftDefault> FGAlwaysCaptureFSRFGSwapchain { false };

    CustomOptional<int, NoDefault> FGRectLeft;
    CustomOptional<int, NoDefault> FGRectTop;
    CustomOptional<int, NoDefault> FGRectWidth;
    CustomOptional<int, NoDefault> FGRectHeight;

    // OptiFG - Hudfix
    CustomOptional<bool, SoftDefault> FGDisableHUDFix { false };
    CustomOptional<bool> FGHUDFix { false };
    CustomOptional<int> FGHUDLimit { 1 };
    CustomOptional<bool> FGHUDFixExtended { false };
    CustomOptional<bool> FGHUDFixUITexture { true };
    CustomOptional<bool, NoDefault> FGHUDFixUIUnblend;
    CustomOptional<bool> FGImmediateCapture { false };
    CustomOptional<bool> FGHudfixPersistentBindings { true };
    CustomOptional<bool> FGDontUseSwapchainBuffers { false };
    CustomOptional<bool> FGRelaxedResolutionCheck { false };
    CustomOptional<bool> FGHudfixDisableRTV { false };
    CustomOptional<bool> FGHudfixDisableSRV { false };
    CustomOptional<bool> FGHudfixDisableUAV { false };
    CustomOptional<bool> FGHudfixDisableOM { false };
    CustomOptional<bool> FGHudfixDisableDispatch { false };
    CustomOptional<bool> FGHudfixDisableDI { false };
    CustomOptional<bool> FGHudfixDisableDII { false };
    CustomOptional<bool> FGHudfixDisableSCR { true };
    CustomOptional<bool> FGHudfixDisableSGR { true };

    // OptiFG - Resource Tracking
    CustomOptional<bool> FGAlwaysTrackHeaps { false };
    CustomOptional<bool> FGResourceBlocking { false };
    CustomOptional<bool> FGUseShards { false };

    // OptiFG - DLSS-D Depth scale
    CustomOptional<bool> FGEnableDepthScale { false };
    CustomOptional<float> FGDepthScaleMax { 10000.0f };

    // FSR-FG
    CustomOptional<bool> FGDebugView { false };
    CustomOptional<bool> FGDebugResetLines { false };
    CustomOptional<bool> FGDebugTearLines { false };
    CustomOptional<bool> FGDebugPacingLines { false };
    CustomOptional<bool> FGAsync { false };
    CustomOptional<bool> FGFramePacingTuning { true };
    CustomOptional<float> FGFPTSafetyMarginInMs { 0.01f };
    CustomOptional<float> FGFPTVarianceFactor { 0.3f };
    CustomOptional<bool> FGFPTAllowHybridSpin { false };
    CustomOptional<int> FGFPTHybridSpinTime { 2 };
    CustomOptional<bool> FGFPTAllowWaitForSingleObjectOnFence { false };
    CustomOptional<bool> FSRFGDisableFlipMetering { false };

    CustomOptional<bool> FSRFGSkipConfigForHudless { false };
    CustomOptional<bool> FSRFGSkipDispatchForHudless { false };
    CustomOptional<bool> FSRFGEnableWatermark { false };
    // Custom FFX FG name (misc/CustomProviders.h) used by FSR FG, empty for the regular one
    CustomOptional<std::string, NoDefault> FSRFGProvider;

    // XeFG
    CustomOptional<bool> FGXeFGIgnoreInitChecks { false };
    CustomOptional<int> FGXeFGInterpolationCount { 1 };
    CustomOptional<bool> FGXeFGDynamicMFG { false };          // Count picked up to FGXeFGInterpolationCount
    CustomOptional<float> FGXeFGFramerateTargetDMFG { 0.0f }; // 0 = the FPS limit, else just under the refresh rate
    CustomOptional<int> FGXeFGRoundingDMFG { 1 };             // 0 at most, 1 around, 2 at least the target
    CustomOptional<bool> FGXeFGDynamicAllow1X { true };       // Dynamic MFG may turn frame generation off (1X)
    CustomOptional<bool> FGXeFGTargetAsCapDMFG { false };     // The Dynamic MFG target is also the FPS limit
    CustomOptional<int, NoDefault> FGXeFGOverrideInterpolationCount; // Game's own XeFG (XeFG input), 0 = off
    CustomOptional<bool> FGXeFGUIComposition { false };
    CustomOptional<bool> FGXeFGDepthInverted { true };
    CustomOptional<bool> FGXeFGJitteredMV { false };
    CustomOptional<bool> FGXeFGHighResMV { false };
    CustomOptional<bool> FGXeFGDebugView { false };
    CustomOptional<bool, SoftDefault> FGXeFGForceBorderless { false };

    // DLSSG
    CustomOptional<int> FGDLSSGInterpolationCount { 1 }; // For Opti's own SL instance
    CustomOptional<bool> FGDLSSGUseGamesReflexMarkers { true };

    // Whether Opti's own DLSS-G asks Reflex for the boost variant of low latency. Boost keeps the
    // GPU at high clocks while a frame is in flight, which is the remaining latency lever on top of
    // frame generation -- and is not free: more power and heat, and nothing to win in a scene that
    // is waiting on the CPU. Off still means low latency, never eOff, which is what turns the
    // frame-generated image pink.
    CustomOptional<bool> FGDLSSGReflexBoost { true };
    CustomOptional<int, NoDefault>
        FGDLSSGOverrideInterpolationCount; // For overriding game's value sent to SL, could be Nvngx FG, could be noFG
                                           // but someone just uses real DLSSG
    CustomOptional<bool> FGDLSSGOverrideForceDMFG { false };   // Overrides game's DLSSG mode to Dynamic
    CustomOptional<bool> FGDLSSGForceDMFG { false };           // Overrides Opti's DLSSG mode to Dynamic
    CustomOptional<float> FGDLSSGFramerateTargetDMFG { 0.0f }; // 0.0 means auto-detects the display refresh rate

    CustomOptional<std::string> FGDLSSGAdaMfgPreset { "auto" }; // Process-local DRS read, restart required
    CustomOptional<bool> FGDLSSGAdaMfgUnlock { false };         // See framegen/dlssg/MfgUnlock.h
    CustomOptional<bool> FGDLSSGBelowAdaUnlock { false };
    bool BelowAdaUnlockAtStart() const { return _belowAdaUnlockAtStart; }
    CustomOptional<bool> FGDLSSGAdaBlackwellKernels { false }; // See framegen/dlssg/MfgUnlock.h
    // With AdaMfgUnlock under Proton: answer the driver's Wine DLSS-G with the game's newer copy
    // (retoque/framegen/dlssg/ProtonDlssgProvider.h)
    CustomOptional<bool> FGDLSSGAdaPreferGameProvider { true };
    // Linux/vkd3d-proton D3D12 CUDA-module bridge for DLSS-G (retoque/nvapi/NvApiCuModuleBridge.cpp,
    // docs/linux-proton/cumodule-bridge-20261203.md). off by default: the cubin-retarget half wraps
    // functions the real NVAPI does answer, so an auto-on bridge cannot be shown inert where
    // dxvk-nvapi already works. Read when the game queries NVAPI: restart to change.
    CustomOptional<bool> FGDLSSGLinuxCuModuleBridge { false };
    // Hide a transient eFailReflexNotDetectedAtRuntime from the game for up to 2 s while it asks for DLSS-G
    // (retoque/hooks/Streamline_DlssgTransientStatus.h)
    CustomOptional<bool> FGDLSSGHideTransientReflexStatus { true };

    // Flip Meter
    CustomOptional<int> FGFlipMeterInterpolationCount { 1 };
    CustomOptional<float> FGFlipMeterTargetFps { 0.0f }; // Constant frame rate output, 0 = off
    // Reprojection
    CustomOptional<ReprojectionFill> ReprojectionFillMode { ReprojectionFill::Image };
    CustomOptional<ReprojectionBlend> ReprojectionEdgeBlend { ReprojectionBlend::Dithering };
    CustomOptional<float> ReprojectionDepthCutoff { 0.1f };
    CustomOptional<uint32_t> ReprojectionCutoffExpand { 1 };
    CustomOptional<bool> ReprojectionLateLatch { true };
    CustomOptional<bool> ReprojectionDirectionCache { true };
    CustomOptional<bool> ReprojectionParallaxAuto { true };   // estimated from the motion vectors
    CustomOptional<float> ReprojectionParallaxScale { 0.0f }; // when not auto, 0 = rotation only
    CustomOptional<bool> ReprojectionThirdPersonDetection { true };
    CustomOptional<ReprojectionSource> ReprojectionSourceMode { ReprojectionSource::Auto };
    CustomOptional<ReprojectionCameraTranslation> ReprojectionTranslationMode { ReprojectionCameraTranslation::Full };
    // Unreal Engine's game thread camera read from memory as the newest camera, auto = in Unreal Engine games
    CustomOptional<bool, NoDefault> ReprojectionUeGameThreadCamera;
    // A game's simulation camera searched for in its memory by value, auto = when the warp follows the game camera, no
    // other source gives it and the render-time camera comes too late
    CustomOptional<bool, NoDefault> ReprojectionCameraScan;
    // Longest wait in the present for a game thread camera newer than the rendered one, ms. auto = a share of the
    // interval between the game thread's cameras (at most 6 ms), 0 = no waiting
    CustomOptional<float, NoDefault> ReprojectionCameraWaitMs;

    // As per
    // https://github.com/artur-graniszewski/dlss-enabler-main/blob/a92464d468eb0d91ae17befa66c6bf6229f20b9f/Utils/DlssgProxy.cpp#L1033
    CustomOptional<uint32_t> NvngxFGDispatchFlags { 0x10000000 }; // IGNORE_UI_TEXTURE
    CustomOptional<bool> NvngxFGShowDebug { false };

    // --- Keyboard input fix (frame-dependent input sampling, e.g. Kingdom Come:
    // --- Deliverance II). Off by default. See menu/input/kcd_input_fix.*.
    CustomOptional<bool> KcdInputFixEnabled { false };
    // Capture method. 0 = poll (high-rate GetAsyncKeyState thread), 1 = hook
    // (global WH_KEYBOARD_LL, event driven, no polling latency).
    CustomOptional<int> KcdInputFixMode { 0 };
    // Capture rate for the high-frequency GetAsyncKeyState polling thread (poll mode).
    CustomOptional<int> KcdInputFixPollHz { 500 };
    // Per-key debounce: ignore re-detections of the same key within this window so a
    // contact bounce is not replayed twice.
    CustomOptional<int> KcdInputFixDebounceMs { 30 };
    // Keep a held key marked down for this many ms after the game polls, so a key
    // still physically pressed is not lost between irregular samples. 0 disables.
    CustomOptional<int> KcdInputFixHoldMs { 0 };
    // Drop captured presses older than this (a tap left in the queue too long is
    // stale and replaying it would feel wrong).
    CustomOptional<int> KcdInputFixMaxPendingAgeMs { 300 };
    // Upper bound on how many presses may wait in the queue.
    CustomOptional<int> KcdInputFixMaxPending { 1024 };

    // fakenvapi
    CustomOptional<bool, SoftDefault> UseFakenvapi { true };
    CustomOptional<LFX1Mode> FN_LatencyFlex1Mode { LFX1Mode::Conservative };
    CustomOptional<ForceReflex> FN_ForceReflex { ForceReflex::InGame };
    CustomOptional<LowLatencyInput> LowLatencyInput { LowLatencyInput::Auto };
    CustomOptional<LowLatencyMode> LowLatencyOutput { LowLatencyMode::Auto };

    // Inputs
    CustomOptional<bool> EnableDlssInputs { true };
    CustomOptional<bool> EnableXeSSInputs { true };
    CustomOptional<bool, SoftDefault> UseFsr2Inputs { true };
    CustomOptional<bool, SoftDefault> UseFsr2Dx11Inputs { false };
    CustomOptional<bool, SoftDefault> UseFsr2VulkanInputs { false };
    CustomOptional<bool, SoftDefault> Fsr2Pattern { false };
    CustomOptional<bool, SoftDefault> UseFsr3Inputs { true };
    CustomOptional<bool, SoftDefault> Fsr3Pattern { false };
    CustomOptional<bool, SoftDefault> UseFfxInputs { true };
    CustomOptional<bool> EnableHotSwapping { false };
    CustomOptional<bool, SoftDefault> EnableFsr2Inputs { true };
    CustomOptional<bool, SoftDefault> EnableFsr3Inputs { true };
    CustomOptional<bool, SoftDefault> EnableFfxInputs { true };

    // Framerate
    CustomOptional<float> FramerateLimit { 0.0f };

    // HDR
    CustomOptional<bool> ForceHDR { false };
    CustomOptional<bool> UseHDR10 { false };
    CustomOptional<bool> SkipColorSpace { false };

    // V-Sync
    CustomOptional<bool, SoftDefault> OverrideVsync { false };
    CustomOptional<bool, NoDefault> ForceVsync;
    CustomOptional<UINT> VsyncInterval { 0 };
    CustomOptional<int, NoDefault> VulkanPresentMode; // VkPresentModeKHR
    CustomOptional<bool> VsyncThroughVulkan { true }; // D3D games on dxvk/vkd3d-proton

    // Old configs for compat reasons
    CustomOptional<bool, NoDefault> _DONTUSE_Fsr4ForceEnableInt8;

    bool LoadFromPath(const wchar_t* InPath);
    bool SaveIni();
    bool SaveXeFG();

    // Keys that aren't OptiScaler options (plugin settings), kept in the ini as they are
    std::optional<std::string> GetRawValue(const char* section, const char* key);
    void SetRawValue(const char* section, const char* key, const char* value);
    void DeleteRawValue(const char* section, const char* key);
    bool SaveRawValues();

    void CheckUpscalerFiles();

    // FG on/off and interpolation count, following the game's DLSSG state when FGEnabled is unset
    static bool FGCanFollowGame();
    bool FGFollowsGame() const;
    bool IsFGEnabled() const;
    int FGInterpolationCount(int outputCount) const;

    std::vector<std::string> GetConfigLog();

    // The FPS overlay's settings that differ from the defaults as a code, to keep them outside the ini and share
    // them without a file
    std::string ExportOverlaySettings();
    bool ImportOverlaySettings(std::string_view code);

    // A code's settings as text, also a preset: Key=Value separated by ';', keys without the FpsOverlay prefix.
    // What it doesn't list goes back to the default.
    bool ApplyOverlaySettings(std::string_view text);

    static Config* Instance();

  private:
    mutable std::mutex _dlssNrPassSettingsMutex;
    std::atomic<bool> _dlssNrGpuTimingRequested { false };
    DlssNr::PassConfig::Overrides _dlssNrPassOverrides;
    DlssNrResolvedPassSettings DlssNrMasterSettingsUnlocked() const;

    inline static Config* _config;
    inline static std::vector<std::string> _log;

    std::filesystem::path absoluteFileName;
    std::wstring fileName = L"OptiScaler.ini";

    // Ini sections aren't case sensitive, the folder names neither
    struct NoCaseLess
    {
        bool operator()(const std::string& a, const std::string& b) const { return _stricmp(a.c_str(), b.c_str()) < 0; }
    };

    std::map<std::string, CustomOptional<int>, NoCaseLess> _ffxCustomUpscalerIndex;
    std::mutex _customIndexMutex;

    bool _dlssNrDx11SceneStageAtStart = false;

    bool Reload(std::filesystem::path iniPath);

    // The FPS overlay's keys of the Menu section: read when loading the ini, or assigned for a pasted code
    void ReadOverlaySettings(bool assign);
    void WriteOverlaySettings();

    // [DlssNr] ModelFile as the constructor's load left it; never changed after (DlssNrModelFile is the editable
    // value).
    std::string _dlssNrModelFileAtStart = "auto";
    bool _belowAdaUnlockAtStart = false;
    std::optional<std::string> readString(std::string section, std::string key, bool lowercase = false);
    std::optional<std::wstring> readWString(std::string section, std::string key, bool lowercase = false);
    std::optional<float> readFloat(std::string section, std::string key);
    std::optional<int> readInt(std::string section, std::string key);
    std::optional<uint32_t> readUInt(std::string section, std::string key);
    std::optional<bool> readBool(std::string section, std::string key);

    template <typename Enum> std::optional<Enum> readEnum(std::string section, std::string key);
};
