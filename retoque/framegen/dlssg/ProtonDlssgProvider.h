#pragma once

#include <array>
#include <cstdint>
#include <string_view>

// Under Proton, NGX can load the driver's Wine provider even when the game ships a newer one.
// Match the common path suffix with or without pressure-vessel's host prefix. An unknown,
// older or equal game copy leaves the driver selection alone.
namespace ProtonDlssgProvider
{
using Version = std::array<uint16_t, 4>; // major, minor, patch, build

// `lowered` is the full path of the module being loaded, lexically normalised and lower-cased.
inline bool IsDriverWineCopy(std::wstring_view lowered)
{
    constexpr std::wstring_view kDir = L"\\nvidia\\wine\\";
    constexpr std::wstring_view kFile = L"\\nvngx_dlssg.dll";
    return lowered.size() > kFile.size() && lowered.substr(lowered.size() - kFile.size()) == kFile &&
           lowered.find(kDir) != std::wstring_view::npos;
}

inline bool UseGameCopy(bool unlockOn, bool preferGame, bool wine, bool driverCopy, bool gameCopyKnown,
                        const Version& game, const Version& driver)
{
    return unlockOn && preferGame && wine && driverCopy && gameCopyKnown && game > driver;
}

// Windows NGX can map a DriverStore provider after the game's within one requirements query.
// Only the below-Ada route prefers the newer game copy here; it still checks the mapped module.
inline bool IsDriverStoreCopy(std::wstring_view lowered)
{
    constexpr std::wstring_view kStore = L"\\driverstore\\filerepository\\";
    constexpr std::wstring_view kName = L"\\nvngx_dlssg.dll";
    return lowered.size() > kName.size() && lowered.substr(lowered.size() - kName.size()) == kName &&
           lowered.find(kStore) != std::wstring_view::npos;
}

inline bool UseGameCopyBelowAda(bool belowAdaArmed, bool storeCopy, bool gameCopyKnown, const Version& game,
                                const Version& driver)
{
    return belowAdaArmed && storeCopy && gameCopyKnown && game > driver;
}
} // namespace ProtonDlssgProvider
