#pragma once

#include <sl.h>
#include <sl_dlss.h>
#include <sl_dlss_g.h>
#include <sl_reflex.h>

#include <dlssnr/DlssNr_SlNativeNr.h>

#include <algorithm>
#include <concepts>
#include <cstdint>
#include <cwctype>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#define LOG_FUNC() ((void) 0)
#define LOG_DEBUG(...) ((void) 0)
#define LOG_WARN(...) ((void) 0)

// @CUSTOM_OPTIONAL@

// @FG_ENUMS@

enum class GameQuirk : uint64_t
{
    ForceUnrealEngine = 1ull << 0,
};

inline uint64_t& operator|=(uint64_t& lhs, GameQuirk rhs)
{
    lhs |= static_cast<uint64_t>(rhs);
    return lhs;
}

struct version_t
{
    uint16_t major = 0;
    uint16_t minor = 0;
    uint16_t patch = 0;
    uint16_t reserved = 0;

    bool operator>(const version_t& other) const
    {
        return std::tie(major, minor, patch, reserved) >
               std::tie(other.major, other.minor, other.patch, other.reserved);
    }
};

inline void to_lower_in_place(std::wstring& s)
{
    for (auto& ch : s)
        ch = static_cast<wchar_t>(std::towlower(ch));
}

namespace Util
{
inline std::filesystem::path exePath;
inline std::map<std::wstring, version_t> fileVersions;

inline std::filesystem::path ExePath() { return exePath; }

inline bool GetFileVersion(const std::wstring& path, version_t* ver, version_t* prodVer = nullptr)
{
    auto it = fileVersions.find(path);
    if (it == fileVersions.end())
        return false;
    if (ver != nullptr)
        *ver = it->second;
    if (prodVer != nullptr)
        *prodVer = it->second;
    return true;
}
} // namespace Util

enum class ImGuiToastType : uint8_t
{
    Warning,
};

struct ImGuiToast
{
    ImGuiToastType type;
    int dismissTime;
    const char* msg;
};

namespace ImGui
{
inline std::vector<std::string> notifications;
inline void InsertNotification(const ImGuiToast& toast)
{
    notifications.emplace_back(toast.msg != nullptr ? toast.msg : "");
}
} // namespace ImGui

struct Config
{
    CustomOptional<std::filesystem::path> MainDllPath { std::filesystem::path(L"/nonexistent/opti") };
    // @DISABLE_OTA_MEMBER@

    static Config* Instance()
    {
        static Config cfg;
        return &cfg;
    }
};

struct ConfigDefault
{
    std::string text;
    std::function<bool()> apply;
};

struct State
{
    version_t streamlineVersion { 2, 2, 1 };
    FGInput activeFgInput = FGInput::NoFG;
    FGOutput activeFgOutput = FGOutput::NoFG;
    uint64_t gameQuirks = 0;

    static State& Instance()
    {
        static State state;
        return state;
    }
};

struct RecordedInitCall
{
    sl::PreferenceFlags flags {};
    sl::LogLevel logLevel = sl::LogLevel::eOff;
    sl::PFun_LogMessageCallback* logCallback = nullptr;
    sl::RenderAPI renderApi = sl::RenderAPI::eCount;
    sl::EngineType engine = sl::EngineType::eCustom;
    uint64_t sdkVersion = 0;
    std::vector<sl::Feature> features;
    std::vector<std::wstring> pluginPaths;
};

// The module of an interposer whose path the hook did not keep
inline std::wstring g_modulePath;
inline std::wstring GetModulePath(void*) { return g_modulePath; }

struct StreamlineHooks
{
    inline static sl::PFun_LogMessageCallback* o_logCallback = nullptr;
    inline static sl::RenderAPI renderApi = sl::RenderAPI::eCount;
    inline static decltype(&slInit) o_slInit = nullptr;
    inline static void* hookedInterposerModule = nullptr;
    inline static std::wstring hookedInterposerPath;

    static void streamlineLogCallback(sl::LogType, const char*) {}
    static sl::Result hkslInit(const sl::Preferences& pref, uint64_t sdkVersion);
};
