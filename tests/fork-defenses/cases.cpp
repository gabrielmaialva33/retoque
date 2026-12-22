#include <array>
#include <cstdio>
#include <cstring>
#include <string>

using BOOL = int;
using BYTE = unsigned char;
using PBYTE = BYTE*;
using DWORD = unsigned long;
using SHORT = short;
#define WINAPI
#define TRUE 1
#define FALSE 0
enum
{
    VK_LBUTTON = 1, VK_RBUTTON = 2, VK_MBUTTON = 4, VK_XBUTTON1 = 5, VK_XBUTTON2 = 6, VK_SHIFT = 0x10,
    VK_CONTROL = 0x11, VK_MENU = 0x12, VK_INSERT = 0x2D, VK_LCONTROL = 0xA2, VK_RCONTROL = 0xA3, VK_LMENU = 0xA4,
    VK_RMENU = 0xA5
};
#define LOG_INFO(...) ((void) 0)
#define OPTIINPUT_LOG_VERBOSE(...) ((void) 0)

int failures = 0;
void Check(bool ok, const char* what)
{
    if (!ok)
        ++failures, std::printf("FAIL: %s\n", what);
}

template <class T> struct Option
{
    T value;
    T value_or_default() const { return value; }
};
struct Config
{
    Option<int> ShortcutKey { VK_INSERT };
    Option<bool> ShortcutKeyRequireCtrl { false }, ShortcutKeyRequireAlt { false };
    static Config* Instance() { static Config c; return &c; }
};
enum class GameQuirk { None, PolledMenuInput };
struct Quirks
{
    bool polled = false;
    bool operator&(GameQuirk q) const { return polled && q == GameQuirk::PolledMenuInput; }
};
struct State
{
    Quirks gameQuirks;
    static State& Instance() { static State s; return s; }
};

// nvapi
enum class VendorId { Nvidia, AMD };
struct IdentifyGpu
{
    struct Gpu { VendorId vendorId; };
    inline static Gpu gpu { VendorId::Nvidia };
    static Gpu getPrimaryGpu() { return gpu; }
};
struct NvApiHooks { inline static void* o_NvAPI_QueryInterface = nullptr; };
struct LibraryLoadHooks
{
    inline static int loads = 0;
    static void LoadNvApi() { ++loads, NvApiHooks::o_NvAPI_QueryInterface = &loads; }
    static void HookNvApiForOwnStreamline();
};

namespace OptiInput
{
struct FakeMutex { void lock() {} void unlock() {} bool try_lock() { return true; } };
}
#include <mutex>
namespace OptiInput
{
struct ButtonState { bool Down = false, Pressed = false, Released = false, BlockedDown = false, MessageDownUnconsumed = false; };
struct
{
    FakeMutex Mutex;
    bool MenuVisible = true;
    unsigned GetKeyboardStateFilteredCount = 0;
    std::array<ButtonState, 5> MouseButtons {};
} _state;
bool physical = false;
SHORT RealGetAsyncKeyStateSafe(int) { return physical ? SHORT(0x8000) : SHORT(0); }
bool ShouldBlockMouseInputLocked() { return _state.MenuVisible; }
bool ShouldBlockKeyboardInputLocked() { return _state.MenuVisible; }
void SetMouseDown(int b, DWORD, bool) { _state.MouseButtons[b].Down = true; }
void SetMouseUpStateOnly(int b, DWORD) { _state.MouseButtons[b].Down = false; }
BOOL o_GetKeyboardState(PBYTE keys) { std::memset(keys, 0x80, 256); return TRUE; }
bool IsPolledByGameLocked(int vk);
/*INPUT*/
} // namespace OptiInput

/*NVAPI*/

