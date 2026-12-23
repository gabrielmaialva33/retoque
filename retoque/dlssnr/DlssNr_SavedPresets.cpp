#include "pch.h"

#include "DlssNr_SavedPresets.h"

#include <Config.h>
#include <Util.h>

#include <SimpleIni.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <type_traits>

namespace DlssNr::SavedPresets
{
namespace
{
constexpr const char* Section = "DlssNr";
constexpr const char* VersionKey = "PresetVersion";
constexpr size_t MaxName = 64;

// Every master key a preset holds. tests/nr-saved-presets fails when a [DlssNr] key is neither here nor in its list of
// keys that stay out, so a new one is decided on purpose. Passes and the per-pass sections are handled apart.
template <class Visitor> void VisitKeys(Visitor&& visit)
{
    // The model's own settings, with the ranges OptiScaler.ini accepts.
    visit("Preset", &Config::DlssNrPreset, 0u, 3u);
    visit("Style", &Config::DlssNrStyle, 0u, 2u);
    visit("Intensity", &Config::DlssNrIntensity, 0.0f, 2.0f);
    visit("LocalStructure", &Config::DlssNrLocalStructure, 0.0f, 2.0f);
    visit("LocalTone", &Config::DlssNrLocalTone, 0.0f, 2.0f);
    visit("SkinStructure", &Config::DlssNrSkinStructure, -1.0f, 2.0f);
    visit("AutoMask", &Config::DlssNrAutoMask);

    visit("IndividualPassSettings", &Config::DlssNrIndividualPassSettings);
    visit("PassClamp", &Config::DlssNrPassClamp);
    visit("PassFeedback", &Config::DlssNrPassFeedback);
    visit("ReapplyGain", &Config::DlssNrReapplyGain);

    visit("WorkingScale", &Config::DlssNrWorkingScale);
    visit("ScalingDownscaler", &Config::DlssNrScalingDownscaler);
    visit("Transfer", &Config::DlssNrTransfer);
    visit("PeripheryCompression", &Config::DlssNrPeripheryCompression);
    visit("PeripheryCenter", &Config::DlssNrPeripheryCenter);
    visit("PeripheryWork", &Config::DlssNrPeripheryWork);

    visit("TransferStrength", &Config::DlssNrTransferStrength);
    visit("ColourStrength", &Config::DlssNrColourStrength);
    visit("MaxRatio", &Config::DlssNrMaxRatio);
    visit("MinRatio", &Config::DlssNrMinRatio);
    visit("HighlightRecovery", &Config::DlssNrHighlightRecovery);
    visit("ResidualLimit", &Config::DlssNrResidualLimit);
    visit("ReversibleMode", &Config::DlssNrReversibleMode);

    visit("StabilizerStrength", &Config::DlssNrStabilizerStrength);
    visit("StabilizerTolerance", &Config::DlssNrStabilizerTolerance);
    visit("Cadence", &Config::DlssNrCadence);
    visit("CadenceWithFrameGen", &Config::DlssNrCadenceWithFrameGen);
    visit("CadenceSmoothing", &Config::DlssNrCadenceSmoothing);
    visit("CadenceAdaptive", &Config::DlssNrCadenceAdaptive);
    visit("ExposureGovernor", &Config::DlssNrExposureGovernor);
    visit("LightLimiter", &Config::DlssNrLightLimiter);
    visit("DetailStability", &Config::DlssNrDetailStability);
    visit("DetailStabilityBlend", &Config::DlssNrDetailStabilityBlend);
    visit("DetailStabilityHold", &Config::DlssNrDetailStabilityHold);

    visit("PostExposure", &Config::DlssNrPostExposure);
    visit("PostBrightness", &Config::DlssNrPostBrightness);
    visit("PostGamma", &Config::DlssNrPostGamma);
    visit("PostBlacks", &Config::DlssNrPostBlacks);
    visit("PostWhites", &Config::DlssNrPostWhites);
    visit("PostContrast", &Config::DlssNrPostContrast);
    visit("PostTemperature", &Config::DlssNrPostTemperature);
    visit("PostSaturation", &Config::DlssNrPostSaturation);

    visit("WhitePointSource", &Config::DlssNrWhitePointSource);
    visit("WhitePointScale", &Config::DlssNrWhitePointScale);
    visit("WhitePointTrim", &Config::DlssNrWhitePointTrim);
    visit("ScanTrim", &Config::DlssNrScanTrim);
}

template <class T> std::string ToText(T value)
{
    if constexpr (std::is_same_v<T, bool>)
        return value ? "true" : "false";
    else if constexpr (std::is_same_v<T, float>)
        return PassConfig::FloatText(value);
    else
        return std::to_string(static_cast<uint32_t>(value));
}

template <class T> std::optional<T> FromText(const char* text)
{
    if constexpr (std::is_same_v<T, bool>)
        return PassConfig::Bool(text);
    else if constexpr (std::is_same_v<T, float>)
        return PassConfig::Float(text, std::numeric_limits<float>::lowest(), std::numeric_limits<float>::max());
    else if constexpr (std::is_same_v<T, Scaler>)
    {
        const auto value = PassConfig::UInt(text, static_cast<uint32_t>(Scaler::Count) - 1);
        return value ? std::optional(SupportedScaler(static_cast<Scaler>(*value))) : std::nullopt;
    }
    else
        return PassConfig::UInt(text, UINT32_MAX);
}

std::filesystem::path FromUtf8(const std::string& text) { return std::u8string(text.begin(), text.end()); }

std::string ToUtf8(const std::filesystem::path& path)
{
    const auto text = path.u8string();
    return { text.begin(), text.end() };
}

std::filesystem::path File(const std::string& name) { return Directory() / FromUtf8(Cleaned(name) + ".ini"); }

bool SameName(const std::string& a, const std::string& b) { return _stricmp(a.c_str(), b.c_str()) == 0; }
} // namespace

std::filesystem::path Directory() { return Util::DllPath().parent_path() / "nr-presets"; }

std::vector<std::string> List()
{
    std::vector<std::string> names;
    std::error_code error;
    for (std::filesystem::directory_iterator entry(Directory(), error), end; !error && entry != end;
         entry.increment(error))
    {
        std::error_code ignored;
        if (!entry->is_regular_file(ignored) || !SameName(ToUtf8(entry->path().extension()), ".ini"))
            continue;
        // A file copied there by hand can have a name this menu could not open again
        auto name = ToUtf8(entry->path().stem());
        if (NameError(name) == nullptr && Cleaned(name) == name)
            names.push_back(std::move(name));
    }
    std::ranges::sort(names, [](const auto& a, const auto& b) { return _stricmp(a.c_str(), b.c_str()) < 0; });
    return names;
}

std::string Cleaned(const std::string& name)
{
    const auto first = name.find_first_not_of(' ');
    if (first == std::string::npos)
        return {};
    const auto last = name.find_last_not_of(" .");
    return last == std::string::npos || last < first ? std::string {} : name.substr(first, last - first + 1);
}

const char* NameError(const std::string& raw)
{
    const auto name = Cleaned(raw);
    if (name.empty())
        return "Type a name for the preset.";
    if (name.size() > MaxName)
        return "That preset name is too long.";
    if (std::ranges::any_of(name, [](unsigned char c) { return c < 32 || std::strchr("\\/:*?\"<>|", c); }))
        return "A preset name cannot contain \\ / : * ? \" < > |";
    // Windows takes these as devices whatever follows the first dot
    const auto base = Cleaned(name.substr(0, name.find('.')));
    for (const char* device : { "CON", "PRN", "AUX", "NUL" })
        if (SameName(base, device))
            return "Windows reserves that name.";
    if (base.size() == 4 && (SameName(base.substr(0, 3), "COM") || SameName(base.substr(0, 3), "LPT")) &&
        std::isdigit(static_cast<unsigned char>(base[3])))
        return "Windows reserves that name.";
    return nullptr;
}

bool Exists(const std::string& name)
{
    std::error_code error;
    return NameError(name) == nullptr && std::filesystem::is_regular_file(File(name), error);
}

const char* Save(const std::string& name, const Config& config)
{
    if (const char* problem = NameError(name))
        return problem;

    CSimpleIniA ini;
    ini.SetUnicode();
    ini.SetValue(Section, VersionKey, "1");
    // Explicit values, defaults included: what the preset looks like must not follow a later default or profile.
    VisitKeys([&](const char* key, auto member, auto...)
              { ini.SetValue(Section, key, ToText((config.*member).value_or_default()).c_str()); });
    ini.SetValue(Section, "Passes", std::to_string(config.GetDlssNrPassCount()).c_str());
    PassConfig::Overrides passes;
    for (uint32_t i = 0; i < PassConfig::MaxPasses; ++i)
        PassConfig::Set(passes, i, config.GetDlssNrPassOverrides(i));
    PassConfig::Save(ini, passes);

    // Written aside first, so a full disk or a crash keeps the preset that was there
    const auto file = File(name);
    auto temporary = file;
    temporary += ".tmp";
    std::error_code error;
    std::filesystem::create_directories(Directory(), error);
    if (ini.SaveFile(temporary.c_str()) >= 0)
    {
        std::filesystem::rename(temporary, file, error);
        if (!error)
            return nullptr;
    }
    std::filesystem::remove(temporary, error);
    return "The preset could not be written.";
}

const char* Load(const std::string& name, Config& config)
{
    if (const char* problem = NameError(name))
        return problem;
    CSimpleIniA ini;
    ini.SetUnicode();
    if (!Exists(name) || ini.LoadFile(File(name).c_str()) < 0)
        return "The preset could not be read.";
    if (ini.GetValue(Section, VersionKey) == nullptr)
        return "That file is not an NR preset.";

    // A key that is missing or unreadable goes to its default, never to what the last preset left
    VisitKeys(
        [&](const char* key, auto member, auto... range)
        {
            auto unset = config.*member;
            unset.reset();
            const auto fallback = unset.value_or_default();
            using T = std::remove_cv_t<decltype(fallback)>;
            auto value = FromText<T>(ini.GetValue(Section, key));
            if constexpr (sizeof...(range) == 2)
            {
                const auto [low, high] = std::array { T(range)... };
                if (value && (*value < low || *value > high))
                    value.reset();
            }
            const T wanted = value.value_or(fallback);
            // An unchanged setting is not touched: writing it would make a run-time value a saved one
            if ((config.*member).value_or_default() != wanted)
                config.SetDlssNrMasterSetting(member, wanted);
        });
    const auto passes = PassConfig::Load(ini);
    for (uint32_t i = 0; i < PassConfig::MaxPasses; ++i)
        if (const auto wanted = PassConfig::Get(passes, i); !(config.GetDlssNrPassOverrides(i) == wanted))
            config.SetDlssNrPassOverrides(i, wanted);
    if (const auto count = PassConfig::Count(ini.GetValue(Section, "Passes")).value_or(1);
        config.GetDlssNrPassCount() != count)
        config.SetDlssNrPassCount(count);
    return nullptr;
}

const char* Rename(const std::string& from, const std::string& to)
{
    if (const char* problem = NameError(to))
        return problem;
    if (!Exists(from))
        return "The preset could not be read.";
    // A change of letter case only is the same file to Windows
    if (Exists(to) && !SameName(Cleaned(from), Cleaned(to)))
        return "A preset with that name already exists.";
    std::error_code error;
    std::filesystem::rename(File(from), File(to), error);
    return error ? "The preset could not be renamed." : nullptr;
}

const char* Delete(const std::string& name)
{
    std::error_code error;
    return Exists(name) && std::filesystem::remove(File(name), error) && !error ? nullptr
                                                                                : "The preset could not be deleted.";
}
} // namespace DlssNr::SavedPresets
