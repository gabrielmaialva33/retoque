#include <algorithm>
#include <cassert>
#include <cctype>
#include <concepts>
#include <format>
#include <optional>
#include <string>
#include <vector>
#include <cstdio>
#define SI_NO_CONVERSION
#include <SimpleIni.h>
#include "DlssgPresetPolicy.h"
// @@OPTIONAL@@
// @@BOOL@@
class Config
{
  public:
    // @@DECLARATION@@
    bool _belowAdaUnlockAtStart = false;
    std::optional<bool> readBool(std::string section, std::string key);
    void Start()
    {
        Read();
        // @@STARTUP@@
    }
    CSimpleIniA ini;
    std::vector<std::string> _log;
    static Config* current;
    static Config* Instance() { return current; }
    std::optional<std::string> readString(std::string section, std::string key, bool lowercase = false);
    void Read()
    { // @@READ@@
    }
    void Save()
    {
        current = this; // @@SAVE@@
    }
};
Config* Config::current = nullptr;
// @@READSTRING@@
// @@READBOOL@@
int main()
{
    for (const char* value : { "auto", "junk", "true", "false" })
    {
        Config config;
        config.ini.SetValue("DLSSG", "BelowAdaUnlock", value);
        config.Start();
        const bool enabled = std::string(value) == "true";
        assert(config.BelowAdaUnlockAtStart() == enabled);
        config.Save();
        std::string text;
        config.ini.Save(text);
        Config restored;
        restored.ini.LoadData(text);
        restored.Start();
        assert(restored.BelowAdaUnlockAtStart() == enabled);
        // CustomOptional serializes an explicit default (false) as auto.
        assert(std::string(restored.ini.GetValue("DLSSG", "BelowAdaUnlock")) == (enabled ? "true" : "auto"));
        config.FGDLSSGBelowAdaUnlock.reset();
        config.ini.SetValue("DLSSG", "BelowAdaUnlock", enabled ? "false" : "true");
        config.Read();
        assert(config.FGDLSSGBelowAdaUnlock.value_or_default() != enabled);
        assert(config.BelowAdaUnlockAtStart() == enabled);
    }
    for (const char* text : { "auto", "AUTO", "a", "B", "c", "junk", "4" })
    {
        Config config;
        config.ini.SetValue("DLSSG", "AdaMfgPreset", text);
        config.Read();
        const auto parsed = DlssgPresetPolicy::Parse(text).value_or(DlssgPresetPolicy::Preset::Auto);
        assert(config.FGDLSSGAdaMfgPreset.value_or_default() == DlssgPresetPolicy::Name(parsed));
        config.Save();
        assert(std::string(config.ini.GetValue("DLSSG", "AdaMfgPreset")) == DlssgPresetPolicy::Name(parsed));
        std::string saved;
        config.ini.Save(saved);
        Config restored;
        restored.ini.LoadData(saved);
        restored.Read();
        assert(restored.FGDLSSGAdaMfgPreset.value_or_default() == config.FGDLSSGAdaMfgPreset.value_or_default());
    }
    Config missing;
    missing.Read();
    missing.Save();
    assert(std::string(missing.ini.GetValue("DLSSG", "AdaMfgPreset")) == "auto");
    missing.FGDLSSGAdaMfgPreset = "c";
    missing.Save();
    assert(std::string(missing.ini.GetValue("DLSSG", "AdaMfgPreset")) == "c");
    missing.FGDLSSGAdaMfgPreset.reset();
    missing.Save();
    assert(std::string(missing.ini.GetValue("DLSSG", "AdaMfgPreset")) == "auto");
    std::puts("Production Config read/save/read: PASS");
}
