#pragma once
// What the production MenuOnOtherWindow asks Win32, the menu base, State and the FG hooks. Fake windows are ints.
#include <chrono>
#include <cstddef>
#include <functional>
#include <map>
#include <set>

struct HWND
{
    int id = 0;
    constexpr HWND(int value = 0) : id(value) {}
    constexpr HWND(std::nullptr_t) {}
    friend constexpr auto operator<=>(const HWND&, const HWND&) = default;
};
template <> struct std::hash<HWND>
{
    size_t operator()(HWND window) const { return std::hash<int> {}(window.id); }
};
#define FALSE 0

static std::set<HWND> liveWindows;
static std::map<HWND, HWND> parentOf;
static int IsWindow(HWND window) { return liveWindows.contains(window); }
static int IsChild(HWND parent, HWND window)
{
    for (auto it = parentOf.find(window); it != parentOf.end(); it = parentOf.find(it->second))
        if (it->second == parent)
            return 1;
    return 0;
}

struct MenuOverlayBase
{
    inline static HWND handle = 0;
    static HWND Handle() { return handle; }
    static bool IsInited() { return handle != nullptr; }
};

struct State
{
    void* currentFGSwapchain = nullptr;
    static State& Instance()
    {
        static State state;
        return state;
    }
};

struct FGHooks
{
    inline static HWND _hwnd = 0;
    static bool IsOtherWindowThanFG(HWND hwnd)
    {
        return State::Instance().currentFGSwapchain != nullptr && _hwnd != nullptr && hwnd != _hwnd;
    }
};

static std::chrono::steady_clock::time_point _lastMenuPresent {};
