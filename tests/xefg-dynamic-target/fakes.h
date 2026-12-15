// Fakes for the two production slices run.py splices in after this file: XeFG_DynamicMFG::TargetFps
// (OptiScaler/framegen/xefg/XeFG_DynamicMFG.cpp) and FGPresent's sync interval block (OptiScaler/hooks/FG_Hooks.cpp).
// XeFG_DynamicCount.h and XeFG_DynamicCap.h are the real headers.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <optional>

#include "XeFG_DynamicCap.h"
#include "XeFG_DynamicCount.h"

using UINT = unsigned int;
using HWND = void*;
constexpr UINT DXGI_PRESENT_ALLOW_TEARING = 0x200;

template <typename T> struct Option
{
    T value {};
    T value_or_default() const { return value; }
};

struct Config
{
    Option<float> FramerateLimit;            // [Framerate] FramerateLimit, 0 = none
    Option<float> FGXeFGFramerateTargetDMFG; // [XeFG] FramerateTargetDMFG, 0 = auto
    std::optional<bool> ForceVsync;          // [Framerate] ForceVsync, unset = the game's own interval
    Option<UINT> VsyncInterval;
    Option<bool> VsyncThroughVulkan { true };

    static Config* Instance()
    {
        static Config c;
        return &c;
    }
};

struct State
{
    std::atomic<bool> fgPresentVsync { false };
    bool SCAllowTearing = false;
    bool realExclusiveFullscreen = false;
    bool dxgiOnVulkan = false;

    static State& Instance()
    {
        static State s;
        return s;
    }
};

#define LOG_DEBUG(...) ((void) 0)

// Only what TargetFps reaches: the refresh rate it is handed, counted
class XeFG_DynamicMFG
{
  public:
    float refresh = 0.0f;
    int refreshQueries = 0;

    float DisplayRefreshFps(double, HWND)
    {
        ++refreshQueries;
        return refresh;
    }

    float TargetFps(double nowMs, HWND window);
};

constexpr int S_OK = 0;
constexpr UINT DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING = 2048;
struct DXGI_SWAP_CHAIN_DESC
{
    UINT Flags = 0;
    bool Windowed = true;
};
struct Swapchain
{
    int GetDesc(DXGI_SWAP_CHAIN_DESC* out)
    {
        out->Flags = State::Instance().SCAllowTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
        out->Windowed = !State::Instance().realExclusiveFullscreen;
        return S_OK;
    }
};
inline Swapchain chain;
inline auto* This = &chain;