int main()
{
    // The notice
    {
        LowLatencyNotice n;
        LowLatencyNotice::State on { .fg_generating = true };
        auto is = [](const char* got, const char* want) { return got && std::strstr(got, want); };

        Check(!n.reason({}, 10000, 100), "no frame generation, nothing to say");
        Check(is(n.reason(on, 10000, 100), "no low latency calls"), "a game without calls");
        Check(!n.reason({ .fg_generating = true, .native_xell = true }, 10000, 100), "the game's own XeLL sleeps");
        n.on_sleep(true, 10000, 100);
        Check(!n.reason(on, 10600, 110), "500 ms at a low frame rate is not enough");
        Check(!n.reason(on, 10100, 150), "20 presents at a high frame rate are not enough");
        Check(is(n.reason(on, 10600, 150), "no low latency calls"), "both passed since the last sleep");
        n.on_sleep(false, 10600, 150);
        Check(is(n.reason(on, 10600, 150), "off in the game"), "calls with low latency off");
        Check(is(n.reason({ .fg_generating = true, .limiter_only = true }, 10600, 150), "limits the FPS"), "the limiter");
        Check(is(n.reason({ .fg_generating = true, .force_disabled = true }, 10600, 150), "Force Disable"), "Force State");
        Check(is(n.reason(on, 12000, 180), "no low latency calls"), "the calls stopped");
        n.on_sleep(true, 12000, 180);
        Check(!n.reason(on, 12000, 180), "turned back on");
    }

    // nvapi before OptiScaler's own slInit
    {
        IdentifyGpu::gpu.vendorId = VendorId::AMD;
        LibraryLoadHooks::HookNvApiForOwnStreamline();
        Check(LibraryLoadHooks::loads == 0, "other vendors keep fakenvapi's rules");
        IdentifyGpu::gpu.vendorId = VendorId::Nvidia;
        LibraryLoadHooks::HookNvApiForOwnStreamline();
        LibraryLoadHooks::HookNvApiForOwnStreamline();
        Check(LibraryLoadHooks::loads == 1, "hooked once");
    }

    // The menu's input
    {
        using namespace OptiInput;
        auto& quirks = State::Instance().gameQuirks;
        auto& config = *Config::Instance();
        BYTE keys[256];

        Check(ShouldBlockVirtualKey(VK_LBUTTON) && ShouldBlockVirtualKey(VK_INSERT), "other games are blocked");
        hkGetKeyboardState(keys);
        Check(!keys[VK_LBUTTON] && !keys[VK_INSERT] && !keys['W'], "other games see no keys");

        quirks.polled = true;
        Check(!ShouldBlockVirtualKey(VK_LBUTTON) && !ShouldBlockVirtualKey(VK_INSERT), "polled mouse and shortcut");
        Check(ShouldBlockVirtualKey('W') && ShouldBlockVirtualKey(VK_CONTROL), "the rest stays blocked");
        hkGetKeyboardState(keys);
        Check(keys[VK_LBUTTON] && keys[VK_INSERT] && !keys['W'] && !keys[VK_CONTROL], "the same in GetKeyboardState");
        config.ShortcutKey.value = 'M', config.ShortcutKeyRequireCtrl.value = true;
        Check(!ShouldBlockVirtualKey('M') && !ShouldBlockVirtualKey(VK_LCONTROL) && ShouldBlockVirtualKey(VK_INSERT) &&
                  ShouldBlockVirtualKey(VK_MENU), "the shortcut that is set, with its modifier");

        auto& left = _state.MouseButtons[0];
        left.Down = left.MessageDownUnconsumed = true;
        Check(!PollMouseButtonLocked(VK_LBUTTON, 0, 0) && left.Down, "a late click survives until the menu saw it");
        ClearUnconsumedPressesLocked();
        Check(PollMouseButtonLocked(VK_LBUTTON, 0, 0) && !left.Down, "then polling releases it");
        left.Down = left.MessageDownUnconsumed = true;
        _state.MenuVisible = false;
        Check(PollMouseButtonLocked(VK_LBUTTON, 0, 0) && !left.Down, "without the menu nothing is held");
    }

    return failures != 0;
}
