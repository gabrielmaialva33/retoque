#pragma once

#include <filesystem>
#include <string>
#include <vector>

class Config;

// Named sets of the NR settings that decide its picture and cost, one file each in nr-presets beside OptiScaler, with
// OptiScaler.ini's own sections and keys (docs/dlssnr/design/2026-12-22-saved-presets.md). What describes the game,
// the session or the machine is not part of one and stays as it is.
namespace DlssNr::SavedPresets
{
std::filesystem::path Directory();
std::vector<std::string> List(); // alphabetical

// The name as its file has it: no spaces at the ends, no trailing dots.
std::string Cleaned(const std::string& name);
bool Exists(const std::string& name);

// Why the name cannot be used, as menu text; null when it can.
const char* NameError(const std::string& name);

// Null on success, otherwise what went wrong, as menu text. A failed load changes nothing.
const char* Save(const std::string& name, const Config& config);
const char* Load(const std::string& name, Config& config);
const char* Rename(const std::string& from, const std::string& to);
const char* Delete(const std::string& name);

// The "Saved presets" section of the NR menu.
void RenderMenu(Config* config);
} // namespace DlssNr::SavedPresets
