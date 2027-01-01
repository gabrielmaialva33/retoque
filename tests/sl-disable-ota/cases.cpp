#include "pch.h"
#include "fakes.h"

#include <cstdio>
#include <cstdlib>

namespace GameConfigsSlice
{
// @GAME_CONFIG_SETTING@
} // namespace GameConfigsSlice

// @HKSLINIT_BODY@

namespace
{
std::vector<RecordedInitCall> g_calls;
sl::Result g_nextResult = sl::Result::eOk;
int g_failures = 0;

#define CHECK(expr)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(expr))                                                                                                   \
        {                                                                                                              \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);                                       \
            ++g_failures;                                                                                              \
        }                                                                                                              \
    } while (0)

void gameLogCallback(sl::LogType, const char*) {}

sl::Result fakeSlInit(const sl::Preferences& pref, uint64_t sdkVersion)
{
    RecordedInitCall call;
    call.flags = pref.flags;
    call.logLevel = pref.logLevel;
    call.logCallback = pref.logMessageCallback;
    call.renderApi = pref.renderAPI;
    call.engine = pref.engine;
    call.sdkVersion = sdkVersion;

    // Deep-copy array spans during o_slInit: under ASan, a dangling localFeaturesToLoad or storage buffer faults here.
    if (pref.featuresToLoad != nullptr && pref.numFeaturesToLoad > 0)
        call.features.assign(pref.featuresToLoad, pref.featuresToLoad + pref.numFeaturesToLoad);

    if (pref.pathsToPlugins != nullptr && pref.numPathsToPlugins > 0)
    {
        for (uint32_t i = 0; i < pref.numPathsToPlugins; ++i)
            call.pluginPaths.emplace_back(pref.pathsToPlugins[i] != nullptr ? pref.pathsToPlugins[i] : L"");
    }

    g_calls.push_back(std::move(call));
    return g_nextResult;
}

void resetFixture(const std::filesystem::path& mainDir = L"/nonexistent/opti")
{
    g_calls.clear();
    g_nextResult = sl::Result::eOk;
    ImGui::notifications.clear();
    Util::fileVersions.clear();
    Util::exePath = mainDir / "game.exe";

    auto* cfg = Config::Instance();
    cfg->MainDllPath = mainDir;
    cfg->DisableOTA.reset();

    auto& st = State::Instance();
    st.activeFgInput = FGInput::NoFG;
    st.activeFgOutput = FGOutput::NoFG;
    st.gameQuirks = 0;

    StreamlineHooks::o_logCallback = nullptr;
    StreamlineHooks::renderApi = sl::RenderAPI::eCount;
    StreamlineHooks::o_slInit = &fakeSlInit;
    StreamlineHooks::hookedInterposerPath.clear();
    g_modulePath.clear();

    DlssNr::SlNativeNr::Instance().Reset();
}

constexpr uint64_t bits(sl::PreferenceFlags f) { return static_cast<uint64_t>(f); }
} // namespace

