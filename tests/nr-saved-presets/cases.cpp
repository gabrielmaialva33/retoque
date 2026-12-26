// The production DlssNr_SavedPresets.cpp over the real option type, pass codec and Config transactions.
#include "DlssNr_SavedPresets.h"
#include "Config.h"
#include "Util.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

#define CHECK(x)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(x))                                                                                                      \
        {                                                                                                              \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x);                                                    \
            std::exit(1);                                                                                              \
        }                                                                                                              \
    } while (0)

namespace P = DlssNr::SavedPresets;
namespace fs = std::filesystem;

static std::string read(const fs::path& path)
{
    std::ostringstream text;
    text << std::ifstream(path).rdbuf();
    return text.str();
}

static void write(const fs::path& path, const std::string& text) { std::ofstream(path) << text; }

int main(int, char** argv)
{
    g_dll = fs::path(argv[1]) / "OptiScaler.dll";
    const auto folder = fs::path(argv[1]) / "nr-presets";
    CHECK(P::Directory() == folder && P::List().empty() && !fs::exists(folder));

    // Names
    for (const char* bad : { "",   "   ", "...", " . ",  "a/b", "a\\b", "..\\x",   "a:b",  "a*",   "a?",   "a\"",
                             "<a", "a>",  "a|b", "a\nb", "CON", "con",  "nul.txt", "Com1", "LPT9", "COM0", " aux " })
        CHECK(P::NameError(bad) != nullptr);
    for (const char* good : { "a", "Common", "COM10", "console", "Soft look 2", "Noite \xC3\xA9", "a.b" })
        CHECK(P::NameError(good) == nullptr);
    CHECK(P::NameError(std::string(64, 'x')) == nullptr && P::NameError(std::string(65, 'x')) != nullptr);
    CHECK(P::Cleaned("  a b . ") == "a b" && P::Cleaned(".a") == ".a");

    // Everything a preset holds comes back, the rest is left alone
    Config made;
    made.DlssNrIntensity = 0.1f; // not exact in decimal
    made.DlssNrPreset = 2u;
    made.DlssNrAutoMask = false;
    made.DlssNrSkinStructure = -1.0f;
    made.DlssNrScalingDownscaler = Scaler::Bicubic;
    made.DlssNrWorkingScale = 0.6666667f;
    made.DlssNrPostTemperature = -12.5f;
    made.DlssNrCadence = 2u;
    made.SetDlssNrIndividualPassSettings(true);
    made.SetDlssNrPassCount(3);
    DlssNrPassSettings second;
    second.Reapply = true;
    second.Intensity = 0.3f;
    made.SetDlssNrPassOverrides(1, second);
    DlssNrPassSettings ninth;
    ninth.Style = 2;
    made.SetDlssNrPassOverrides(8, ninth);
    made.DlssNrEnabled = true;
    made.DlssNrStage = 1u;
    CHECK(P::Save("  Night. ", made) == nullptr);
    CHECK(P::Exists("Night") && P::List() == std::vector<std::string> { "Night" });
    CHECK(!fs::exists(folder / "Night.ini.tmp"));
    const auto text = read(folder / "Night.ini");
    CHECK(text.find("Enabled") == std::string::npos && text.find("Stage") == std::string::npos);

    Config other;
    other.DlssNrIntensity = 1.7f;
    other.DlssNrTransferStrength = 0.4f; // the preset has the default
    other.DlssNrEnabled = false;
    other.DlssNrStage = 0u;
    DlssNrPassSettings fourth;
    fourth.LocalTone = 0.2f;
    other.SetDlssNrPassOverrides(3, fourth); // the preset has none
    CHECK(P::Load("Night", other) == nullptr);
    CHECK(other.DlssNrIntensity.value_or_default() == 0.1f && other.DlssNrPreset.value_or_default() == 2u);
    CHECK(!other.DlssNrAutoMask.value_or_default() && other.DlssNrSkinStructure.value_or_default() == -1.0f);
    CHECK(other.DlssNrScalingDownscaler.value_or_default() == Scaler::Bicubic);
    CHECK(other.DlssNrWorkingScale.value_or_default() == 0.6666667f);
    CHECK(other.DlssNrPostTemperature.value_or_default() == -12.5f && other.DlssNrCadence.value_or_default() == 2u);
    CHECK(other.DlssNrTransferStrength.value_or_default() == 1.0f);
    CHECK(other.GetDlssNrPassCount() == 3 && other.DlssNrIndividualPassSettings.value_or_default());
    CHECK(other.GetDlssNrPassOverrides(1) == second && other.GetDlssNrPassOverrides(8) == ninth);
    CHECK(other.GetDlssNrPassOverrides(3) == DlssNrPassSettings {});
    CHECK(!other.DlssNrEnabled.value_or_default() && other.DlssNrStage.value_or_default() == 0u);
    // Saved again it is the same file
    CHECK(P::Save("Again", other) == nullptr && read(folder / "Again.ini") == text);

    // A value a profile set for this run stays one when the preset has the same
    Config profile;
    profile.DlssNrIntensity.set_volatile_value(0.1f);
    profile.DlssNrCadence.set_volatile_value(3u);
    CHECK(P::Load("Night", profile) == nullptr);
    CHECK(!profile.DlssNrIntensity.value_for_config().has_value());
    CHECK(profile.DlssNrCadence.value_for_config() == 2u);

    // Hand-edited: missing, malformed and out of range go to the default, never to the previous value
    write(folder / "edited.INI", "[DlssNr]\nPresetVersion=1\nIntensity=9\nLocalTone=x\nStyle=7\nPostGamma=nan\n"
                                 "ScalingDownscaler=99\nAutoMask=maybe\nPasses=500\nMinRatio=0,5\n"
                                 "[DlssNr.Pass2]\nIntensity=5\nStyle=1\n[DlssNr.Pass1]\nReapply=true\n");
    write(folder / "Other.txt", "x");
    write(folder / "con.ini", "[DlssNr]\nPresetVersion=1\n");
    fs::create_directory(folder / "folder.ini");
#ifndef _WIN32
    fs::rename(folder / "edited.INI", folder / "edited.ini"); // the host's file system is case-sensitive
#endif
    CHECK((P::List() == std::vector<std::string> { "Again", "edited", "Night" }));
    CHECK(P::Load("edited", other) == nullptr);
    CHECK(other.DlssNrIntensity.value_or_default() == 1.0f && other.DlssNrLocalTone.value_or_default() == 1.0f);
    CHECK(other.DlssNrStyle.value_or_default() == 0u && other.DlssNrPostGamma.value_or_default() == 0.0f);
    CHECK(other.DlssNrScalingDownscaler.value_or_default() == Scaler::Lanczos3);
    CHECK(other.DlssNrAutoMask.value_or_default() && other.GetDlssNrPassCount() == 10);
    // Scalers that no longer exist become the closest one that does
    for (const auto& [saved, kept] : std::initializer_list<std::pair<const char*, Scaler>> { { "0", Scaler::FSR1 },
                                                                                             { "1", Scaler::Bicubic },
                                                                                             { "2", Scaler::Bicubic },
                                                                                             { "3", Scaler::Bicubic },
                                                                                             { "4", Scaler::Lanczos3 },
                                                                                             { "5", Scaler::Bicubic },
                                                                                             { "6", Scaler::Lanczos3 },
                                                                                             { "7", Scaler::Magic } })
    {
        write(folder / "scaler.ini", std::string("[DlssNr]\nPresetVersion=1\nScalingDownscaler=") + saved + "\n");
        Config old;
        CHECK(P::Load("scaler", old) == nullptr && old.DlssNrScalingDownscaler.value_or_default() == kept);
    }
    fs::remove(folder / "scaler.ini");
    CHECK(other.DlssNrMinRatio.value_or_default() == 0.5f && other.DlssNrCadence.value_or_default() == 1u);
    DlssNrPassSettings styled;
    styled.Style = 1;
    CHECK(other.GetDlssNrPassOverrides(1) == styled && other.GetDlssNrPassOverrides(0) == DlssNrPassSettings {});

    // A file that is no preset, or not there, changes nothing
    write(folder / "ini.ini", "[DlssNr]\nIntensity=0.2\n");
    CHECK(P::Load("ini", other) != nullptr && P::Load("missing", other) != nullptr && P::Load("a/b", other) != nullptr);
    CHECK(other.DlssNrIntensity.value_or_default() == 1.0f);

    // Rename and delete
    CHECK(P::Rename("Again", "Night") != nullptr && P::Rename("missing", "x") != nullptr);
    CHECK(P::Rename("Again", "a|b") != nullptr && P::Exists("Again"));
    CHECK(P::Rename("Again", " Day ") == nullptr && P::Exists("Day") && !P::Exists("Again"));
    CHECK(P::Delete("Day") == nullptr && !P::Exists("Day") && P::Delete("Day") != nullptr);
    CHECK(P::Delete("folder") != nullptr && fs::exists(folder / "folder.ini"));

    // A write that cannot finish leaves the old preset and no debris
    fs::create_directories(folder / "Night.ini.tmp" / "x");
    CHECK(P::Save("Night", other) != nullptr && read(folder / "Night.ini") == text);
    fs::remove_all(folder / "Night.ini.tmp");
    fs::create_directories(folder / "Busy.ini" / "x");
    CHECK(P::Save("Busy", other) != nullptr && !fs::exists(folder / "Busy.ini.tmp"));

    std::puts("PASS: names, round trip, scope, hand-edited files, rename, delete and interrupted writes");
}
