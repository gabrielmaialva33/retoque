#include "pch.h"
#include <misc/UnrealDlssSearch.h>

enum class FGOutput
{
    None,
    DLSSG
};
enum GameQuirk
{
    None,
    ExtendedSearch
};
struct State
{
    FGOutput activeFgOutput = FGOutput::None;
    GameQuirk gameQuirks = None;
    static State& Instance()
    {
        static State state;
        return state;
    }
};
struct Config
{
    std::optional<fs::path> MainDllPath;
    static Config* Instance()
    {
        static Config config;
        return &config;
    }
};
struct Util
{
    static bool IsSubpath(const fs::path&, const fs::path&);
    static std::optional<fs::path> FindFilePath(const fs::path&, const fs::path&);
};

void to_lower_in_place(std::wstring& text) { std::transform(text.begin(), text.end(), text.begin(), std::towlower); }
#define LOG_INFO(...) ((void) 0)
#include "search.inc"

int main(int, char** argv)
{
    const fs::path root = argv[1];
    const auto exe = (root / "Project/Binaries/Win64/Game.exe").remove_filename();
    const auto engine = root / "Engine/Plugins/Runtime/Nvidia";
    const auto opti = exe / "OptiScaler";
    Config::Instance()->MainDllPath = opti;

    for (const auto& [folder, file] :
         { std::pair { "sr", "nvngx_dlss.dll" }, { "rr", "nvngx_dlssd.dll" }, { "runtime", "nvngx_dlssg.dll" } })
    {
        File(exe / "dlssg_sm86" / folder / file);
        File(opti / "custom/provider" / file);
        File(opti / "streamline" / file);
        Check(!Util::FindFilePath(exe, file), "private runtimes alone are not game providers");
        const auto plugin = std::string_view(folder) == "runtime" ? "StreamlineCore" : "DLSS";
        const auto game = File(engine / plugin / "Binaries/ThirdParty/Win64" / file);
        Check(Util::FindFilePath(exe, file) == game, "the Unreal root search reaches the game's provider");
    }

    State::Instance().activeFgOutput = FGOutput::DLSSG;
    Check(Util::FindFilePath(exe, "nvngx_dlssg.dll") == opti / "streamline/nvngx_dlssg.dll",
          "the local Streamline output exception still works");
    const auto mixed = root / "Other/platform/steam";
    File(mixed / "Mods/DlSsG_Sm86/Plugins/rr/nvngx_dlssd.dll");
    const auto extended = File(root / "Other/Plugins/Graphics/nvngx_dlssd.dll");
    State::Instance().gameQuirks = ExtendedSearch;
    Check(Util::FindFilePath(mixed, "nvngx_dlssd.dll") == extended, "a private Plugins subtree cannot stop ascent");

    File(engine / "DLSSG_SM86/Binaries/ThirdParty/Win64/only.dll");
    Check(!UnrealDlssSearch::Find(exe, "only.dll"), "the fixed DLSS* plugin fallback skips the bundle too");
    const auto similar = File(exe / "dlssg_sm86_extra/runtime/other.dll");
    Check(Util::FindFilePath(exe, "other.dll") == similar, "similar directory names are not excluded");
    const auto direct = File(exe / "nvngx_dlss.dll");
    Check(Util::FindFilePath(exe, "nvngx_dlss.dll") == direct, "direct game file still wins");
    return failures != 0;
}
