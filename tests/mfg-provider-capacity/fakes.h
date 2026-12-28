#include <sl_dlss_g.h>
#include <algorithm>
#include <atomic>
#include <cassert>
#include <compare>
#include <concepts>
#include <cstring>
#include <format>
#include <iostream>
#include <limits>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <utility>
#include <string>
#include <hooks/Streamline_DlssgRequest.h>
#include <framegen/dlssg/MfgAmpere.h>
// [DLSSG] HideTransientReflexStatus: the getter filters the status through the real rule.
#include <hooks/Streamline_DlssgTransientStatus.h>
#include <chrono>
// The production hkslDLSSGSetOptions notes eWarnOutOfVRAM results for [DlssNr] ReleaseWhenOff; the pure rule is
// stdlib-only, so this harness compiles the real header (release-when-off.md).
#include <dlssnr/DlssNr_MemoryRelease.h>
#define SI_NO_CONVERSION
#include <SimpleIni.h>
#define LOG_INFO(...) ((void) 0)
#define LOG_TRACE(...) ((void) 0)
#define LOG_DEBUG(...) ((void) 0)
#define LOG_WARN(...) ((void) 0)
#define LOG_FUNC() ((void) 0)
// @optional@
// @serializer@
struct Config
{
    CustomOptional<int, NoDefault> FGDLSSGOverrideInterpolationCount;
    CustomOptional<bool> FGDLSSGOverrideForceDMFG { false };
    CustomOptional<float> FGDLSSGFramerateTargetDMFG { 0.0f };
    CustomOptional<bool> FGDLSSGHideTransientReflexStatus { true };
    CSimpleIniA ini;
    static Config* Instance()
    {
        static Config c;
        return &c;
    }
    std::optional<int> readInt(std::string section, std::string key);
    std::optional<std::string> readString(std::string section, std::string key)
    {
        const char* value = ini.GetValue(section.c_str(), key.c_str());
        return value && std::string(value) != "auto" ? std::optional<std::string>(value) : std::nullopt;
    }
    void Read()
    { // @read@
    }
    void Save()
    { // @save@
    }
};
struct feature_version
{
    int major, minor, patch;
    auto operator<=>(const feature_version&) const = default;
};
enum class FGInput
{
    NoFG,
    Upscaler,
    DLSSG
};
enum class FGOutput
{
    NoFG,
    DLSSG,
    XeFG
};
enum class FGNvngxReplacement
{
    None,
    Custom
};
struct Nvngx_FG
{
    static inline int maxFrames = 0;
    static int getMaxFakeFramesCount() { return maxFrames; }
    // This fixture varies Streamline's response and the MFG generation, not a separate live NGX provider cap.
    static int limitToProvider(int count) { return count; }
    static uint64_t Generation() { return 0; }
    static bool SwitchPending() { return false; }
    static bool Managed() { return false; }
};
// Streamline_Inputs' report of the game's DLSSG mode (upstream 29cb5a66); the capacity paths only call it.
struct FakeSlFGInputs
{
    void reportGameMode(sl::DLSSGMode) {}
};
struct State
{
    FakeSlFGInputs slFGInputs;
    FGNvngxReplacement activeFgNvngx = FGNvngxReplacement::None;
    std::optional<int> dlssgMfgMax;
    feature_version streamlineVersion { 2, 7, 1 };
    FGInput activeFgInput = FGInput::NoFG;
    FGOutput activeFgOutput = FGOutput::NoFG;
    bool dlssgGameDMFGSupported = false;
    std::atomic<bool> dlssgGameRequestsFg { false };
    std::atomic<uint64_t> dlssgGameViewports { 0 };
    std::atomic<bool> gameDlssgReplacedByOwnFg { false };
    sl::DLSSGMode dlssgLastSetMode = sl::DLSSGMode::eOff;
    void* currentFG = nullptr;
    static State& Instance()
    {
        static State s;
        return s;
    }
};
struct Provider
{
    static inline unsigned max = 1, gets = 0;
    static inline sl::Result result = sl::Result::eOk;
    static inline sl::DLSSGOptions sent {};
    static inline sl::DLSSGStatus status = sl::DLSSGStatus::eOk;
    static inline void (*duringGet)() = nullptr;
    static sl::Result Get(const sl::ViewportHandle&, sl::DLSSGState& out, const sl::DLSSGOptions*)
    {
        ++gets;
        if (duringGet)
        {
            auto event = duringGet;
            duringGet = nullptr;
            event();
        }
        out.numFramesToGenerateMax = max;
        out.bIsDynamicMFGSupported = sl::Boolean::eTrue;
        out.status = status;
        return result;
    }
    static sl::Result NewGet(const sl::ViewportHandle& v, sl::DLSSGState& s, const sl::DLSSGOptions* o)
    {
        return Get(v, s, o);
    }
    static inline sl::Result setResult = sl::Result::eOk;
    static sl::Result Set(const sl::ViewportHandle&, const sl::DLSSGOptions& options)
    {
        sent = options;
        return setResult;
    }
};
struct MfgUnlock
{
    static inline MfgAmpere::Session ampere;
    static bool BelowAdaHeld() { return ampere.HoldOff(); }
    static bool TakeBelowAdaResend() { return ampere.TakeResend(); }
    static void RefuseBelowAda(const char*, uint32_t) { ampere.Refuse(); }
    static inline uint64_t generation = 0, tries = 0;
    static inline bool patchOnTry = false;
    static uint64_t ProviderGeneration() { return generation; }
    static inline bool withoutGates = false;
    static bool ProviderWithoutGates() { return withoutGates; }
    static void TryApply()
    {
        ++tries;
        if (patchOnTry)
        {
            ++generation;
            patchOnTry = false;
        }
    }
};
static std::atomic<unsigned> g_dlssgOptionsGeneration { 0 };
static sl::ViewportHandle lastDlssgViewport { 0 };
static sl::DLSSGOptions lastDlssgOptions {};
void FillDlssgInputState(sl::DLSSGState&) {}
// Only logs in production (upstream 8dd0d6c3).
struct FGOverlapStreamlineHost_Dx12
{
    static void ReportInputsFence(void*) {}
};

struct StreamlineHooks
{
  private:
    inline static PFun_slDLSSGGetState* o_slDLSSGGetState = Provider::Get;
    inline static PFun_slDLSSGSetOptions* o_slDLSSGSetOptions = Provider::Set;
    inline static std::recursive_mutex dlssgSendMutex {};
    inline static std::atomic<uint64_t> dlssgProviderState = UINT64_MAX;
    inline static std::atomic<int> dlssgSentLimit = 0;
    inline static std::atomic_bool dlssgLimitResendPending = false;
    inline static std::atomic_bool dlssgMenuResendPending = false;

  public:
    static void RebindGetter(PFun_slDLSSGGetState* getter) { o_slDLSSGGetState = getter; }
    static void applyMenuDlssgInterlock(sl::DLSSGOptions&, bool) {}
    static inline thread_local bool replayingDlssgOptions = false;
    static bool dlssgDynamicAllowed(int providerLimit);
    static sl::Result sendDlssgOptions(const sl::ViewportHandle&, sl::DLSSGOptions);
    static void resendDlssgOptions();
    static void followDlssgProviderLimit();
    static void updateDlssgOptions();
    static sl::Result hkslDLSSGSetOptions(const sl::ViewportHandle&, const sl::DLSSGOptions&);
    static sl::Result hkslDLSSGGetState(const sl::ViewportHandle&, sl::DLSSGState&, const sl::DLSSGOptions*);
};
