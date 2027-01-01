#include <sl_dlss_g.h>
#include <sl_reflex.h>
// The production SetOptions notes DLSS-G eWarnOutOfVRAM refusals for [DlssNr] ReleaseWhenOff; the rule is
// stdlib-only, so this harness compiles the real header and the out-of-vram-note case checks production marks it.
#include <dlssnr/DlssNr_MemoryRelease.h>

#include <algorithm>
#include <concepts>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#define LOG_WARN(...) ((void) 0)
#define LOG_INFO(...) ((void) 0)
#define LOG_ERROR(...) ((void) 0)

// @optional@
// @fg-enums@

enum class FGNvngxReplacement
{
    None,
    Nukem
};
struct State
{
    FGNvngxReplacement activeFgNvngx = FGNvngxReplacement::None;
    FGInput activeFgInput = FGInput::NoFG;
    FGOutput activeFgOutput = FGOutput::NoFG;
    struct
    {
        int major = 2;
    } streamlineVersion;
    bool dlssgInputGameEnabled = false;
    static State& Instance()
    {
        static State state;
        return state;
    }
};

template <typename T> struct Setting
{
    T value {};
    T value_or_default() const { return value; }
    Setting& operator=(T next)
    {
        value = next;
        return *this;
    }
};

struct Config
{
    Setting<int> FGDLSSGInterpolationCount { 1 };
    // @fg-config@
    Setting<float> FGDLSSGFramerateTargetDMFG { 120.0f };
    Setting<bool> FGDLSSGReflexBoost { false };
    Setting<bool> FGDLSSGFullscreenMenuDetection { false };
    int FGInterpolationCount(int count) { return count; }
    static bool FGCanFollowGame();
    bool FGFollowsGame() const;
    bool IsFGEnabled() const;
    static Config* Instance()
    {
        static Config config;
        return &config;
    }
};

struct MenuOverlayBase
{
    static inline bool visible = false;
    static bool IsVisible() { return visible; }
};

struct ReflexHooks
{
    static inline bool markers = false;
    static inline int frameCount = -1;
    static bool gameIsSendingMarkers() { return markers; }
    static void setDlssgFrameCount(int count) { frameCount = count; }
};

struct ScopedOptiScalerReflex
{
};

struct StreamlineHooks
{
    static inline unsigned int dlssgGeneration = 0;
    static inline unsigned int reflexGeneration = 0;
    static unsigned int dlssgOptionsGeneration() { return dlssgGeneration; }
    static unsigned int reflexOptionsGeneration() { return reflexGeneration; }
    static void applyMenuDlssgInterlock(sl::DLSSGOptions& options, bool dlssgPotentiallyActive);
};

// Only the SDK boundary is fake: retain arguments and return a controllable driver result.
struct Nvngx_FG
{
    static inline uint64_t generation = 0;
    static inline bool switchPending = false;
    static inline int providerLimit = std::numeric_limits<int>::max();
    static uint64_t Generation() { return generation; }
    static bool SwitchPending() { return switchPending; }
    static int limitToProvider(int count) { return std::min(count, providerLimit); }
};

struct StreamlineProxy
{
    static inline std::vector<sl::DLSSGOptions> dlssgCalls;
    static inline std::vector<sl::ReflexOptions> reflexCalls;
    static inline sl::Result dlssgResult = sl::Result::eOk;
    static inline sl::Result reflexResult = sl::Result::eOk;
    static sl::Result setDlssg(const sl::ViewportHandle&, const sl::DLSSGOptions& options)
    {
        dlssgCalls.push_back(options);
        return dlssgResult;
    }
    static sl::Result setReflex(const sl::ReflexOptions& options)
    {
        reflexCalls.push_back(options);
        return reflexResult;
    }
    // The production wrapper marks the call as OptiScaler's own; here only the call itself matters.
    template <typename Fn, typename... Args> static decltype(auto) Call(Fn function, Args&&... args)
    {
        return function(std::forward<Args>(args)...);
    }
    static PFun_slDLSSGSetOptions* DLSSGSetOptions() { return setDlssg; }
    static PFun_slReflexSetOptions* ReflexSetOptions() { return setReflex; }
};

class DLSSG_Common
{
    // @cache-members@
    // @queue-members@
    sl::ViewportHandle _viewport { 0 };
    uint64_t _providerState = UINT64_MAX;
    int _streamlineMaxInterpolationCount = 3;
    int _maxInterpolationCount = 3;
    int _framesToInterpolate = 1;
    bool _streamlineSupportsDMFG = true;
    bool _supportsDMFG = true;

  public:
    bool liveCountChange = false;
    void setQueueParallelism(sl::DLSSGQueueParallelismMode mode) { _queueParallelism = mode; }
    void LimitToProvider();
    void FollowProvider();
    int TargetCount() const;
    virtual bool SupportsLiveCountChanges() const { return liveCountChange; }
    bool SetOptions(bool gameMarkersReachStreamline);
};