int main(int argc, char** argv)
{
    const auto kOtaMask = sl::PreferenceFlags::eAllowOTA | sl::PreferenceFlags::eLoadDownloadedPlugins;

    // @ENUM_ARRAYS@

    const sl::PreferenceFlags flagVectors[] = {
        // Default sl::Preferences{} flags (eDisableCLStateTracking | eAllowOTA | eLoadDownloadedPlugins).
        sl::Preferences {}.flags,
        sl::PreferenceFlags::eAll,
        sl::PreferenceFlags::eAllowOTA | sl::PreferenceFlags::eUseManualHooking,
        sl::PreferenceFlags::eLoadDownloadedPlugins | sl::PreferenceFlags::eUseFrameBasedResourceTagging,
        sl::PreferenceFlags::eDisableCLStateTracking | sl::PreferenceFlags::eUseManualHooking,
        static_cast<sl::PreferenceFlags>(0),
    };

    // 1. Full Cartesian matrix: every DisableOTA state x every FGInput x every FGOutput x every incoming flag mask.
    // Specifically covers both hkslInit return paths (the DLSS-G feature-strip early return and the fall-through
    // return).
    for (bool disableOta : { false, true })
    {
        for (auto in : kAllInputs)
        {
            for (auto out : kAllOutputs)
            {
                for (auto inFlags : flagVectors)
                {
                    resetFixture();
                    Config::Instance()->DisableOTA = disableOta;
                    State::Instance().activeFgInput = in;
                    State::Instance().activeFgOutput = out;
                    g_nextResult = (disableOta ? sl::Result::eOk : sl::Result::eErrorNotInitialized);

                    const sl::Feature requested[] = {
                        sl::kFeatureDLSS,
                        sl::kFeatureDLSS_G,
                        sl::kFeatureReflex,
                        static_cast<sl::Feature>(DlssNr::SlNativeNr::kFeatureDlssNr),
                    };

                    sl::Preferences pref {};
                    pref.flags = inFlags;
                    pref.featuresToLoad = requested;
                    pref.numFeaturesToLoad = static_cast<uint32_t>(std::size(requested));
                    pref.logMessageCallback = &gameLogCallback;
                    pref.renderAPI = sl::RenderAPI::eVulkan;
                    pref.engine = sl::EngineType::eUnreal;

                    constexpr uint64_t kVer = 0x0002000Bull;
                    const auto res = StreamlineHooks::hkslInit(pref, kVer);
                    CHECK(res == g_nextResult);
                    CHECK(g_calls.size() == 1);
                    if (g_calls.size() != 1)
                        continue;

                    const auto& call = g_calls[0];
                    const uint64_t expectedFlags = disableOta ? (bits(inFlags) & ~bits(kOtaMask)) : bits(inFlags);
                    CHECK(bits(call.flags) == expectedFlags);
                    if (disableOta)
                    {
                        CHECK((bits(call.flags) & bits(sl::PreferenceFlags::eAllowOTA)) == 0);
                        CHECK((bits(call.flags) & bits(sl::PreferenceFlags::eLoadDownloadedPlugins)) == 0);
                    }

                    // Common side effects must remain identical across both return paths.
                    CHECK(call.sdkVersion == kVer);
                    CHECK(call.logLevel == sl::LogLevel::eCount);
                    CHECK(call.logCallback == &StreamlineHooks::streamlineLogCallback);
                    CHECK(StreamlineHooks::o_logCallback == &gameLogCallback);
                    CHECK(StreamlineHooks::renderApi == sl::RenderAPI::eVulkan);
                    CHECK((State::Instance().gameQuirks & static_cast<uint64_t>(GameQuirk::ForceUnrealEngine)) != 0);

                    // Native NR observation sees the game's original list before DLSS-G stripping.
                    std::vector<std::string> lines;
                    (void) DlssNr::SlNativeNr::AskInto(DlssNr::SlNativeNr::Instance(), lines, 100);
                    CHECK(!lines.empty());

                    // DLSS-G feature removal applies iff FGInput::DLSSG or FGOutput::DLSSG.
                    const bool dlssgManaged = (in == FGInput::DLSSG || out == FGOutput::DLSSG);
                    if (dlssgManaged)
                    {
                        const std::vector<sl::Feature> expectedFeatures = {
                            sl::kFeatureDLSS,
                            sl::kFeatureReflex,
                            static_cast<sl::Feature>(DlssNr::SlNativeNr::kFeatureDlssNr),
                        };
                        CHECK(call.features == expectedFeatures);
                    }
                    else
                    {
                        const std::vector<sl::Feature> expectedFeatures(std::begin(requested), std::end(requested));
                        CHECK(call.features == expectedFeatures);
                    }
                }
            }
        }
    }

    // 2. Per-game default from GameConfigs.cpp (volatile DisableOTA = true) reaches the DLSS-G early return,
    // yields to an explicit INI DisableOTA = false, and never serializes to value_for_config().
    {
        resetFixture();
        State::Instance().activeFgInput = FGInput::DLSSG;
        State::Instance().activeFgOutput = FGOutput::DLSSG;

        auto gameRule = (GameConfigsSlice::DisableOTA = true);
        CHECK(gameRule.apply());
        CHECK(!Config::Instance()->DisableOTA.value_for_config().has_value());

        const sl::Feature requested[] = { sl::kFeatureDLSS, sl::kFeatureDLSS_G };
        sl::Preferences pref {};
        pref.featuresToLoad = requested;
        pref.numFeaturesToLoad = 2;
        CHECK(bits(pref.flags) == bits(sl::PreferenceFlags::eDisableCLStateTracking | sl::PreferenceFlags::eAllowOTA |
                                       sl::PreferenceFlags::eLoadDownloadedPlugins));

        CHECK(StreamlineHooks::hkslInit(pref, sl::kSDKVersion) == sl::Result::eOk);
        CHECK(g_calls.size() == 1);
        CHECK(bits(g_calls[0].flags) == bits(sl::PreferenceFlags::eDisableCLStateTracking));
        CHECK(g_calls[0].features == std::vector<sl::Feature> { sl::kFeatureDLSS });

        // Explicit user INI DisableOTA=false wins over GameConfigs.cpp volatile default.
        resetFixture();
        State::Instance().activeFgInput = FGInput::DLSSG;
        Config::Instance()->DisableOTA.set_from_config(std::optional<bool> { false });
        CHECK(!gameRule.apply());
        CHECK(StreamlineHooks::hkslInit(pref, sl::kSDKVersion) == sl::Result::eOk);
        CHECK(g_calls.size() == 1);
        CHECK(bits(g_calls[0].flags) == bits(pref.flags));
    }

    // 3. NvngxFG local streamline replacement path + FGOutput::DLSSG early return together:
    // local path insertion and DisableOTA flag clearing both reach o_slInit cleanly.
    if (argc > 1)
    {
        const std::filesystem::path tempRoot(argv[1]);
        const auto mainDir = tempRoot / "opti";
        const auto localSl = mainDir / "streamline";
        const auto gameSl = tempRoot / "game_sl";
        std::filesystem::create_directories(localSl);
        std::filesystem::create_directories(gameSl);

        resetFixture(mainDir);
        for (const auto* name : { "sl.common.dll", "sl.dlss_g.dll" })
        {
            std::FILE* f1 = std::fopen((localSl / name).string().c_str(), "wb");
            if (f1)
                std::fclose(f1);
            std::FILE* f2 = std::fopen((gameSl / name).string().c_str(), "wb");
            if (f2)
                std::fclose(f2);
            Util::fileVersions[(localSl / name).wstring()] = { 2, 14, 0, 0 };
            Util::fileVersions[(gameSl / name).wstring()] = { 2, 7, 0, 0 };
        }

        Config::Instance()->DisableOTA = true;
        State::Instance().activeFgInput = FGInput::NvngxFG;
        State::Instance().activeFgOutput = FGOutput::DLSSG;

        const std::wstring gameSlW = gameSl.wstring();
        const wchar_t* pluginPaths[] = { gameSlW.c_str() };
        const sl::Feature requested[] = { sl::kFeatureDLSS_G, sl::kFeatureReflex };

        sl::Preferences pref {};
        pref.flags = sl::PreferenceFlags::eAll;
        pref.pathsToPlugins = pluginPaths;
        pref.numPathsToPlugins = 1;
        pref.featuresToLoad = requested;
        pref.numFeaturesToLoad = 2;

        // Newer plugins need the GetDesc hook of the game's interposer on D3D, wherever its path comes from.
        const auto interposer = [&](const char* name, std::string_view content)
        {
            const auto path = tempRoot / name;
            std::ofstream(path, std::ios::binary) << content;
            return path.wstring();
        };
        const auto oldInterposer = interposer("old.dll", std::string_view("MZ\0IDXGISwapChain_Present\0", 27));
        const auto newInterposer = interposer("new.dll", std::string_view("MZ\0IDXGISwapChain_GetDesc\0", 27));
        const struct
        {
            std::wstring path, modulePath;
            sl::RenderAPI api;
            bool replaced;
        } interposers[] = {
            { oldInterposer, L"", sl::RenderAPI::eD3D12, false },
            { oldInterposer, L"", sl::RenderAPI::eD3D11, false },
            { oldInterposer, L"", sl::RenderAPI::eVulkan, true },
            { (tempRoot / "gone.dll").wstring(), L"", sl::RenderAPI::eD3D12, false },
            { L"", L"", sl::RenderAPI::eD3D12, false },
            { L"", newInterposer, sl::RenderAPI::eD3D12, true },
            { newInterposer, oldInterposer, sl::RenderAPI::eD3D12, true },
        };
        for (const auto& test : interposers)
        {
            g_calls.clear();
            ImGui::notifications.clear();
            StreamlineHooks::hookedInterposerPath = test.path;
            g_modulePath = test.modulePath;
            pref.renderAPI = test.api;
            CHECK(StreamlineHooks::hkslInit(pref, sl::kSDKVersion) == sl::Result::eOk);
            CHECK(g_calls.size() == 1 && g_calls[0].pluginPaths.size() == (test.replaced ? 2u : 1u));
            CHECK(ImGui::notifications.size() == (test.replaced ? 0u : 1u));
        }

        g_calls.clear();
        pref.renderAPI = sl::RenderAPI::eD3D12;
        StreamlineHooks::hookedInterposerPath = newInterposer;
        CHECK(StreamlineHooks::hkslInit(pref, sl::kSDKVersion) == sl::Result::eOk);
        CHECK(g_calls.size() == 1);
        CHECK(bits(g_calls[0].flags) == (bits(sl::PreferenceFlags::eAll) & ~bits(kOtaMask)));
        CHECK(g_calls[0].pluginPaths.size() == 2 && g_calls[0].pluginPaths[0] == localSl.wstring());
        CHECK(g_calls[0].features == std::vector<sl::Feature> { sl::kFeatureReflex });
    }

    if (g_failures != 0)
        return 1;

    std::puts("PASS: hkslInit clears eAllowOTA and eLoadDownloadedPlugins across all FGInput/FGOutput paths");
    return 0;
}
