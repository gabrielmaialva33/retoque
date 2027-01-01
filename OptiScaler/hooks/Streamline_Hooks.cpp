#include <pch.h>

#include "Streamline_Hooks.h"
#include "Vulkan_Hooks.h"

#include <Util.h>
#include <Config.h>

#include <nvapi/fakenvapi.h>
#include <misc/IdentifyGpu.h>
#include <hooks/Reflex_Hooks.h>
#include <framegen/dlssg/MfgUnlock.h>
#include <framegen/dlssg/MfgAmpere.h>
#include <dlssnr/DlssNr_SlBoundaryProbe.h>
#include <dlssnr/DlssNr_SlNativeNr.h>
#include <dlssnr/DlssNr_SlTagInventory.h>
#include <dlssnr/DlssNr_PresentReset.h>
#include <dlssnr/DlssNr_SlPresentGuides.h>
#include <dlssnr/DlssNr_MemoryRelease.h>
#include <hooks/DetourRecord.h>
#include <dlssnr/DlssNr_VkPresentHost.h>
#include <hooks/Streamline_DlssgRequest.h>
#include <hooks/Streamline_DlssgTransientStatus.h>
#include <hooks/Streamline_OwnFgSwapchain.h>
#include <hooks/Streamline_LogRepeat.h>
#include <menu/menu_overlay_base.h>
#include <framegen/nvngx/Nvngx_FG.h>
#include <framegen/nvngx/NvngxReprojection_Dx12.h>
#include <framegen/IFGFeature.h>
#include <upscalers/nvngx/Nvngx_RR.h>
#include <framegen/xefg/XeFG_Dx12.h>
#include <proxies/KernelBase_Proxy.h>
#include <proxies/Streamline_Proxy.h>
#include <imgui/ImGuiNotify.hpp>

#include <json.hpp>
#include <sl1_reflex.h>
#include <magic_enum.hpp>
#include "detours/detours.h"
#include <atomic>
#include <chrono>
#include <mutex>

// Detours allows one transaction in flight per process. Every hook*/unhook* below runs its own
// DetourTransactionBegin...Commit from inside the LoadLibrary hook, as Streamline's plugin manager maps
// each sl.*.dll, and nothing serialised them: two overlapping made DetourTransactionCommit fail with
// ERROR_INVALID_OPERATION (0x10DD), "Failed to hook DLSS: 10DD", and Streamline gave up on its plugins
// ("DLSS options will be disabled"). Held across each Begin...Commit in this file and nothing else, so it
// is always the innermost lock. Transactions in other files are not covered.
static std::mutex g_detoursTransactionMutex;
#include <shaders/reproject/mouseInputs/InputCollection.h>
#include <hooks/Reflex_Hooks.h>
#include <framegen/overlap/FGOverlap.h>
#include <framegen/overlap/FGOverlapPacer.h>
#include <framegen/overlap/FGOverlapStreamlineHost_Dx12.h>

#include <fstream>
#include <intrin.h>
#include <psapi.h>
#pragma intrinsic(_ReturnAddress)

static std::wstring GetModulePath(HMODULE module)
{
    if (module == nullptr)
        return {};

    wchar_t buffer[MAX_PATH * 2] {};
    const auto len = GetModuleFileNameW(module, buffer, static_cast<DWORD>(std::size(buffer)));
    return std::wstring(buffer, len);
}

// Threads holding the loader lock wait for the plugin mutexes (LoadLibraryCheckW of a nested load), so code holding
// one must not take the loader lock. GetModuleFileNameW and GetProcAddress can (always under Wine), these two don't.

// NT path of the file mapped at address, empty if nothing is mapped there
static std::wstring GetMappedPath(const void* address)
{
    wchar_t buffer[MAX_PATH * 2] {};
    const auto len = K32GetMappedFileNameW(GetCurrentProcess(), const_cast<void*>(address), buffer,
                                           static_cast<DWORD>(std::size(buffer)));
    return std::wstring(buffer, len);
}

// Reads the export table directly
static void* FindExport(HMODULE module, const char* name)
{
    struct Context
    {
        const char* name;
        void* code;
    } context { name, nullptr };

    DetourEnumerateExports(module, &context,
                           [](PVOID ctx, ULONG, LPCSTR exportName, PVOID code) -> BOOL
                           {
                               auto c = static_cast<Context*>(ctx);
                               if (exportName == nullptr || strcmp(exportName, c->name) != 0)
                                   return TRUE;

                               c->code = code;
                               return FALSE;
                           });

    return context.code;
}

// Streamline refuses every plugin newer than the game's interposer for these application IDs: Call of Duty: Black
// Ops 6 (Modern Warfare 4 uses its ID), F1 24, Call of Duty: Modern Warfare III (2023) and the Battlefield 6 open
// beta. With the streamline folder's plugins first, none of the game's plugins would load there.
static bool RefusesNewerPlugins(uint32_t applicationId)
{
    switch (applicationId)
    {
    case 0x0623e7c8:
    case 0x0616fc0b:
    case 0x061198bf:
    case 0x06323d82:
        return true;
    default:
        return false;
    }
}

// A plugin's hooks reach it only through the interposer's own table, keyed by these names. Without the file there's
// no telling, so it counts as missing.
static bool InterposerHasHook(const std::wstring& interposerPath, std::string_view hookName)
{
    if (interposerPath.empty())
        return false;

    std::ifstream file(std::filesystem::path(interposerPath), std::ios::binary);

    if (!file)
        return false;

    const std::string image((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return image.find(hookName) != std::string::npos;
}

// Plugin may fail (denylist etc.) and leave pluginJSON empty
static bool HasPluginJson(bool result, const char** pluginJSON)
{
    return result && pluginJSON != nullptr && *pluginJSON != nullptr && **pluginJSON != '\0';
}

// SystemCaps lives inside sl.common's image. When Streamline drops one sl.common copy and keeps another,
// a pointer we got earlier can point into an unmapped (or reused) range, so check before every access.
static bool IsWritableMemory(const void* address, size_t size)
{
    if (address == nullptr)
        return false;

    MEMORY_BASIC_INFORMATION mbi {};
    if (VirtualQuery(address, &mbi, sizeof(mbi)) != sizeof(mbi))
        return false;

    if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0)
        return false;

    constexpr DWORD writable = PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    if ((mbi.Protect & writable) == 0)
        return false;

    const auto end = reinterpret_cast<uintptr_t>(address) + size;
    const auto regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    return end <= regionEnd;
}

static bool IsSL1AndFGActive()
{
    const auto& state = State::Instance();

    return state.streamlineVersion.major == 1 && state.activeFgInput == FGInput::DLSSG &&
           state.activeFgOutput != FGOutput::NoFG;
}

// Game's SL1 DLSSG has to stay inert when we use its inputs or provide DLSSG ourselves,
// otherwise its swapchain hooks end up stacked on top of our FG swapchain
static bool IsSL1AndDLSSGManaged()
{
    const auto& state = State::Instance();

    return state.streamlineVersion.major == 1 &&
           (state.activeFgInput == FGInput::DLSSG || state.activeFgOutput == FGOutput::DLSSG);
}

static void PatchSL1PluginJson(nlohmann::json& configJson)
{
    if (!IsSL1AndDLSSGManaged())
        return;

    LOG_DEBUG("Patching SL1 plugin JSON for external FG management");

    if (configJson.contains("/hooks"_json_pointer))
        configJson["hooks"].clear();

    if (configJson.contains("/exclusive_hooks"_json_pointer))
        configJson["exclusive_hooks"].clear();

    if (configJson.contains("/external/feature/tags"_json_pointer))
        configJson["external"]["feature"]["tags"].clear();

    if (configJson.contains("/vsync/supported"_json_pointer))
        configJson["vsync"]["supported"] = true;

    if (configJson.contains("/external/hws/required"_json_pointer))
        configJson["external"]["hws"]["required"] = false;
}

// Both callbacks share one filter: a game that loads both interfaces still has one log
static StreamlineLogRepeat::Filter streamlineRepeats;

// Empty for a line written for the first time, else how many repeats it stands for
static std::string StreamlineRepeatSuffix(const StreamlineLogRepeat::Decision& decision)
{
    if (decision.folded == 0)
        return {};

    return std::format(" (repeated {} more times since the previous line, not written)", decision.folded);
}

char* StreamlineHooks::trimStreamlineLog(const char* msg)
{
    char* result = (char*) malloc(strlen(msg) + 1);
    if (!result)
        return nullptr;

    strcpy(result, msg);

    size_t length = strlen(result);
    if (length > 0 && result[length - 1] == '\n')
    {
        result[length - 1] = '\0';
    }

    return result;
}

void StreamlineHooks::streamlineLogCallback(sl::LogType type, const char* msg)
{
    if (msg == nullptr)
        return;

    char* trimmed_msg = trimStreamlineLog(msg);
    if (trimmed_msg != nullptr)
    {
        DlssNr::VkPresentHost::NoteStreamline(type == sl::LogType::eInfo   ? 0
                                              : type == sl::LogType::eWarn ? 1
                                                                           : 2,
                                              trimmed_msg);
        const auto decision = streamlineRepeats.Observe(trimmed_msg, StreamlineLogRepeat::Clock::now());
        const std::string repeats = StreamlineRepeatSuffix(decision);

        if (decision.write)
        {
            switch (type)
            {
            case sl::LogType::eWarn:
                LOG_WARN("{}{}", trimmed_msg, repeats);
                break;
            case sl::LogType::eInfo:
                LOG_INFO("{}{}", trimmed_msg, repeats);
                break;
            case sl::LogType::eError:
                LOG_ERROR("{}{}", trimmed_msg, repeats);
                break;
            case sl::LogType::eCount:
                LOG_ERROR("{}{}", trimmed_msg, repeats);
                break;
            }
        }

        free(trimmed_msg);
    }

    if (o_logCallback != nullptr)
        o_logCallback(type, msg);
}

sl::Result StreamlineHooks::hkslInit(const sl::Preferences& pref, uint64_t sdkVersion)
{
    LOG_FUNC();

    // Whether the game asked for its own Neural Rendering (sl.dlss_nr), from its list before anything here edits it.
    // Recorded only (DlssNr_SlNativeNr.h): an atomic, nothing decided or said.
    DlssNr::SlNativeNr::OnInit(pref.featuresToLoad, pref.numFeaturesToLoad);

    sl::Preferences localPref = pref;

    if (localPref.logMessageCallback != &streamlineLogCallback)
        o_logCallback = localPref.logMessageCallback;
    localPref.logLevel = sl::LogLevel::eCount;
    localPref.logMessageCallback = &streamlineLogCallback;

    // renderAPI is optional so need to be careful, should only matter for Vulkan
    renderApi = localPref.renderAPI;

    // Treat engine type set in Streamline as ground truth
    if (localPref.engine == sl::EngineType::eUnreal)
        State::Instance().gameQuirks |= GameQuirk::ForceUnrealEngine;

    std::filesystem::path localSlPath(Config::Instance()->MainDllPath.value());
    localSlPath = localSlPath / L"streamline"; // Hardcoded streamline folder

    auto localSlPathStr = localSlPath.wstring();

    std::vector<const wchar_t*> storage;

    // Replace the SL files to allow for MFG
    if (State::Instance().activeFgInput == FGInput::NvngxFG && std::filesystem::exists(localSlPath / L"sl.common.dll"))
    {
        storage.assign(localPref.pathsToPlugins, localPref.pathsToPlugins + localPref.numPathsToPlugins);

        std::filesystem::path pluginsDir;

        // Find the first path that contains sl.common.dll
        // If storage is empty, look in the exe folder. pathsToPlugins is an optional field
        if (storage.empty())
        {
            std::filesystem::path exeFolder = Util::ExePath().parent_path();
            if (std::filesystem::exists(exeFolder / L"sl.common.dll"))
            {
                pluginsDir = exeFolder;
            }
        }
        else
        {
            for (const wchar_t* pathStr : storage)
            {
                if (!pathStr)
                    continue;

                std::filesystem::path p = pathStr;
                if (std::filesystem::exists(p / L"sl.common.dll"))
                {
                    pluginsDir = p;
                    break;
                }
            }
        }

        std::vector<std::string> missingDlls;
        bool hasNewerPlugin = false;

        // If we found the plugins folder, scan its contents
        if (!pluginsDir.empty() && std::filesystem::exists(pluginsDir))
        {
            for (const auto& entry : std::filesystem::directory_iterator(pluginsDir))
            {
                if (!entry.is_regular_file())
                    continue;

                std::wstring filename = entry.path().filename().wstring();

                std::wstring lowerName = filename;
                to_lower_in_place(lowerName);

                // Skip interposer
                if (lowerName == L"sl.interposer.dll")
                    continue;

                const bool isSlDll = lowerName.starts_with(L"sl.") && lowerName.ends_with(L".dll");
                const bool isNvLowLatency = lowerName == L"nvlowlatencyvk.dll";

                if (isSlDll || isNvLowLatency)
                {
                    std::filesystem::path localDllPath = localSlPath / filename;

                    // Check if localSlPath also has this DLL
                    if (!std::filesystem::exists(localDllPath))
                    {
                        missingDlls.push_back(entry.path().filename().string());
                    }
                    else
                    {
                        // Compare versions
                        version_t pluginVer, pluginProdVer;
                        version_t localVer, localProdVer;

                        bool gotPluginVer = Util::GetFileVersion(entry.path().wstring(), &pluginVer, &pluginProdVer);
                        bool gotLocalVer = Util::GetFileVersion(localDllPath.wstring(), &localVer, &localProdVer);

                        if (gotPluginVer && gotLocalVer)
                        {
                            if (localVer > pluginVer)
                            {
                                hasNewerPlugin = true;
                            }
                        }
                    }
                }
            }
        }

        // Modern Warfare 4 lost DLSS and DLSSG with the streamline folder's plugins: Streamline refused all of them
        // for the game's application ID. Vulkan games go through the same check.
        if (hasNewerPlugin && RefusesNewerPlugins(localPref.applicationId))
        {
            LOG_WARN("Streamline refuses plugins newer than the game's for application id 0x{:08x}, the game keeps "
                     "its own",
                     localPref.applicationId);

            ImGui::InsertNotification({ ImGuiToastType::Warning, 20000,
                                        "Streamline refuses newer plugins for this game, so it keeps its own "
                                        "instead of the ones in OptiScaler's streamline folder." });

            hasNewerPlugin = false;
        }

        // Newer DLSSG plugins give the swapchain more buffers than the game asked for and hide the extra ones behind
        // IDXGISwapChain::GetDesc, a hook older interposers don't have. With interposer 2.2.1 (Like a Dragon: Pirate
        // Yakuza in Hawaii) and the streamline folder's 2.14.16 plugins the game saw 6 buffers instead of 3, its
        // GetBuffer for the fourth failed and it crashed. Vulkan swapchains don't go through it.
        if (hasNewerPlugin && renderApi != sl::RenderAPI::eVulkan)
        {
            const auto interposerPath =
                hookedInterposerPath.empty() ? GetModulePath(hookedInterposerModule) : hookedInterposerPath;

            if (!InterposerHasHook(interposerPath, "IDXGISwapChain_GetDesc"))
            {
                const auto& slVersion = State::Instance().streamlineVersion;

                LOG_WARN("The game's Streamline {}.{}.{} has no swapchain GetDesc hook for the streamline folder's "
                         "plugins, the game keeps its own",
                         slVersion.major, slVersion.minor, slVersion.patch);

                ImGui::InsertNotification({ ImGuiToastType::Warning, 20000,
                                            "The game's Streamline is too old for the plugins in OptiScaler's "
                                            "streamline folder, the game keeps its own." });

                hasNewerPlugin = false;
            }
        }

        // Insert local path only if a newer plugin was found
        if (hasNewerPlugin)
        {
            LOG_DEBUG("Making the game use local streamline files");

            storage.insert(storage.begin(), localSlPathStr.c_str());
            localPref.pathsToPlugins = storage.data();
            localPref.numPathsToPlugins = (uint32_t) storage.size();

            if (!missingDlls.empty())
            {
                std::string toastMsg = "You are missing the following dlls from the streamline folder:\n";
                for (const auto& missingDll : missingDlls)
                {
                    toastMsg += "- " + missingDll + "\n";
                }

                ImGui::InsertNotification({ ImGuiToastType::Warning, 20000, toastMsg.c_str() });
            }
        }
    }

    // To prevent mixed up OTA situations; clear before the DLSS-G early return so both init paths honour DisableOTA
    // (optiscaler/OptiScaler #1180; after Syncher-source, wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass PR #141 /
    // a8a7a950, GPL-3.0).
    if (Config::Instance()->DisableOTA.value_or_default())
    {
        localPref.flags &= ~sl::PreferenceFlags::eAllowOTA;
        localPref.flags &= ~sl::PreferenceFlags::eLoadDownloadedPlugins;
    }

    if (State::Instance().activeFgInput == FGInput::DLSSG || State::Instance().activeFgOutput == FGOutput::DLSSG)
    {
        std::vector<sl::Feature> localFeaturesToLoad(pref.featuresToLoad, pref.featuresToLoad + pref.numFeaturesToLoad);
        std::erase(localFeaturesToLoad, sl::kFeatureDLSS_G);

        localPref.featuresToLoad = localFeaturesToLoad.data();
        localPref.numFeaturesToLoad = (uint32_t) localFeaturesToLoad.size();

        // return so that localFeaturesToLoad is valid
        return o_slInit(localPref, sdkVersion);
    }

    return o_slInit(localPref, sdkVersion);
}

sl::Result StreamlineHooks::hkslIsFeatureSupported(sl::Feature feature, const sl::AdapterInfo& adapterInfo)
{
    if (feature == sl::kFeatureDLSS_G)
        return sl::Result::eOk;

    return o_slIsFeatureSupported(feature, adapterInfo);
}

sl::Result StreamlineHooks::hkslIsFeatureLoaded(sl::Feature feature, bool& loaded)
{
    if (feature == sl::kFeatureDLSS_G)
    {
        loaded = true;
        return sl::Result::eOk;
    }

    return o_slIsFeatureLoaded(feature, loaded);
}

sl::Result StreamlineHooks::hkslGetFeatureRequirements(sl::Feature feature, sl::FeatureRequirements& requirements)
{
    if (feature == sl::kFeatureDLSS_G)
        return sl::Result::eOk;

    return o_slGetFeatureRequirements(feature, requirements);
}

sl::Result StreamlineHooks::hkslGetFeatureVersion(sl::Feature feature, sl::FeatureVersion& version)
{
    if (feature == sl::kFeatureDLSS_G)
    {
        version.versionSL = { State::Instance().streamlineVersion.major, State::Instance().streamlineVersion.minor,
                              State::Instance().streamlineVersion.patch };
        version.versionNGX = { 4, 2, 0 };

        return sl::Result::eOk;
    }

    return o_slGetFeatureVersion(feature, version);
}

// Games usually ask for the max before our FG swapchain exists, so the output can't tell us yet
static int OutputMaxInterpolationCount()
{
    auto& state = State::Instance();

    if (auto fg = state.CurrentFG(); fg != nullptr && fg->GetMaxInterpolationCount() > 1)
        return fg->GetMaxInterpolationCount();

    if (state.activeFgOutput == FGOutput::XeFG)
    {
        static int xefgMax = 0;
        static bool xefgQueried = false;

        // Current device is set with the swapchain, before it use the latest created one
        auto device = state.currentD3D12Device;
        if (device == nullptr)
            device = state.LastD3D12Device();

        // GetState can be called every frame, only try once
        if (!xefgQueried && device != nullptr)
        {
            xefgQueried = true;
            xefgMax = XeFG_Dx12::QueryMaxInterpolationCount(device);
        }

        if (xefgMax > 0)
            return xefgMax;
    }

    return 1;
}

// Reports Opti's FG output capabilities to the game when DLSSG is used as FG Input
static void FillDlssgInputState(sl::DLSSGState& state)
{
    auto fg = State::Instance().CurrentFG();

    if (fg != nullptr && fg->IsActive() && !fg->IsPaused())
        state.numFramesActuallyPresented = fg->GetInterpolatedFrameCount() + 1;
    else
        state.numFramesActuallyPresented = 1;

    if (state.structVersion >= sl::kStructVersion2)
        state.numFramesToGenerateMax = OutputMaxInterpolationCount();
}

static sl::Result dummy_slDLSSGGetState(const sl::ViewportHandle& viewport, sl::DLSSGState& state,
                                        const sl::DLSSGOptions* options)
{
    FillDlssgInputState(state);
    state.estimatedVRAMUsageInBytes = 300 * 1024 * 1024;

    if (state.structVersion >= sl::kStructVersion2)
        state.bIsVsyncSupportAvailable = sl::Boolean::eTrue;

    return sl::Result::eOk;
}

static sl::Result dummy_slDLSSGSetOptions(const sl::ViewportHandle& viewport, const sl::DLSSGOptions& options)
{
    auto& state = State::Instance();

    // Only reading v1 fields, safe for any struct version
    const bool enabled = options.mode != sl::DLSSGMode::eOff;
    const int count = std::max(static_cast<int>(options.numFramesToGenerate), 1);

    if (enabled != state.dlssgInputGameEnabled || count != state.dlssgInputGameInterpolationCount)
    {
        LOG_INFO("Game requested DLSSG mode: {}, numFramesToGenerate: {}", magic_enum::enum_name(options.mode),
                 options.numFramesToGenerate);

        if (enabled && !state.dlssgInputGameEnabled && Config::Instance()->FGFollowsGame())
            state.fgChanged = true;

        state.dlssgInputGameEnabled = enabled;
        state.dlssgInputGameInterpolationCount = count;
    }

    return sl::Result::eOk;
}

sl::Result StreamlineHooks::hkslGetFeatureFunction(sl::Feature feature, const char* functionName, void*& function)
{
    if (feature == sl::kFeatureDLSS_G)
    {
        if (strcmp(functionName, "slDLSSGSetOptions") == 0)
        {
            function = &dummy_slDLSSGSetOptions;

            return sl::Result::eOk;
        }

        if (strcmp(functionName, "slDLSSGGetState") == 0)
        {
            function = &dummy_slDLSSGGetState;

            return sl::Result::eOk;
        }
    }

    return o_slGetFeatureFunction(feature, functionName, function);
}

sl::Result StreamlineHooks::hkslSetFeatureLoaded(sl::Feature feature, bool loaded)
{
    if (feature == sl::kFeatureDLSS_G)
    {
        return sl::Result::eOk;
    }

    return o_slSetFeatureLoaded(feature, loaded);
}

// Which buffers the game tags, recorded only while NR is on (DlssNr_SlTagInventory.h). On D3D12 the resource's own
// description gives the size and format, which Streamline does not require the game to fill in.
static void NoteTagInventory(const sl::ResourceTag* tags, uint32_t count, uint32_t via, sl::RenderAPI api)
{
    auto& inventory = DlssNr::SlTagInventory::Instance();
    if (!inventory.Armed())
        return;
    DlssNr::SlTagInventory::NoteTags(
        inventory, tags, count, via,
        [api](const sl::Resource& resource, DlssNr::SlTagInventory::Shape& shape)
        {
            // Only the two resource types whose native pointer is an ID3D12Resource.
            if (api != sl::RenderAPI::eD3D12 ||
                (resource.type != sl::ResourceType::eTex2d && resource.type != sl::ResourceType::eBuffer))
                return;
            const auto desc = static_cast<ID3D12Resource*>(resource.native)->GetDesc();
            if (desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER)
            {
                // A buffer's width is bytes, not pixels: said as a buffer, with no image size.
                shape = {};
                shape.buffer = true;
                return;
            }
            shape.width = desc.Width > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<uint32_t>(desc.Width);
            shape.height = desc.Height;
            shape.format = static_cast<uint32_t>(desc.Format);
        });
}

sl::Result StreamlineHooks::hkslSetTagNoteOnly(const sl::ViewportHandle& viewport, const sl::ResourceTag* tags,
                                               uint32_t numTags, sl::CommandBuffer* cmdBuffer)
{
    if (DlssNr::SlPresent::Enabled())
    {
        DlssNr::SlPresent::Tags(0, static_cast<uint32_t>(viewport), tags, numTags, cmdBuffer, false,
                                renderApi == sl::RenderAPI::eD3D12);
    }

    DlssNr::SlNativeNr::OnTags(tags, numTags);
    NoteTagInventory(tags, numTags, DlssNr::SlTagInventory::kViaSetTag, renderApi);
    return o_slSetTag(viewport, tags, numTags, cmdBuffer);
}

sl::Result StreamlineHooks::hkslSetTagForFrameNoteOnly(const sl::FrameToken& frame, const sl::ViewportHandle& viewport,
                                                       const sl::ResourceTag* resources, uint32_t numResources,
                                                       sl::CommandBuffer* cmdBuffer)
{
    if (DlssNr::SlPresent::Enabled())
    {
        const void* volatile nrFrame = &frame;
        DlssNr::SlPresent::Tags(nrFrame ? static_cast<uint32_t>(frame) : 0, static_cast<uint32_t>(viewport), resources,
                                numResources, cmdBuffer, nrFrame != nullptr, renderApi == sl::RenderAPI::eD3D12);
    }

    DlssNr::SlNativeNr::OnTags(resources, numResources);
    NoteTagInventory(resources, numResources, DlssNr::SlTagInventory::kViaSetTagForFrame, renderApi);
    return o_slSetTagForFrame(frame, viewport, resources, numResources, cmdBuffer);
}

// The reprojection swapchain hands the game the real backbuffers. Streamline keeps a reference to a tagged backbuffer
// until the tag is replaced, and ResizeBuffers fails while anything holds one. DLSSG doesn't run when the frames are
// reprojected, so nothing in Streamline needs that tag
static const sl::ResourceTag* WithoutBackbufferTag(const sl::ResourceTag* tags, uint32_t& numTags,
                                                   std::vector<sl::ResourceTag>& kept)
{
    if (State::Instance().activeFgInput != FGInput::DLSSG || State::Instance().activeFgOutput != FGOutput::Reprojection)
        return tags;

    for (uint32_t i = 0; i < numTags; i++)
    {
        if (tags[i].type != sl::kBufferTypeBackbuffer)
            kept.push_back(tags[i]);
    }

    if (kept.size() == numTags)
        return tags;

    numTags = static_cast<uint32_t>(kept.size());
    return kept.data();
}

// The FG overlap copies the game's images for the evaluates of the game's own Streamline and has to know their states.
// OptiScaler's Streamline gets its tags from DLSSG_Dx12, which reports them itself
static void ReportTags(const sl::ResourceTag* tags, uint32_t numTags)
{
    if (State::Instance().activeFgInput != FGInput::NvngxFG)
        return;

    for (uint32_t i = 0; i < numTags; i++)
        FGOverlapStreamlineHost_Dx12::ReportTag(tags[i]);
}

sl::Result StreamlineHooks::hkslSetTag(const sl::ViewportHandle& viewport, const sl::ResourceTag* tags,
                                       uint32_t numTags, sl::CommandBuffer* cmdBuffer)
{
    if (DlssNr::SlPresent::Enabled())
    {
        DlssNr::SlPresent::Tags(0, static_cast<uint32_t>(viewport), tags, numTags, cmdBuffer, false,
                                renderApi == sl::RenderAPI::eD3D12);
    }

    // The game's own NR's uplift buffers, recorded only (DlssNr_SlNativeNr.h).
    DlssNr::SlNativeNr::OnTags(tags, numTags);
    NoteTagInventory(tags, numTags, DlssNr::SlTagInventory::kViaSetTag, renderApi);

    if (renderApi == sl::RenderAPI::eD3D11)
    {
        LOG_ERROR("hkslSetTag doesn't support DX11");
        return o_slSetTag(viewport, tags, numTags, cmdBuffer);
    }

    if (renderApi == sl::RenderAPI::eCount)
        LOG_WARN("Incomplete Streamline hooks");

    if (tags == nullptr)
    {
        LOG_WARN("Game trying to remove a tag");
        return o_slSetTag(viewport, tags, numTags, cmdBuffer);
    }

    if (State::Instance().activeFgInput == FGInput::DLSSG &&
        State::Instance().gameQuirks[GameQuirk::IgnoreTagsWithoutHudlessForFG])
    {
        bool hasDepth = false;
        bool hasMVs = false;
        bool hasHudless = false;

        for (uint32_t i = 0; i < numTags; i++)
        {
            if (tags[i].resource == nullptr || tags[i].resource->native == nullptr)
                continue;

            if (tags[i].type == sl::kBufferTypeDepth)
                hasDepth = true;

            if (tags[i].type == sl::kBufferTypeMotionVectors)
                hasMVs = true;

            if (tags[i].type == sl::kBufferTypeHUDLessColor)
                hasHudless = true;
        }

        // Try to skip a DLSS call
        if (hasDepth && hasMVs && !hasHudless)
        {
            LOG_DEBUG("Skipping the FG tagging of potential DLSS resources");
            return o_slSetTag(viewport, tags, numTags, cmdBuffer);
        }
    }

    for (uint32_t i = 0; i < numTags; i++)
    {
        const auto typeEnum = (BufferType) tags[i].type;

        if (State::Instance().activeFgInput == FGInput::DLSSG)
            State::Instance().slFGInputs.reportTagState(tags[i]);

        if (tags[i].resource == nullptr || tags[i].resource->native == nullptr)
        {
            LOG_TRACE("Resource of type: {} is null, continuing", magic_enum::enum_name(typeEnum));
            continue;
        }

        // Cyberpunk hudless state fix for RDNA 2
        if (State::Instance().gameQuirks & GameQuirk::CyberpunkHudlessState && renderApi != sl::RenderAPI::eVulkan &&
            tags[i].resource->state ==
                (D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE) &&
            tags[i].type == sl::kBufferTypeHUDLessColor)
        {
            tags[i].resource->state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            LOG_TRACE("Changing hudless resource state");
        }

        if (State::Instance().activeFgInput == FGInput::DLSSG &&
            (tags[i].type == sl::kBufferTypeHUDLessColor || tags[i].type == sl::kBufferTypeDepth ||
             tags[i].type == sl::kBufferTypeHiResDepth || tags[i].type == sl::kBufferTypeLinearDepth ||
             tags[i].type == sl::kBufferTypeMotionVectors || tags[i].type == sl::kBufferTypeUIColorAndAlpha ||
             tags[i].type == sl::kBufferTypeBidirectionalDistortionField))
        {
            State::Instance().slFGInputs.reportResource(tags[i], cmdBuffer, 0);
        }
        else if (State::Instance().activeFgInput == FGInput::NvngxFG)
        {
            LOG_TRACE("Tagging resource of type: {}", magic_enum::enum_name(typeEnum));
        }
    }

    std::vector<sl::ResourceTag> kept;
    tags = WithoutBackbufferTag(tags, numTags, kept);

    if (numTags == 0)
        return sl::Result::eOk;

    ReportTags(tags, numTags);

    auto result = o_slSetTag(viewport, tags, numTags, cmdBuffer);
    return result;
}

sl::Result StreamlineHooks::hkslSetTagForFrame(const sl::FrameToken& frame, const sl::ViewportHandle& viewport,
                                               const sl::ResourceTag* resources, uint32_t numResources,
                                               sl::CommandBuffer* cmdBuffer)
{
    if (DlssNr::SlPresent::Enabled())
    {
        const void* volatile nrFrame = &frame;
        DlssNr::SlPresent::Tags(nrFrame ? static_cast<uint32_t>(frame) : 0, static_cast<uint32_t>(viewport), resources,
                                numResources, cmdBuffer, nrFrame != nullptr, renderApi == sl::RenderAPI::eD3D12);
    }

    // The game's own NR's uplift buffers, recorded only (DlssNr_SlNativeNr.h).
    DlssNr::SlNativeNr::OnTags(resources, numResources);
    NoteTagInventory(resources, numResources, DlssNr::SlTagInventory::kViaSetTagForFrame, renderApi);

    if (renderApi == sl::RenderAPI::eD3D11)
    {
        LOG_ERROR("hkslSetTagForFrame doesn't support DX11");
        return o_slSetTagForFrame(frame, viewport, resources, numResources, cmdBuffer);
    }

    if (renderApi == sl::RenderAPI::eCount)
        LOG_WARN("Incomplete Streamline hooks");

    if (resources == nullptr)
    {
        LOG_WARN("Game trying to remove a tag");
        return o_slSetTagForFrame(frame, viewport, resources, numResources, cmdBuffer);
    }

    LOG_DEBUG("frameIndex: {}", static_cast<uint32_t>(frame));

    if (State::Instance().activeFgInput == FGInput::DLSSG &&
        State::Instance().gameQuirks[GameQuirk::IgnoreTagsWithoutHudlessForFG])
    {
        bool hasDepth = false;
        bool hasMVs = false;
        bool hasHudless = false;

        for (uint32_t i = 0; i < numResources; i++)
        {
            if (resources[i].resource == nullptr || resources[i].resource->native == nullptr)
                continue;

            if (resources[i].type == sl::kBufferTypeDepth)
                hasDepth = true;

            if (resources[i].type == sl::kBufferTypeMotionVectors)
                hasMVs = true;

            if (resources[i].type == sl::kBufferTypeHUDLessColor)
                hasHudless = true;
        }

        // Try to skip a DLSS call
        if (hasDepth && hasMVs && !hasHudless)
        {
            LOG_DEBUG("Skipping the FG tagging of potential DLSS resources");
            return o_slSetTagForFrame(frame, viewport, resources, numResources, cmdBuffer);
        }
    }

    for (uint32_t i = 0; i < numResources; i++)
    {
        const auto typeEnum = (BufferType) resources[i].type;

        if (State::Instance().activeFgInput == FGInput::DLSSG)
            State::Instance().slFGInputs.reportTagState(resources[i]);

        if (resources[i].resource == nullptr || resources[i].resource->native == nullptr)
        {
            LOG_TRACE("Resource of type: {} is null, continuing", magic_enum::enum_name(typeEnum));
            continue;
        }

        if (State::Instance().activeFgInput == FGInput::DLSSG &&
            (resources[i].type == sl::kBufferTypeHUDLessColor || resources[i].type == sl::kBufferTypeDepth ||
             resources[i].type == sl::kBufferTypeHiResDepth || resources[i].type == sl::kBufferTypeLinearDepth ||
             resources[i].type == sl::kBufferTypeMotionVectors || resources[i].type == sl::kBufferTypeUIColorAndAlpha ||
             resources[i].type == sl::kBufferTypeBidirectionalDistortionField))
        {
            State::Instance().slFGInputs.reportResource(resources[i], cmdBuffer, (uint32_t) frame);
        }
        else if (State::Instance().activeFgInput == FGInput::NvngxFG)
        {
            LOG_TRACE("Tagging resource of type: {}", magic_enum::enum_name(typeEnum));
        }
    }

    std::vector<sl::ResourceTag> kept;
    resources = WithoutBackbufferTag(resources, numResources, kept);

    if (numResources == 0)
        return sl::Result::eOk;

    ReportTags(resources, numResources);

    auto result = o_slSetTagForFrame(frame, viewport, resources, numResources, cmdBuffer);
    return result;
}

sl::Result StreamlineHooks::hkslEvaluateFeature(sl::Feature feature, const sl::FrameToken& frame,
                                                const sl::BaseStructure** inputs, uint32_t numInputs,
                                                sl::CommandBuffer* cmdBuffer)
{
    LOG_DEBUG("frameIndex: {}", static_cast<uint32_t>(frame));

    // D3D11 resources aren't supported, same as the tag hooks
    if (State::Instance().activeFgInput == FGInput::DLSSG && numInputs > 0 && inputs != nullptr &&
        renderApi != sl::RenderAPI::eD3D11)
    {
        for (uint32_t i = 0; i < numInputs; i++)
        {
            if (inputs[i] == nullptr)
                continue;

            if (inputs[i]->structType == sl::ResourceTag::s_structType)
            {
                auto tag = (const sl::ResourceTag*) inputs[i];

                if (tag->type == sl::kBufferTypeHUDLessColor || tag->type == sl::kBufferTypeDepth ||
                    tag->type == sl::kBufferTypeHiResDepth || tag->type == sl::kBufferTypeLinearDepth ||
                    tag->type == sl::kBufferTypeMotionVectors || tag->type == sl::kBufferTypeUIColorAndAlpha ||
                    tag->type == sl::kBufferTypeBidirectionalDistortionField)
                {
                    State::Instance().slFGInputs.reportResource(*tag, cmdBuffer, (uint32_t) frame);
                }
            }
        }
    }

    // Tags passed as the evaluate's own inputs, recorded only while NR is on (DlssNr_SlTagInventory.h).
    if (inputs != nullptr && DlssNr::SlTagInventory::Instance().Armed())
    {
        for (uint32_t i = 0; i < numInputs; i++)
        {
            if (inputs[i] != nullptr && inputs[i]->structType == sl::ResourceTag::s_structType)
                NoteTagInventory((const sl::ResourceTag*) inputs[i], 1, DlssNr::SlTagInventory::kViaEvaluate,
                                 renderApi);
        }
    }

    // The game's own Neural Rendering (DlssNr_SlNativeNr.h): its local uplift tags before the call, and whether
    // Streamline accepted the evaluate after it. Atomics only; NR's routes decide, with NR on.
    if (feature == DlssNr::SlNativeNr::kFeatureDlssNr && inputs != nullptr)
    {
        for (uint32_t i = 0; i < numInputs; i++)
        {
            if (inputs[i] != nullptr && inputs[i]->structType == sl::ResourceTag::s_structType)
                DlssNr::SlNativeNr::OnTags((const sl::ResourceTag*) inputs[i], 1);
        }
    }

    auto result = o_slEvaluateFeature(feature, frame, inputs, numInputs, cmdBuffer);
    DlssNr::SlNativeNr::OnEvaluate(feature, result == sl::Result::eOk);
    return result;
}

sl::Result StreamlineHooks::hkslAllocateResources(sl::CommandBuffer* cmdBuffer, sl::Feature feature,
                                                  const sl::ViewportHandle& viewport)
{
    if (feature == sl::kFeatureDLSS_G)
        return sl::Result::eOk;

    return o_slAllocateResources(cmdBuffer, feature, viewport);
}

sl::Result StreamlineHooks::hkslFreeResources(sl::Feature feature, const sl::ViewportHandle& viewport)
{
    if (feature == sl::kFeatureDLSS_G)
        return sl::Result::eOk;

    return o_slFreeResources(feature, viewport);
}

sl::Result StreamlineHooks::hkslGetNativeInterface(void* proxyInterface, void** baseInterface)
{
    LOG_FUNC();
    auto result = o_slGetNativeInterface(proxyInterface, baseInterface);
    return result;
}

sl::Result StreamlineHooks::hkslSetD3DDevice(void* d3dDevice)
{
    LOG_FUNC();
    auto result = o_slSetD3DDevice(d3dDevice);
    return result;
}

bool StreamlineHooks::nvngxUpgrade()
{
    if (State::Instance().activeFgInput != FGInput::NvngxFG)
        return false;

    const auto& option = Config::Instance()->NvngxFGUpgradeSwapchain;
    if (option.has_value())
        return option.value();

    return static_cast<bool>(State::Instance().gameQuirks & GameQuirk::NvngxSwapchainUpgrade);
}

// Nothing calls the detour, Detours just needs one. What matters is the trampoline it leaves in o_slUpgradeInterface,
// it goes around the hooks that other plugins put on slUpgradeInterface after Opti
static decltype(&slUpgradeInterface) o_slUpgradeInterface = nullptr;
static std::mutex slUpgradeMutex;

static sl::Result hkslUpgradeInterface(void** baseInterface) { return o_slUpgradeInterface(baseInterface); }

IDXGIFactory2* StreamlineHooks::upgradeFactory(IDXGIFactory* factory)
{
    if (factory == nullptr)
        return nullptr;

    // The reference is moved into the proxy and replaced in place, so give it one of its own
    factory->AddRef();
    void* object = factory;
    sl::Result result {};
    {
        std::scoped_lock lock(slUpgradeMutex);
        if (o_slUpgradeInterface == nullptr)
        {
            factory->Release();
            return nullptr;
        }

        result = o_slUpgradeInterface(&object);
    }

    if (result != sl::Result::eOk || object == nullptr || object == factory)
    {
        LOG_WARN("Nvngx FG: slUpgradeInterface on the factory: {}", magic_enum::enum_name(result));
        factory->Release();
        return nullptr;
    }

    IDXGIFactory2* proxy = nullptr;
    const auto hr = static_cast<IUnknown*>(object)->QueryInterface(IID_PPV_ARGS(&proxy));
    static_cast<IUnknown*>(object)->Release();

    return SUCCEEDED(hr) ? proxy : nullptr;
}

void StreamlineHooks::streamlineLogCallback_sl1(sl1::LogType type, const char* msg)
{
    if (msg == nullptr)
        return;

    char* trimmed_msg = trimStreamlineLog(msg);

    if (trimmed_msg != nullptr)
    {
        DlssNr::VkPresentHost::NoteStreamline(type == sl1::LogType::eLogTypeInfo   ? 0
                                              : type == sl1::LogType::eLogTypeWarn ? 1
                                                                                   : 2,
                                              trimmed_msg);
        const auto decision = streamlineRepeats.Observe(trimmed_msg, StreamlineLogRepeat::Clock::now());
        const std::string repeats = StreamlineRepeatSuffix(decision);

        if (decision.write)
        {
            switch (type)
            {
            case sl1::LogType::eLogTypeWarn:
                LOG_WARN("{}{}", trimmed_msg, repeats);
                break;
            case sl1::LogType::eLogTypeInfo:
                LOG_INFO("{}{}", trimmed_msg, repeats);
                break;
            case sl1::LogType::eLogTypeError:
                LOG_ERROR("{}{}", trimmed_msg, repeats);
                break;
            case sl1::LogType::eLogTypeCount:
                LOG_ERROR("{}{}", trimmed_msg, repeats);
                break;
            }
        }

        free(trimmed_msg);
    }

    if (o_logCallback_sl1)
        o_logCallback_sl1(type, msg);
}

bool StreamlineHooks::hkslInit_sl1(const sl1::Preferences& pref, int applicationId)
{
    LOG_FUNC();

    sl1::Preferences localPref = pref;

    if (localPref.logMessageCallback != &streamlineLogCallback_sl1)
        o_logCallback_sl1 = localPref.logMessageCallback;
    localPref.logLevel = sl1::LogLevel::eLogLevelCount;
    localPref.logMessageCallback = &streamlineLogCallback_sl1;
    return o_slInit_sl1(localPref, applicationId);
}

bool StreamlineHooks::hkslSetTag_sl1(const sl1::Resource* resource, sl1::BufferType tag, uint32_t id,
                                     const sl1::Extent* extent)
{
    if (IsSL1AndFGActive())
        State::Instance().s_sl1FGInputs.setTag(resource, tag, id, extent);

    return o_slSetTag_sl1(resource, tag, id, extent);
}

bool StreamlineHooks::hkslSetConstants_sl1(const sl1::Constants& values, uint32_t frameIndex, uint32_t id)
{
    std::scoped_lock lock(setConstantsMutex);

    LOG_TRACE("SL1 slSetConstants frameIndex: {}, id: {}", frameIndex, id);

    DlssNr::PresentReset::Instance().Observe(Config::Instance()->DlssNrEnabled.value_or_default(),
                                             values.reset == sl1::Boolean::eTrue);
    if (IsSL1AndFGActive())
        State::Instance().s_sl1FGInputs.setConstants(values, frameIndex, id);

    return o_slSetConstants_interposer_sl1(values, frameIndex, id);
}

bool StreamlineHooks::hkslEvaluateFeature_sl1(sl1::CommandBuffer* cmdBuffer, sl1::Feature feature, uint32_t frameIndex,
                                              uint32_t id)
{
    LOG_TRACE("SL1 slEvaluateFeature feature: {}, frameIndex: {}, id: {}", magic_enum::enum_name(feature), frameIndex,
              id);

    if (IsSL1AndFGActive() && feature == sl1::Feature::eFeatureReflex)
    {
        const auto marker = (sl1::ReflexMarker) id;

        if (marker == sl1::ReflexMarker::eReflexMarkerRenderSubmitStart)
        {
            State::Instance().s_sl1FGInputs.evaluateState();
            State::Instance().s_sl1FGInputs.evaluateFeature(cmdBuffer, feature, frameIndex, id);
        }
        else if (marker == sl1::ReflexMarker::eReflexMarkerPresentStart)
        {
            State::Instance().s_sl1FGInputs.markPresent(frameIndex);
        }
    }

    return o_slEvaluateFeature_sl1(cmdBuffer, feature, frameIndex, id);
}

// Always re-read from params: the caps struct belongs to the sl.common copy Streamline currently uses,
// which can change (game plugins vs OTA plugins), so a cached pointer can go stale.
void StreamlineHooks::hookSystemCaps(sl::param::IParameters* params)
{
    if (params == nullptr)
        return;

    if (State::Instance().streamlineVersion.major > 1)
    {
        SystemCaps* caps = nullptr;
        sl::param::getPointerParam(params, sl::param::common::kSystemCaps, &caps);

        if (caps != nullptr && !IsWritableMemory(caps, sizeof(SystemCaps)))
        {
            LOG_WARN("SystemCaps pointer {:X} is not valid memory, skipping arch spoofing", (size_t) caps);
            caps = nullptr;
        }

        systemCaps = caps;
    }
    else if (State::Instance().streamlineVersion.major == 1)
    {
        // This should be Streamline 1.5 as previous versions don't even have slOnPluginLoad
        LOG_TRACE("Attempting to get system caps for Streamline v1, this could fail depending on the exact version");

        SystemCapsSl15* caps = nullptr;
        sl::param::getPointerParam(params, sl::param::common::kSystemCaps, &caps);

        if (caps != nullptr && !IsWritableMemory(caps, sizeof(SystemCapsSl15)))
        {
            LOG_WARN("SystemCaps (SL1) pointer {:X} is not valid memory, skipping arch spoofing", (size_t) caps);
            caps = nullptr;
        }

        systemCapsSl15 = caps;
    }
}

uint32_t StreamlineHooks::getSystemCapsArch(SystemCaps* altSystemCaps)
{
    uint32_t highestArch = 0;

    auto primaryGpu = IdentifyGpu::getPrimaryGpu();
    if (!fakenvapi::isUsingAsMainNvapi() && primaryGpu.vendorId == VendorId::Nvidia)
    {
        if (State::Instance().streamlineVersion.major > 1)
        {
            auto caps = altSystemCaps != nullptr ? altSystemCaps : systemCaps;
            if (caps && IsWritableMemory(caps, sizeof(SystemCaps)))
            {
                for (auto& adapter : caps->adapters)
                {
                    if (adapter.architecture > highestArch)
                        highestArch = adapter.architecture;
                }
            }
        }
        else if (State::Instance().streamlineVersion.major == 1)
        {
            if (systemCapsSl15 && IsWritableMemory(systemCapsSl15, sizeof(SystemCapsSl15)))
            {
                const auto count = (std::min) (systemCapsSl15->gpuCount, kMaxNumSupportedGPUs);
                for (uint32_t i = 0; i < count; i++)
                {
                    if (systemCapsSl15->architecture[i] > highestArch)
                        highestArch = systemCapsSl15->architecture[i];
                }
            }
        }
    }

    // By default spoof Pascal, gets Reflex but not DLSSD
    // Could be problematic if not using fakenvapi but nvapi might not be initialized yet
    if (highestArch == 0)
        highestArch = NV_GPU_ARCHITECTURE_GP100;

    return highestArch;
}

void StreamlineHooks::setArch(uint32_t arch, SystemCaps* altSystemCaps)
{
    auto primaryGpu = IdentifyGpu::getPrimaryGpu();

    // altSystemCaps has to be sl2+
    if (State::Instance().streamlineVersion.major > 1 || altSystemCaps)
    {
        // Assumes that altCaps are always for SL2+
        auto caps = altSystemCaps != nullptr ? altSystemCaps : systemCaps;
        if (caps && !IsWritableMemory(caps, sizeof(SystemCaps)))
        {
            LOG_WARN("SystemCaps at {:X} is no longer valid, not writing arch", (size_t) caps);

            if (caps == systemCaps)
                systemCaps = nullptr;

            caps = nullptr;
        }

        if (caps)
        {
            const auto count = (std::min) (caps->gpuCount, kMaxNumSupportedGPUs);
            for (uint32_t i = 0; i < count; i++)
            {
                caps->adapters[i].architecture = arch;
                caps->adapters[i].vendor = VendorId::Nvidia;
            }

            if (fakenvapi::isUsingAsMainNvapi() || primaryGpu.vendorId != VendorId::Nvidia)
                caps->driverVersionMajor = 999;

            caps->hwsSupported = true;
        }
    }
    else if (State::Instance().streamlineVersion.major == 1)
    {
        if (systemCapsSl15 && !IsWritableMemory(systemCapsSl15, sizeof(SystemCapsSl15)))
        {
            LOG_WARN("SystemCaps (SL1) at {:X} is no longer valid, not writing arch", (size_t) systemCapsSl15);
            systemCapsSl15 = nullptr;
        }

        if (systemCapsSl15)
        {
            const auto count = (std::min) (systemCapsSl15->gpuCount, kMaxNumSupportedGPUs);
            for (uint32_t i = 0; i < count; i++)
                systemCapsSl15->architecture[i] = arch;

            if (fakenvapi::isUsingAsMainNvapi() || primaryGpu.vendorId != VendorId::Nvidia)
                systemCapsSl15->driverVersionMajor = 999;

            systemCapsSl15->hwSchedulingEnabled = true;
        }
    }
}

// Spoof arch based on feature and current arch
void StreamlineHooks::spoofArch(uint32_t currentArch, sl::Feature feature, SystemCaps* altSystemCaps)
{
    constexpr uint32_t maxArch = 0xFFFFFFFF;

    // Don't change arch for DLSS/DLSSD with turing and above
    if (feature == sl::kFeatureDLSS)
    {
        if (currentArch < NV_GPU_ARCHITECTURE_TU100)
            return setArch(maxArch, altSystemCaps);
    }

    // Only spoof DLSSD for a custom one or a regular upscaler, NVIDIA's needs turing and above
    else if (feature == sl::kFeatureDLSS_RR)
    {
        if (!Nvngx_RR::OfferedAny())
            return;

        if (currentArch < NV_GPU_ARCHITECTURE_TU100)
            return setArch(maxArch, altSystemCaps);
    }

    // Don't change arch for DLSSG with ada and above
    else if (feature == sl::kFeatureDLSS_G)
    {
        if (State::Instance().activeFgNvngx != FGNvngxReplacement::None)
        {
            if (!Nvngx_FG::isDx12Available() && !Nvngx_FG::isVulkanAvailable())
                return setArch(0, altSystemCaps);
        }

        if (currentArch < NV_GPU_ARCHITECTURE_AD100)
            return setArch(maxArch, altSystemCaps);
    }

    else if (feature == sl::kFeatureReflex || feature == sl::kFeaturePCL)
    {
        if (fakenvapi::isUsingAsMainNvapi())
            return setArch(maxArch, altSystemCaps);
    }
}

// On Vulkan Streamline asks NGX about a feature with the VkPhysicalDevice that has the id DXGI gave it. It finds none
// when only DXGI is spoofed, sl.dlss_d is unsupported then. Returns the previous ids, empty when nothing changed
std::vector<uint32_t> StreamlineHooks::useRealDeviceIds()
{
    // Both APIs give the spoofed id
    if (Config::Instance()->VulkanSpoofing.value_or_default())
        return {};

    if (State::Instance().streamlineVersion.major < 2 || systemCaps == nullptr ||
        !IsWritableMemory(systemCaps, sizeof(SystemCaps)))
    {
        return {};
    }

    const auto gpus = IdentifyGpu::getAllGpus();
    const auto count = (std::min) (systemCaps->gpuCount, kMaxNumSupportedGPUs);
    std::vector<uint32_t> deviceIds;

    for (uint32_t i = 0; i < count; i++)
    {
        auto& adapter = systemCaps->adapters[i];
        deviceIds.push_back(adapter.deviceId);

        for (const auto& gpu : gpus)
        {
            if (!IsEqualLUID(gpu.luid, adapter.id) || gpu.deviceId == adapter.deviceId)
                continue;

            LOG_DEBUG("Adapter {}: {:X} -> {:X}", i, adapter.deviceId, gpu.deviceId);
            adapter.deviceId = gpu.deviceId;
            break;
        }
    }

    return deviceIds;
}

void StreamlineHooks::restoreDeviceIds(const std::vector<uint32_t>& deviceIds)
{
    if (deviceIds.empty() || systemCaps == nullptr || !IsWritableMemory(systemCaps, sizeof(SystemCaps)))
        return;

    for (size_t i = 0; i < deviceIds.size(); i++)
        systemCaps->adapters[i].deviceId = deviceIds[i];
}

bool StreamlineHooks::hkdlss_slOnPluginLoad(sl::param::IParameters* params, const char* loaderJSON,
                                            const char** pluginJSON)
{
    LOG_FUNC();

    // TODO: do it better than "static" and hoping for the best
    static std::string config;

    uint32_t currentArch = 0;
    if (Config::Instance()->StreamlineSpoofing.value_or_default())
    {
        hookSystemCaps(params);
        currentArch = getSystemCapsArch();
        spoofArch(currentArch, sl::kFeatureDLSS);
    }

    auto result = o_dlss_slOnPluginLoad != nullptr && o_dlss_slOnPluginLoad(params, loaderJSON, pluginJSON);

    if (Config::Instance()->StreamlineSpoofing.value_or_default())
        setArch(currentArch);

    if (!HasPluginJson(result, pluginJSON))
        return result;

    nlohmann::json configJson = nlohmann::json::parse(*pluginJSON, nullptr, false);
    if (configJson.is_discarded())
    {
        LOG_ERROR("Failed to parse plugin JSON");
        return result;
    }

    auto primaryGpu = IdentifyGpu::getPrimaryGpu();
    if (primaryGpu.vendorId != VendorId::Nvidia || !primaryGpu.dlssCapable)
    {
        if (configJson.contains("/external/vk/instance/extensions"_json_pointer))
            configJson["external"]["vk"]["instance"]["extensions"].clear();

        if (configJson.contains("/external/vk/device/extensions"_json_pointer))
            configJson["external"]["vk"]["device"]["extensions"].clear();

        if (configJson.contains("/external/vk/device/1.2_features"_json_pointer))
            configJson["external"]["vk"]["device"]["1.2_features"].clear();

        if (configJson.contains("/external/vk/device/1.3_features"_json_pointer))
            configJson["external"]["vk"]["device"]["1.3_features"].clear();
    }

    PatchSL1PluginJson(configJson);

    config = configJson.dump();

    *pluginJSON = config.c_str();

    return result;
}

// Only hooked when Opti reports ray reconstruction, for a custom DLSSD or a regular upscaler
bool StreamlineHooks::hkdlssd_slOnPluginLoad(sl::param::IParameters* params, const char* loaderJSON,
                                             const char** pluginJSON)
{
    LOG_FUNC();

    // TODO: do it better than "static" and hoping for the best
    static std::string config;

    uint32_t currentArch = 0;
    std::vector<uint32_t> spoofedDeviceIds;
    if (Config::Instance()->StreamlineSpoofing.value_or_default())
    {
        hookSystemCaps(params);
        currentArch = getSystemCapsArch();
        spoofArch(currentArch, sl::kFeatureDLSS_RR);
        spoofedDeviceIds = useRealDeviceIds();
    }

    auto result = o_dlssd_slOnPluginLoad != nullptr && o_dlssd_slOnPluginLoad(params, loaderJSON, pluginJSON);

    if (Config::Instance()->StreamlineSpoofing.value_or_default())
    {
        setArch(currentArch);
        restoreDeviceIds(spoofedDeviceIds);
    }

    if (!HasPluginJson(result, pluginJSON))
        return result;

    nlohmann::json configJson = nlohmann::json::parse(*pluginJSON, nullptr, false);
    if (configJson.is_discarded())
    {
        LOG_ERROR("Failed to parse plugin JSON");
        return result;
    }

    auto primaryGpu = IdentifyGpu::getPrimaryGpu();
    if (primaryGpu.vendorId != VendorId::Nvidia || !primaryGpu.dlssCapable)
    {
        if (configJson.contains("/external/vk/instance/extensions"_json_pointer))
            configJson["external"]["vk"]["instance"]["extensions"].clear();

        if (configJson.contains("/external/vk/device/extensions"_json_pointer))
            configJson["external"]["vk"]["device"]["extensions"].clear();

        if (configJson.contains("/external/vk/device/1.2_features"_json_pointer))
            configJson["external"]["vk"]["device"]["1.2_features"].clear();

        if (configJson.contains("/external/vk/device/1.3_features"_json_pointer))
            configJson["external"]["vk"]["device"]["1.3_features"].clear();
    }

    config = configJson.dump();

    *pluginJSON = config.c_str();

    return result;
}

sl::Result StreamlineHooks::hkslDLSSGetOptimalSettings(const sl::DLSSOptions& options,
                                                       sl::DLSSOptimalSettings& settings)
{
    if (o_slDLSSGetOptimalSettings == nullptr)
        return sl::Result::eErrorFeatureMissing;

    static bool modesBroken = false;

    auto localOptions = options;

    if (localOptions.mode == sl::DLSSMode::eOff)
        modesBroken = true;

    if (modesBroken)
    {
        if (localOptions.mode == sl::DLSSMode::eMaxPerformance)
            localOptions.mode = sl::DLSSMode::eUltraPerformance;
        else if (localOptions.mode == sl::DLSSMode::eBalanced)
            localOptions.mode = sl::DLSSMode::eMaxPerformance;
        else if (localOptions.mode == sl::DLSSMode::eMaxQuality)
            localOptions.mode = sl::DLSSMode::eBalanced;
        else if (localOptions.mode == sl::DLSSMode::eUltraQuality)
            localOptions.mode = sl::DLSSMode::eMaxQuality;
        else if (localOptions.mode == sl::DLSSMode::eUltraPerformance)
            localOptions.mode = sl::DLSSMode::eDLAA;
    }

    return o_slDLSSGetOptimalSettings(localOptions, settings);
}

bool StreamlineHooks::hkdlssg_slOnPluginLoad(sl::param::IParameters* params, const char* loaderJSON,
                                             const char** pluginJSON)
{
    LOG_FUNC();

    // OptiScaler's own Streamline is loading a plugin that is shared with the game (driver OTA override).
    // It gets the plugin's own answer, without the game specific SystemCaps and JSON changes below.
    if (StreamlineProxy::IsOwnCallOnCurrentThread())
    {
        LOG_DEBUG("Called during OptiScaler's Streamline init, skipping the game specific changes");
        return o_dlssg_slOnPluginLoad != nullptr && o_dlssg_slOnPluginLoad(params, loaderJSON, pluginJSON);
    }

    // TODO: do it better than "static" and hoping for the best
    static std::string config;

    bool shouldSpoofArch =
        Config::Instance()->StreamlineSpoofing.value_or_default() &&
        (State::Instance().activeFgInput == FGInput::NvngxFG || State::Instance().activeFgInput == FGInput::DLSSG);

    uint32_t currentArch = 0;
    if (shouldSpoofArch)
    {
        hookSystemCaps(params);
        currentArch = getSystemCapsArch();
        spoofArch(currentArch, sl::kFeatureDLSS_G);
    }

    // Game plugin only. Unlike setArch(), leave every other adapter, HAGS and the driver version alone.
    // Use this sl.common's caps, never a cached pointer from a previous plugin.
    uint32_t* admission = nullptr;
    if (!shouldSpoofArch && params && renderApi == sl::RenderAPI::eD3D12 &&
        State::Instance().streamlineVersion.major == 2 && MfgUnlock::BelowAdaEligible())
    {
        SystemCaps* caps = nullptr;
        sl::param::getPointerParam(params, sl::param::common::kSystemCaps, &caps);
        const auto gpu = IdentifyGpu::getPrimaryGpu();
        if (caps && IsWritableMemory(caps, sizeof(SystemCaps)) && caps->gpuCount <= kMaxNumSupportedGPUs)
        {
            for (uint32_t i = 0; i < caps->gpuCount; ++i)
            {
                auto& adapter = caps->adapters[i];
                if (adapter.vendor == VendorId::Nvidia && adapter.architecture == 0x170 &&
                    IsEqualLUID(adapter.id, gpu.luid) && MfgUnlock::AdmitBelowAda())
                {
                    admission = &adapter.architecture;
                    break;
                }
            }
        }
        if (!admission)
            LOG_WARN("MFG below Ada: no eligible sl.dlss_g admission; leaving adapter unchanged");
    }

    auto result = MfgAmpere::PluginLoad(
        admission,
        [&] { return o_dlssg_slOnPluginLoad != nullptr && o_dlssg_slOnPluginLoad(params, loaderJSON, pluginJSON); });
    if (admission && !HasPluginJson(result, pluginJSON))
        MfgUnlock::RefuseBelowAda("sl.dlss_g load", 0);

    if (shouldSpoofArch)
        setArch(currentArch);

    if (!HasPluginJson(result, pluginJSON))
        return result;

    nlohmann::json configJson = nlohmann::json::parse(*pluginJSON, nullptr, false);
    if (configJson.is_discarded())
    {
        LOG_ERROR("Failed to parse plugin JSON");
        return result;
    }

    // Kill the DLSSG streamline swapchain hooks: OptiScaler feeds or provides DLSS-G, or makes the frame generation
    // swapchain itself, which the game's hooks would wrap a second time (retoque/hooks/Streamline_OwnFgSwapchain.h)
    auto& fgState = State::Instance();
    const bool ownsFgSwapchain = StreamlineOwnFg::MakesFgSwapchainD3D12(renderApi == sl::RenderAPI::eVulkan,
                                                                        fgState.activeFgInput, fgState.activeFgOutput);
    if (fgState.activeFgInput == FGInput::DLSSG || fgState.activeFgOutput == FGOutput::DLSSG || ownsFgSwapchain)
    {
        if (StreamlineOwnFg::ReplacesGameDlssg(true, fgState.activeFgInput))
            fgState.gameDlssgReplacedByOwnFg.store(true, std::memory_order_relaxed);

        if (ownsFgSwapchain && fgState.activeFgInput != FGInput::DLSSG && fgState.activeFgOutput != FGOutput::DLSSG)
        {
            LOG_INFO("Game's DLSS-G swapchain hooks cleared: OptiScaler makes the frame generation swapchain (FG Input "
                     "{}, FG Output {})",
                     magic_enum::enum_name(fgState.activeFgInput), magic_enum::enum_name(fgState.activeFgOutput));
        }

        if (configJson.contains("/hooks"_json_pointer))
            configJson["hooks"].clear();

        if (configJson.contains("/exclusive_hooks"_json_pointer))
            configJson["exclusive_hooks"].clear();

        if (configJson.contains("/external/feature/tags"_json_pointer))
            configJson["external"]["feature"]["tags"].clear(); // We handle the DLSSG resources

        if (configJson.contains("/external/vk/device/queues/compute/count"_json_pointer))
            configJson["external"]["vk"]["device"]["queues"]["compute"]["count"] = 0;

        if (configJson.contains("/external/vk/device/queues/graphics/count"_json_pointer))
            configJson["external"]["vk"]["device"]["queues"]["graphics"]["count"] = 0;

        if (configJson.contains("/external/vk/device/1.2_features"_json_pointer))
            configJson["external"]["vk"]["device"]["1.2_features"].clear();

        if (configJson.contains("/external/vk/device/1.3_features"_json_pointer))
            configJson["external"]["vk"]["device"]["1.3_features"].clear();
    }

    // Apply the vsync/hws overrides whenever the DLSS-G plugin is driving frame
    // generation, whether as the FG *input* (native Streamline games) or as the FG
    // *output* (OptiFG/other input + DLSSG output, e.g. KCD2 which has no Streamline of
    // its own). With only the input check, the "output DLSSG" case kept the plugin's
    // default eVSyncOffRequired / eHardwareSchedulingRequired flags, which makes its
    // Silk/RSYNC pacer fight the game's vsync setting (low FPS with vsync on in menus,
    // and a ~60 Hz cap when vsync/tearing is enabled in the 3D scene).
    if (State::Instance().activeFgInput == FGInput::DLSSG || State::Instance().activeFgInput == FGInput::NvngxFG ||
        State::Instance().activeFgOutput == FGOutput::DLSSG)
    {
        if (configJson.contains("/vsync/supported"_json_pointer))
            configJson["vsync"]["supported"] = true; // disable eVSyncOffRequired

        if (configJson.contains("/external/hws/required"_json_pointer))
            configJson["external"]["hws"]["required"] = false; // disable eHardwareSchedulingRequired

        // if (configJson.contains("/external/vk/opticalflow/supported"_json_pointer))
        //     configJson["external"]["vk"]["opticalflow"]["supported"] = true;
    }

    auto primaryGpu = IdentifyGpu::getPrimaryGpu();
    if (primaryGpu.vendorId != VendorId::Nvidia || !primaryGpu.dlssCapable)
    {
        if (configJson.contains("/external/vk/instance/extensions"_json_pointer))
            configJson["external"]["vk"]["instance"]["extensions"].clear();

        if (configJson.contains("/external/vk/device/extensions"_json_pointer))
            configJson["external"]["vk"]["device"]["extensions"].clear();

        if (configJson.contains("/external/vk/device/1.2_features"_json_pointer))
            configJson["external"]["vk"]["device"]["1.2_features"].clear();

        if (configJson.contains("/external/vk/device/1.3_features"_json_pointer))
            configJson["external"]["vk"]["device"]["1.3_features"].clear();
    }

    PatchSL1PluginJson(configJson);

    config = configJson.dump();

    *pluginJSON = config.c_str();

    return result;
}

const char* StreamlineHooks::hkdlssg_slGetPluginJSONConfig_sl1()
{
    if (o_dlssg_slGetPluginJSONConfig_sl1 == nullptr)
        return nullptr;

    static std::string patchedConfig;

    const char* originalConfig = o_dlssg_slGetPluginJSONConfig_sl1();

    if (originalConfig == nullptr)
        return originalConfig;

    try
    {
        auto configJson = nlohmann::json::parse(originalConfig);

        LOG_DEBUG("SL1 DLSSG JSON before patch: {}", configJson.dump());

        PatchSL1PluginJson(configJson);
        // RemoveSL1DLSSGHookEntriesRecursive(configJson);

        patchedConfig = configJson.dump();

        LOG_DEBUG("SL1 DLSSG JSON after patch: {}", patchedConfig);

        return patchedConfig.c_str();
    }
    catch (const std::exception& e)
    {
        LOG_ERROR("Failed to patch SL1 DLSSG JSON config: {}", e.what());
        return originalConfig;
    }
}

bool StreamlineHooks::hklocal_dlssg_slOnPluginLoad(sl::param::IParameters* params, const char* loaderJSON,
                                                   const char** pluginJSON)
{
    LOG_FUNC();

    // TODO: do it better than "static" and hoping for the best
    static std::string config;

    bool shouldSpoofArch = Config::Instance()->StreamlineSpoofing.value_or_default();

    uint32_t currentArch = 0;
    SystemCaps* localSystemCaps = nullptr;
    if (shouldSpoofArch)
    {
        sl::param::getPointerParam(params, sl::param::common::kSystemCaps, &localSystemCaps);

        if (localSystemCaps && !IsWritableMemory(localSystemCaps, sizeof(SystemCaps)))
            localSystemCaps = nullptr;

        if (localSystemCaps)
        {
            currentArch = getSystemCapsArch(localSystemCaps);
            spoofArch(currentArch, sl::kFeatureDLSS_G, localSystemCaps);
        }
    }

    auto result =
        o_local_dlssg_slOnPluginLoad != nullptr && o_local_dlssg_slOnPluginLoad(params, loaderJSON, pluginJSON);

    if (shouldSpoofArch && localSystemCaps)
        setArch(currentArch, localSystemCaps);

    if (!HasPluginJson(result, pluginJSON))
        return result;

    nlohmann::json configJson = nlohmann::json::parse(*pluginJSON, nullptr, false);
    if (configJson.is_discarded())
    {
        LOG_ERROR("Failed to parse plugin JSON");
        return result;
    }

    if (configJson.contains("/external/hws/required"_json_pointer))
        configJson["external"]["hws"]["required"] = false; // disable eHardwareSchedulingRequired

    auto primaryGpu = IdentifyGpu::getPrimaryGpu();
    if (primaryGpu.vendorId != VendorId::Nvidia || !primaryGpu.dlssCapable)
    {
        if (configJson.contains("/external/vk/instance/extensions"_json_pointer))
            configJson["external"]["vk"]["instance"]["extensions"].clear();

        if (configJson.contains("/external/vk/device/extensions"_json_pointer))
            configJson["external"]["vk"]["device"]["extensions"].clear();

        if (configJson.contains("/external/vk/device/1.2_features"_json_pointer))
            configJson["external"]["vk"]["device"]["1.2_features"].clear();

        if (configJson.contains("/external/vk/device/1.3_features"_json_pointer))
            configJson["external"]["vk"]["device"]["1.3_features"].clear();
    }

    config = configJson.dump();

    *pluginJSON = config.c_str();

    return result;
}

sl::Result StreamlineHooks::hkslSetConstants(const sl::Constants& values, const sl::FrameToken& frame,
                                             const sl::ViewportHandle& viewport)
{
    // Every frame on the game's thread, outside of Streamline's present
    followDlssgProviderLimit();

    std::scoped_lock lock(setConstantsMutex);
    LOG_TRACE("called with frameIndex: {}, viewport: {}", (unsigned int) frame, (unsigned int) viewport);

    DlssNr::PresentReset::Instance().Observe(Config::Instance()->DlssNrEnabled.value_or_default(),
                                             values.reset == sl::Boolean::eTrue);
    if (State::Instance().activeFgInput == FGInput::NvngxFG || State::Instance().activeFgInput == FGInput::DLSSG)
        State::Instance().slFGInputs.setConstants(values, (uint32_t) frame);

    const void* volatile nrFrame = &frame;
    if (DlssNr::SlPresent::Enabled() && nrFrame && renderApi == sl::RenderAPI::eD3D12)
        DlssNr::SlPresent::Constants(values, static_cast<uint32_t>(frame), static_cast<uint32_t>(viewport));

    // Without an FG output nothing takes the frame's camera, the reprojection over the Nvngx FG providers finds it
    // again by its values when Streamline evaluates the frame. Published here it is there before the frames in front of
    // it are presented
    if (NvngxReprojection_Dx12::WantsRenderedCameras())
    {
        const float position[3] = { values.cameraPos.x, values.cameraPos.y, values.cameraPos.z };
        const float up[3] = { values.cameraUp.x, values.cameraUp.y, values.cameraUp.z };
        const float right[3] = { values.cameraRight.x, values.cameraRight.y, values.cameraRight.z };
        const float forward[3] = { values.cameraFwd.x, values.cameraFwd.y, values.cameraFwd.z };

        IFGFeature::PublishRenderedCamera(position, up, right, forward);
    }

    return o_slSetConstants(values, frame, viewport);
}

bool StreamlineHooks::hkcommon_slOnPluginLoad(sl::param::IParameters* params, const char* loaderJSON,
                                              const char** pluginJSON)
{
    LOG_FUNC();

    // TODO: do it better than "static" and hoping for the best
    static std::string config;

    auto result = o_common_slOnPluginLoad != nullptr && o_common_slOnPluginLoad(params, loaderJSON, pluginJSON);

    if (!HasPluginJson(result, pluginJSON))
    {
        LOG_DEBUG("Plugin load failed or returned no JSON, skipping patching");
        return result;
    }

    try
    {
        nlohmann::json configJson = nlohmann::json::parse(*pluginJSON);

        auto& slVersion = State::Instance().streamlineVersion;

        // Grab a version of the potentially updated sl.common
        // Opti assumes that all plugins will have this version
        configJson.at("version").at("major").get_to(slVersion.major);
        configJson.at("version").at("minor").get_to(slVersion.minor);
        configJson.at("version").at("build").get_to(slVersion.patch);

        // Completely disables Streamline hooks
        // if (true)
        //    configJson["hooks"].clear();
        //    configJson["exclusive_hooks"].clear();
        //}

        PatchSL1PluginJson(configJson);

        config = configJson.dump();
        *pluginJSON = config.c_str();
    }
    catch (const std::exception& e)
    {
        LOG_ERROR("Failed to patch sl.common JSON: {}", e.what());
    }

    return result;
}

// The game's own pushes reach the plugin through the two hooks below, which latch options that
// OptiScaler did not send. Anything caching its last-sent values has no other way to notice; see
// DLSSG_Dx12::Dispatch, which skips redundant proxy calls and would otherwise let the game's
// values stand while believing its own were still in force.
static std::atomic<unsigned int> g_dlssgOptionsGeneration { 0 };
static std::atomic<unsigned int> g_reflexOptionsGeneration { 0 };
static std::atomic<uint64_t> g_dlssgMfgGeneration { UINT64_MAX };
static std::atomic<decltype(&slDLSSGGetState)> g_dlssgMfgGetter { nullptr };

// Capabilities belong to the provider's current response, not its module address or the first read.
// A provider may be replaced or patched in place. Keep the user's preference separate from this cap.
static void UpdateDlssgMfgMax(uint32_t maximum, uint64_t generation, decltype(&slDLSSGGetState) getter)
{
    auto& state = State::Instance();
    if (state.streamlineVersion < feature_version { 2, 7, 1 } || maximum == 0 || maximum >= 6)
        return;

    // This is Streamline's own maximum. Nvngx_FG::limitToProvider is applied at each use, so a live provider
    // switch or an in-place MFG patch does not overwrite the user's preference with the current provider's cap.
    if (state.dlssgMfgMax != static_cast<int>(maximum))
    {
        state.dlssgMfgMax = static_cast<int>(maximum);
        LOG_TRACE("Streamline numFramesToGenerateMax: {}", maximum);
    }
    g_dlssgMfgGetter.store(getter, std::memory_order_release);
    g_dlssgMfgGeneration.store(generation, std::memory_order_release);
}

// The stable path reads only the generation token. Serialise and recheck the cold path so callers
// arriving together do not all probe the provider. Failed/invalid responses remain eligible to retry.
static void RefreshDlssgMfgMax(const sl::ViewportHandle& viewport, decltype(&slDLSSGGetState) getter)
{
    auto& state = State::Instance();
    if (state.dlssgMfgMax.has_value() && g_dlssgMfgGetter.load(std::memory_order_acquire) == getter &&
        g_dlssgMfgGeneration.load(std::memory_order_acquire) == MfgUnlock::ProviderGeneration())
        return;

    static std::mutex probeMutex;
    std::lock_guard lock(probeMutex);
    if (state.dlssgMfgMax.has_value() && g_dlssgMfgGetter.load(std::memory_order_acquire) == getter &&
        g_dlssgMfgGeneration.load(std::memory_order_acquire) == MfgUnlock::ProviderGeneration())
        return;

    MfgUnlock::TryApply();
    const auto generation = MfgUnlock::ProviderGeneration();
    sl::DLSSGState localState {};
    sl::DLSSGOptions localOptions {};
    if (getter != nullptr && getter(viewport, localState, &localOptions) == sl::Result::eOk)
        UpdateDlssgMfgMax(localState.numFramesToGenerateMax, generation, getter);
}

unsigned int StreamlineHooks::dlssgOptionsGeneration()
{
    return g_dlssgOptionsGeneration.load(std::memory_order_relaxed);
}

unsigned int StreamlineHooks::reflexOptionsGeneration()
{
    return g_reflexOptionsGeneration.load(std::memory_order_relaxed);
}

sl::Result StreamlineHooks::hkslDLSSGSetOptions(const sl::ViewportHandle& viewport, const sl::DLSSGOptions& options)
{
    if (o_slDLSSGSetOptions == nullptr)
        return sl::Result::eErrorFeatureMissing;

    // One line, at INFO, once per process. Everything else in this hook logs at TRACE, and a session
    // spent reading "hkslDLSSGSetOptions never appears" out of a LogLevel=1 capture concluded the game
    // did not use this entry point at all -- a design note was written on that. TRACE is level 0 and
    // debug is level 1, so the hook could have run every frame and logged nothing. Whether a title
    // drives DLSS-G through this wrapper or through the plugin's own slSetData is a real question with
    // real consequences for the override, and it should not need a trace-level capture to answer.
    {
        static std::once_flag once;
        std::call_once(once,
                       [&]
                       {
                           LOG_INFO("DLSSG entry: the game calls slDLSSGSetOptions (viewport {}, struct v{}, "
                                    "mode {}, numFramesToGenerate {})",
                                    (unsigned int) viewport, (unsigned int) options.structVersion,
                                    magic_enum::enum_name(options.mode), options.numFramesToGenerate);
                       });
    }

    g_dlssgOptionsGeneration.fetch_add(1, std::memory_order_relaxed);

    // Avoid reading past the game's struct's size
    sl::DLSSGOptions newOptions {};
    auto newStructVer = newOptions.structVersion;

    if (options.structVersion == 1)
        memcpy(&newOptions, &options, 104);
    else if (options.structVersion == 2 || options.structVersion == 3)
        memcpy(&newOptions, &options, 112);
    else if (options.structVersion == 4 || options.structVersion == 5)
        memcpy(&newOptions, &options, 120);
    else
        newOptions = options;

    newOptions.structVersion = newStructVer;

    std::scoped_lock lock(dlssgSendMutex);

    lastDlssgViewport = viewport;

    // Cache the bounded copy before policy changes it. Copying options as v5 directly can
    // overread an older caller's smaller structure (v3 is 112 bytes).
    lastDlssgOptions = newOptions;

    // The game's chain can point to its stack
    lastDlssgOptions.next = nullptr;

    return sendDlssgOptions(viewport, newOptions);
}

bool StreamlineHooks::dlssgDynamicAllowed(int providerLimit)
{
    if (providerLimit <= 0 || providerLimit == std::numeric_limits<int>::max())
        return true;

    const auto& streamlineMax = State::Instance().dlssgMfgMax;
    return streamlineMax.has_value() && providerLimit >= streamlineMax.value();
}

sl::Result StreamlineHooks::sendDlssgOptions(const sl::ViewportHandle& viewport, sl::DLSSGOptions newOptions)
{
    // The count sent below is limited with it
    const int providerLimit = Nvngx_FG::limitToProvider(std::numeric_limits<int>::max());
    dlssgSentLimit = providerLimit;

    // PauseWithoutFrameGen's signal (docs/dlssnr/design/pause-without-frame-gen.md): the game's own request, read here
    // before any OptiScaler policy, published once Streamline accepted the call and only from the one viewport that
    // drives DLSS-G (retoque/hooks/Streamline_DlssgRequest.h). A refused call changed nothing.
    const bool gameRequestsFg = newOptions.mode != sl::DLSSGMode::eOff;
    const auto recordGameRequest = [&viewport, gameRequestsFg](sl::Result result)
    {
        // eWarnOutOfVRAM is only a warning, Streamline applied the options
        const bool applied = result == sl::Result::eOk || result == sl::Result::eWarnOutOfVRAM;

        if (gameRequestsFg && !applied)
            MfgUnlock::RefuseBelowAda("slDLSSGSetOptions", static_cast<uint32_t>(result));

        // It feeds [DlssNr] ReleaseWhenOff's release decision (DlssNr_MemoryRelease.h). The result is passed through
        // unchanged.
        if (result == sl::Result::eWarnOutOfVRAM)
            DlssNr::MemoryRelease::NoteOutOfVram(DlssNr::MemoryRelease::NowMs());

        if (applied && !replayingDlssgOptions &&
            StreamlineDlssgRequest::Accept(State::Instance().dlssgGameViewports, (uint32_t) viewport))
            State::Instance().dlssgGameRequestsFg.store(gameRequestsFg, std::memory_order_relaxed);

        return result;
    };

    auto& state = State::Instance();
    state.slFGInputs.reportGameMode(newOptions.mode);

    // Disable game's DLSSG when we are trying to create our own instance of DLSSG
    if (state.activeFgInput != FGInput::DLSSG && state.activeFgOutput == FGOutput::DLSSG)
    {
        newOptions.mode = sl::DLSSGMode::eOff;
        return recordGameRequest(o_slDLSSGSetOptions(viewport, newOptions));
    }

    // OptiScaler makes the frame generation swapchain, so the game's swapchain hooks were cleared at plugin load and
    // its DLSS-G cannot run: OptiScaler's frame generation replaces it. Kept from plugin load, not re-checked, so it
    // stays off without its hooks even if OptiScaler's FG fails to start later, and its resources are freed: it does
    // not come back this session (retoque/hooks/Streamline_OwnFgSwapchain.h)
    const bool held = MfgUnlock::BelowAdaHeld();
    if (held ||
        (state.activeFgInput != FGInput::DLSSG && state.gameDlssgReplacedByOwnFg.load(std::memory_order_relaxed)))
    {
        static std::atomic<bool> loggedReplaced { false };
        if (!held && !loggedReplaced.exchange(true))
            LOG_INFO("The game's own DLSS-G is forced off: OptiScaler's frame generation replaces it (FG Input {}, FG "
                     "Output {})",
                     magic_enum::enum_name(state.activeFgInput), magic_enum::enum_name(state.activeFgOutput));

        newOptions.mode = sl::DLSSGMode::eOff;
        newOptions.flags &= ~sl::DLSSGFlags::eRetainResourcesWhenOff;
        return recordGameRequest(o_slDLSSGSetOptions(viewport, newOptions));
    }

    // Make DLSSG auto always mean On
    if (newOptions.mode == sl::DLSSGMode::eAuto)
        newOptions.mode = sl::DLSSGMode::eOn;

    const auto dlssgPotentiallyActive = newOptions.mode == sl::DLSSGMode::eOn ||
                                        newOptions.mode == sl::DLSSGMode::eAuto ||
                                        newOptions.mode == sl::DLSSGMode::eDynamic;

    const bool mfgStreamline = state.streamlineVersion >= feature_version { 2, 7, 1 };

    // Streamline's maximum, for the dynamic mode's check below
    if (dlssgPotentiallyActive && mfgStreamline)
        RefreshDlssgMfgMax(viewport, o_slDLSSGGetState);

    const bool dynamicAllowed = dlssgDynamicAllowed(providerLimit);

    bool enableDynamicMode = Config::Instance()->FGDLSSGOverrideForceDMFG.value_or_default() &&
                             state.dlssgGameDMFGSupported && dlssgPotentiallyActive && dynamicAllowed;

    if (enableDynamicMode)
    {
        newOptions.mode = sl::DLSSGMode::eDynamic;
    }

    // The game's own dynamic mode under a provider limit: its count, limited below
    if (newOptions.mode == sl::DLSSGMode::eDynamic && !dynamicAllowed)
    {
        newOptions.mode = sl::DLSSGMode::eOn;
        LOG_DEBUG("Nvngx FG provider limit {} is under Streamline's max, DLSSG Dynamic sent as On", providerLimit);
    }

    if (newOptions.mode == sl::DLSSGMode::eDynamic && Config::Instance()->FGDLSSGFramerateTargetDMFG.has_value())
    {
        newOptions.dynamicTargetFrameRate = Config::Instance()->FGDLSSGFramerateTargetDMFG.value();
    }

    applyMenuDlssgInterlock(newOptions, dlssgPotentiallyActive);

    LOG_TRACE("DLSSG Modified Mode: {}", magic_enum::enum_name(newOptions.mode));

    // What this hook decided, at INFO, whenever the decision changes -- not once, because the
    // interesting moment is the user picking a multiplier mid-session, and not per call, because the
    // game drives this from nine threads. Everything the override does is otherwise TRACE-only, and
    // reading a filtered level as "it did not run" has already produced one withdrawn design note
    // today. `sent` is what goes to the plugin; `asked` is what the game wanted.
    {
        struct Decision
        {
            bool active;
            bool haveMax;
            unsigned int max;
            bool haveOverride;
            int override;
            uint32_t asked;
            sl::DLSSGMode mode;

            bool operator==(const Decision&) const = default;
        };

        static std::mutex decisionMutex;
        static std::optional<Decision> lastLogged;

        const auto& cfgOverride = Config::Instance()->FGDLSSGOverrideInterpolationCount;
        const Decision now { dlssgPotentiallyActive,  state.dlssgMfgMax.has_value(), state.dlssgMfgMax.value_or(0),
                             cfgOverride.has_value(), cfgOverride.value_or(-1),      newOptions.numFramesToGenerate,
                             newOptions.mode };

        // Log outside decisionMutex: both synchronous flushes and the async queue can block.
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(decisionMutex);
            if (lastLogged != now)
            {
                lastLogged = now;
                changed = true;
            }
        }

        if (changed)
            LOG_INFO("DLSSG override state: mode {} active {} sl>=2.7.1 {} mfgMax {} override {} asked {}",
                     magic_enum::enum_name(now.mode), now.active,
                     state.streamlineVersion >= feature_version { 2, 7, 1 },
                     now.haveMax ? std::to_string(now.max) : std::string("unset"),
                     now.haveOverride ? std::to_string(now.override) : std::string("unset"), now.asked);
    }

    if (dlssgPotentiallyActive && mfgStreamline)
    {
        // Won't take effect with Dynamic
        if (Config::Instance()->FGDLSSGOverrideInterpolationCount.has_value())
        {
            auto overrideCount = Config::Instance()->FGDLSSGOverrideInterpolationCount.value();
            if (state.dlssgMfgMax.has_value())
                overrideCount = std::min(overrideCount, state.dlssgMfgMax.value());
            if (overrideCount != 0)
            {
                // On the transition, not on every rewrite. The game asks for 1 every call and we
                // answer 3 every call, so "did this call change the value" is true forever: the first
                // version of this line wrote 1115 entries into one session. What is worth recording is
                // the pair changing, which happens when the user picks a different multiplier.
                static std::atomic<uint64_t> lastPair { 0 };
                const uint64_t pair = ((uint64_t) newOptions.numFramesToGenerate << 32) | (uint32_t) overrideCount;

                if (lastPair.exchange(pair, std::memory_order_relaxed) != pair)
                    LOG_INFO("DLSSG override applied: numFramesToGenerate {} -> {} ({}x)",
                             newOptions.numFramesToGenerate, overrideCount, overrideCount + 1);

                newOptions.numFramesToGenerate = overrideCount;
            }
            else if (!enableDynamicMode)
                newOptions.mode = sl::DLSSGMode::eOff;
        }

        // The game's own count, which nothing else checks once the unlock has raised Streamline's ceiling over a
        // provider whose gates it could not open. Only on an answer that is this provider's.
        if (newOptions.mode == sl::DLSSGMode::eOn && state.dlssgMfgMax.has_value() &&
            MfgUnlock::ProviderWithoutGates() &&
            g_dlssgMfgGeneration.load(std::memory_order_acquire) == MfgUnlock::ProviderGeneration())
        {
            const auto maximum = static_cast<uint32_t>(std::max(state.dlssgMfgMax.value(), 1));

            if (newOptions.numFramesToGenerate > maximum)
            {
                static std::atomic<uint32_t> logged { 0 };
                if (logged.exchange(maximum, std::memory_order_relaxed) != maximum)
                    LOG_WARN(
                        "DLSSG: the game asks for {}x, but this DLSS-G reports {}x at most and the MFG unlock does "
                        "not know it; held at {}x. A newer nvngx_dlssg.dll lifts this",
                        newOptions.numFramesToGenerate + 1, maximum + 1, maximum + 1);

                newOptions.numFramesToGenerate = maximum;
            }
        }
    }

    // Streamline's max can be over what an nvngx provider generates, the config's override stays for a provider with
    // more
    if (newOptions.numFramesToGenerate > 1 && providerLimit > 0)
        newOptions.numFramesToGenerate = (uint32_t) std::min((int) newOptions.numFramesToGenerate, providerLimit);

    state.dlssgLastSetMode = newOptions.mode;

    return recordGameRequest(o_slDLSSGSetOptions(viewport, newOptions));
}

// [DLSSG] HideTransientReflexStatus: a Reflex frame-ID mismatch reported for a moment after the game toggles DLSS-G is
// hidden from the game, which would otherwise turn frame generation off for the session
// (retoque/hooks/Streamline_DlssgTransientStatus.h, docs/dlssnr/design/dlssg-transient-reflex-status.md).
static void FilterTransientReflexStatus(sl::DLSSGState& state)
{
    using namespace StreamlineDlssgTransientStatus;

    static std::mutex gateMutex;
    static Gate gate;

    const bool enabled = Config::Instance()->FGDLSSGHideTransientReflexStatus.value_or_default();
    const bool gameWantsFg = State::Instance().dlssgGameRequestsFg.load(std::memory_order_relaxed);
    const auto nowMs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());

    Verdict verdict;
    {
        // Decide under the lock, log outside it (the logger flushes every line).
        std::lock_guard<std::mutex> lock(gateMutex);
        verdict = gate.Filter(static_cast<uint32_t>(state.status), enabled, gameWantsFg, nowMs);
    }

    state.status = static_cast<sl::DLSSGStatus>(verdict.status);

    switch (verdict.event)
    {
    case Event::Began:
        LOG_INFO("DLSS-G: Streamline reports eFailReflexNotDetectedAtRuntime while the game asks for frame "
                 "generation; hidden from the game for up to {} ms ([DLSSG] HideTransientReflexStatus, episode {})",
                 GraceMs, verdict.episode);
        break;
    case Event::Expired:
        LOG_WARN("DLSS-G: eFailReflexNotDetectedAtRuntime lasted {} ms ({} queries hidden); passed to the game from "
                 "now on",
                 verdict.episodeMs, verdict.hidden);
        break;
    case Event::Cleared:
        LOG_INFO("DLSS-G: eFailReflexNotDetectedAtRuntime cleared after {} ms ({} queries hidden)", verdict.episodeMs,
                 verdict.hidden);
        break;
    default:
        break;
    }
}

void StreamlineHooks::resendDlssgOptions()
{
    std::unique_lock lock(dlssgSendMutex, std::try_to_lock);

    if (!lock.owns_lock())
        return;

    const bool menuResend = dlssgMenuResendPending.exchange(false);
    const bool limitResend = dlssgLimitResendPending.exchange(false);

    if (!menuResend && !limitResend)
        return;

    if (limitResend)
    {
        // The limit the game's next options get, the ones sent last may have it already
        const int providerLimit = Nvngx_FG::limitToProvider(std::numeric_limits<int>::max());

        // Off, or the game didn't send any yet: no count to limit
        if (!menuResend && (providerLimit == dlssgSentLimit.load() || lastDlssgOptions.mode == sl::DLSSGMode::eOff))
            return;

        LOG_INFO("Nvngx FG provider limit changed to {}, sending the game's DLSSG options again",
                 providerLimit == std::numeric_limits<int>::max() ? std::string("none")
                                                                  : std::to_string(providerLimit));
    }

    replayingDlssgOptions = true;
    sendDlssgOptions(lastDlssgViewport, lastDlssgOptions);
    replayingDlssgOptions = false;
}

void StreamlineHooks::followDlssgProviderLimit()
{
    if (o_slDLSSGSetOptions == nullptr)
        return;

    // A refusal inside present cannot safely call back into Streamline. Replay once on the
    // game's thread even if the game only sent eOn at startup.
    if (MfgUnlock::TakeBelowAdaResend() && g_dlssgOptionsGeneration.load() != 0)
        dlssgMenuResendPending = true;

    if (Nvngx_FG::Managed())
    {
        const uint64_t providerState = ((uint64_t) Nvngx_FG::Generation() << 1) | (Nvngx_FG::SwitchPending() ? 1 : 0);

        // Changed, and this thread saw it first
        if (dlssgProviderState.exchange(providerState) != providerState &&
            Nvngx_FG::limitToProvider(std::numeric_limits<int>::max()) != dlssgSentLimit.load())
        {
            dlssgLimitResendPending = true;
        }
    }

    if (dlssgLimitResendPending.load() || dlssgMenuResendPending.load())
        resendDlssgOptions();
}

sl::Result StreamlineHooks::hkslDLSSGGetState(const sl::ViewportHandle& viewport, sl::DLSSGState& state,
                                              const sl::DLSSGOptions* options)
{
    const auto getter = o_slDLSSGGetState;
    if (getter == nullptr)
        return sl::Result::eErrorFeatureMissing;

    // See the setter: this one also populates dlssgMfgMax, so "the menu control never appeared" does
    // not narrow down which of the two hooks failed to run. Say which ones the game actually reaches.
    {
        static std::once_flag once;
        std::call_once(once,
                       [&]
                       {
                           LOG_INFO("DLSSG entry: the game calls slDLSSGGetState (viewport {}, struct v{})",
                                    (unsigned int) viewport, (unsigned int) state.structVersion);
                       });
    }

    // Use the game's response for free. Capture before the query: a load/patch during it must
    // leave a newer generation pending rather than acknowledge a response from the old provider.
    const auto generation = MfgUnlock::ProviderGeneration();

    // Games that don't use slSetConstants every frame often poll this
    followDlssgProviderLimit();

    sl::Result result {};
    bool streamlineDMFG = false;
    void* inputsFence = nullptr;

    const auto originalStructVersion = state.structVersion;
    if (originalStructVersion < 4)
    {
        sl::DLSSGState newState {};

        // We might be feeding a newer struct to an older SL but that seems to work just fine for this Get function
        result = getter(viewport, dynamic_cast<sl::DLSSGState&>(newState), options);

        if (result == sl::Result::eOk)
            UpdateDlssgMfgMax(newState.numFramesToGenerateMax, generation, getter);

        // Copy back data to game's struct
        memcpy(&state, &newState, 56); // struct ver 1 size
        state.structVersion = originalStructVersion;

        if (originalStructVersion >= 2)
        {
            state.numFramesToGenerateMax = newState.numFramesToGenerateMax;
            state.bReserved4 = newState.bReserved4;
            state.bIsVsyncSupportAvailable = newState.bIsVsyncSupportAvailable;
        }

        if (originalStructVersion >= 3)
        {
            state.inputsProcessingCompletionFence = newState.inputsProcessingCompletionFence;
            state.lastPresentInputsProcessingCompletionFenceValue =
                newState.lastPresentInputsProcessingCompletionFenceValue;
        }

        streamlineDMFG = newState.bIsDynamicMFGSupported == sl::eTrue;
        inputsFence = newState.inputsProcessingCompletionFence;
    }
    else
    {
        result = getter(viewport, state, options);
        if (result == sl::Result::eOk)
            UpdateDlssgMfgMax(state.numFramesToGenerateMax, generation, getter);
        streamlineDMFG = state.bIsDynamicMFGSupported == sl::eTrue;
        inputsFence = state.inputsProcessingCompletionFence;
    }

    // status is in every struct version's first 56 bytes, so the game's own struct holds it by now.
    if (result == sl::Result::eOk)
        FilterTransientReflexStatus(state);

    // The FG overlap logs whether this is the fence its queue hooks saw the game's queue wait on
    if (result == sl::Result::eOk)
        FGOverlapStreamlineHost_Dx12::ReportInputsFence(inputsFence);

    if (!streamlineDMFG)
    {
        Config::Instance()->FGDLSSGOverrideForceDMFG.set_volatile_value(false);
    }

    auto& optiState = State::Instance();

    // Streamline's max can be over what an nvngx provider generates, its dynamic mode doesn't keep to a lower one
    const int providerLimit = Nvngx_FG::limitToProvider(std::numeric_limits<int>::max());
    const bool dynamicAllowed = dlssgDynamicAllowed(providerLimit);

    optiState.dlssgGameDMFGSupported = streamlineDMFG && dynamicAllowed;

    if (originalStructVersion >= 4 && !dynamicAllowed)
        state.bIsDynamicMFGSupported = sl::eFalse;

    if (originalStructVersion >= 2)
        state.numFramesToGenerateMax = Nvngx_FG::limitToProvider(state.numFramesToGenerateMax);

    if (optiState.activeFgInput == FGInput::DLSSG)
    {
        if (optiState.currentFG != nullptr && options != nullptr &&
            options->flags & sl::DLSSGFlags::eRequestVRAMEstimate)
            state.estimatedVRAMUsageInBytes = static_cast<uint64_t>(256 * 1024) * 1024;

        FillDlssgInputState(state);

        LOG_DEBUG("Status: {}, numFramesActuallyPresented: {}", magic_enum::enum_name(state.status),
                  state.numFramesActuallyPresented);
    }

    return result;
}

bool StreamlineHooks::hkreflex_slOnPluginLoad(sl::param::IParameters* params, const char* loaderJSON,
                                              const char** pluginJSON)
{
    LOG_FUNC();

    // TODO: do it better than "static" and hoping for the best
    static std::string config;

    uint32_t currentArch = 0;
    if (Config::Instance()->StreamlineSpoofing.value_or_default())
    {
        hookSystemCaps(params);
        currentArch = getSystemCapsArch();
        spoofArch(currentArch, sl::kFeatureReflex);
    }

    auto result = o_reflex_slOnPluginLoad != nullptr && o_reflex_slOnPluginLoad(params, loaderJSON, pluginJSON);

    if (Config::Instance()->StreamlineSpoofing.value_or_default())
        setArch(currentArch);

    if (!HasPluginJson(result, pluginJSON))
        return result;

    nlohmann::json configJson = nlohmann::json::parse(*pluginJSON, nullptr, false);
    if (configJson.is_discarded())
    {
        LOG_ERROR("Failed to parse plugin JSON");
        return result;
    }

    auto primaryGpu = IdentifyGpu::getPrimaryGpu();
    if (primaryGpu.vendorId != VendorId::Nvidia || !primaryGpu.dlssCapable)
    {
        if (configJson.contains("/external/vk/instance/extensions"_json_pointer))
            configJson["external"]["vk"]["instance"]["extensions"].clear();

        if (configJson.contains("/external/vk/device/extensions"_json_pointer))
            configJson["external"]["vk"]["device"]["extensions"].clear();

        if (configJson.contains("/external/vk/device/1.2_features"_json_pointer))
            configJson["external"]["vk"]["device"]["1.2_features"].clear();

        if (configJson.contains("/external/vk/device/1.3_features"_json_pointer))
            configJson["external"]["vk"]["device"]["1.3_features"].clear();
    }

    PatchSL1PluginJson(configJson);

    config = configJson.dump();

    *pluginJSON = config.c_str();

    return result;
}

sl::Result StreamlineHooks::hkslReflexSetOptions(const sl::ReflexOptions& options)
{
    if (o_slReflexSetOptions == nullptr)
        return sl::Result::eErrorFeatureMissing;

    g_reflexOptionsGeneration.fetch_add(1, std::memory_order_relaxed);

    sl::ReflexOptions newOptions = options;

    if (Config::Instance()->FN_ForceReflex == ForceReflex::ForceEnable)
        newOptions.mode = sl::ReflexMode::eLowLatencyWithBoost;

    // Will cause a pink screen when used with DLSSG
    // if (Config::Instance()->FN_ForceReflex == 1)
    //     newOptions.mode = sl::ReflexMode::eOff;

    return o_slReflexSetOptions(newOptions);
}

sl::Result StreamlineHooks::hkslReflexSleep(const sl::FrameToken& frame)
{
    if (o_slReflexSleep == nullptr)
        return sl::Result::eErrorFeatureMissing;

    return o_slReflexSleep(frame);
}

void* StreamlineHooks::hkdlss_slGetPluginFunction(PFN_slGetPluginFunction original, const char* functionName,
                                                  void* caller)
{
    LOG_DEBUG("{}", functionName);

    if (strcmp(functionName, "slOnPluginLoad") == 0)
    {
        o_dlss_slOnPluginLoad = (PFN_slOnPluginLoad) original(functionName);
        return &hkdlss_slOnPluginLoad;
    }

    if (strcmp(functionName, "slDLSSGetOptimalSettings") == 0 &&
        State::Instance().gameQuirks & GameQuirk::PregmataFixDLSSModes)
    {
        o_slDLSSGetOptimalSettings = (decltype(&slDLSSGetOptimalSettings)) original(functionName);
        return &hkslDLSSGetOptimalSettings;
    }

    return original(functionName);
}

void* StreamlineHooks::hkdlssd_slGetPluginFunction(PFN_slGetPluginFunction original, const char* functionName,
                                                   void* caller)
{
    LOG_DEBUG("{}", functionName);

    State::Instance().rrRequested = true;

    if (strcmp(functionName, "slOnPluginLoad") == 0 && Nvngx_RR::OfferedAny())
    {
        o_dlssd_slOnPluginLoad = (PFN_slOnPluginLoad) original(functionName);
        return &hkdlssd_slOnPluginLoad;
    }

    return original(functionName);
}

void* StreamlineHooks::hkdlssg_slGetPluginFunction(PFN_slGetPluginFunction original, const char* functionName,
                                                   void* caller)
{
    LOG_DEBUG("{}", functionName);

    if (strcmp(functionName, "slOnPluginLoad") == 0)
    {
        o_dlssg_slOnPluginLoad = (PFN_slOnPluginLoad) original(functionName);
        return &hkdlssg_slOnPluginLoad;
    }

    if (strcmp(functionName, "slDLSSGSetOptions") == 0)
    {
        o_slDLSSGSetOptions = (decltype(&slDLSSGSetOptions)) original(functionName);

        // Keep the pair from the plugin in use, the fallback below can hold a superseded one (MSFS 2020)
        o_slDLSSGGetState = (decltype(&slDLSSGGetState)) original("slDLSSGGetState");

        // Give steam overlay the original as it seems to be hooking it
        auto steamOverlay = KernelBaseProxy::GetModuleHandleA_()("gameoverlayrenderer64.dll");
        if (steamOverlay != nullptr)
        {
            if (HMODULE callerModule = Util::GetCallerModule(caller); callerModule == steamOverlay)
                return o_slDLSSGSetOptions;
        }

        return &hkslDLSSGSetOptions;
    }

    if (strcmp(functionName, "slDLSSGGetState") == 0)
    {
        o_slDLSSGGetState = (decltype(&slDLSSGGetState)) original(functionName);
        o_slDLSSGSetOptions = (decltype(&slDLSSGSetOptions)) original("slDLSSGSetOptions");

        // Give steam overlay the original as it seems to be hooking it
        auto steamOverlay = KernelBaseProxy::GetModuleHandleA_()("gameoverlayrenderer64.dll");
        if (steamOverlay != nullptr)
        {
            if (HMODULE callerModule = Util::GetCallerModule(caller); callerModule == steamOverlay)
                return o_slDLSSGGetState;
        }

        return &hkslDLSSGGetState;
    }

    if (strcmp(functionName, "slGetPluginJSONConfig") == 0 && IsSL1AndDLSSGManaged())
    {
        o_dlssg_slGetPluginJSONConfig_sl1 = reinterpret_cast<PFN_slGetPluginJSONConfig_sl1>(original(functionName));

        if (o_dlssg_slGetPluginJSONConfig_sl1 != nullptr)
        {
            LOG_WARN("Hooking SL1 DLSSG slGetPluginJSONConfig");
            return &hkdlssg_slGetPluginJSONConfig_sl1;
        }
    }

    // Ensure that we have those DLSSG calls
    if (!o_slDLSSGSetOptions)
        o_slDLSSGSetOptions = (decltype(&slDLSSGSetOptions)) original("slDLSSGSetOptions");

    if (!o_slDLSSGGetState)
        o_slDLSSGGetState = (decltype(&slDLSSGGetState)) original("slDLSSGGetState");

    return original(functionName);
}

void* StreamlineHooks::hklocal_dlssg_slGetPluginFunction(PFN_slGetPluginFunction original, const char* functionName,
                                                         void* caller)
{
    // LOG_DEBUG("{}", functionName);

    if (strcmp(functionName, "slOnPluginLoad") == 0 && State::Instance().activeFgNvngx != FGNvngxReplacement::None)
    {
        o_local_dlssg_slOnPluginLoad = (PFN_slOnPluginLoad) original(functionName);
        return &hklocal_dlssg_slOnPluginLoad;
    }

    return original(functionName);
}

bool StreamlineHooks::hkreflex_slSetConstants_sl1(const void* data, uint32_t frameIndex, uint32_t id)
{
    if (o_reflex_slSetConstants_sl1 == nullptr)
        return false;

    // Streamline v1's version of slReflexSetOptions + slPCLSetMarker
    static sl1::ReflexConstants constants {};
    constants = *(const sl1::ReflexConstants*) data;

    LOG_DEBUG("mode: {}, frameIndex: {}, id: {}", (uint32_t) constants.mode, frameIndex, id);

    if (Config::Instance()->FN_ForceReflex == ForceReflex::ForceEnable)
        constants.mode = sl1::ReflexMode::eReflexModeLowLatencyWithBoost;

    // Will cause a pink screen when used with DLSSG
    // else if (Config::Instance()->FN_ForceReflex == 1)
    //     constants.mode = sl1::ReflexMode::eReflexModeOff;

    return o_reflex_slSetConstants_sl1(&constants, frameIndex, id);
}

void* StreamlineHooks::hkreflex_slGetPluginFunction(PFN_slGetPluginFunction original, const char* functionName,
                                                    void* caller)
{
    // LOG_DEBUG("{}", functionName);

    if (strcmp(functionName, "slSetConstants") == 0 && State::Instance().streamlineVersion.major == 1)
    {
        o_reflex_slSetConstants_sl1 = (PFN_slSetConstants_sl1) original(functionName);
        return &hkreflex_slSetConstants_sl1;
    }

    if (strcmp(functionName, "slOnPluginLoad") == 0)
    {
        o_reflex_slOnPluginLoad = (PFN_slOnPluginLoad) original(functionName);
        return &hkreflex_slOnPluginLoad;
    }

    if (strcmp(functionName, "slReflexSetOptions") == 0)
    {
        o_slReflexSetOptions = (decltype(&slReflexSetOptions)) original(functionName);
        return &hkslReflexSetOptions;
    }

    if (strcmp(functionName, "slReflexSleep") == 0)
    {
        o_slReflexSleep = (decltype(&slReflexSleep)) original(functionName);
        return &hkslReflexSleep;
    }

    // TODO: Hopefully a game doesn't call both, maybe separate
    // DLSSG via Nvngx: the FG overlap's pacing waits at the game's present end marker (PaceGamePresent). Only with
    // the overlap on when the game loads Streamline, it changes nothing otherwise.
    if (strcmp(functionName, "slReflexSetMarker") == 0 &&
        (State::Instance().gameQuirks & GameQuirk::FixSlSimulationMarkers ||
         State::Instance().activeFgInput == FGInput::DLSSG ||
         (State::Instance().activeFgInput == FGInput::NvngxFG && FGOverlap::Mode() != FGOverlapMode::Off)))
    {
        o_slPCLSetMarker = (decltype(&slPCLSetMarker)) original(functionName);
        return &hkslPCLSetMarker;
    }

    return original(functionName);
}

// FG Input DLSSG via Nvngx: the FG overlap's pacing for the game's own Streamline. Not in OptiScaler's wrapped
// swapchain: Streamline presents the real and generated frames from its own present thread, a wait there would hold
// back the generated frames' presents and not the game. The game's present end marker comes once per frame, on the
// thread that called Present, after Streamline queued the frame's wait for the FG set on the game's queue (the wait
// the overlap moves to its release) and before the game's sleep and input sampling for the next frame. After the
// marker went to Streamline: Reflex sees the wait like a sleep, outside the present.
static void PaceGamePresent(sl::PCLMarker marker, const sl::FrameToken& frame)
{
    static std::atomic_uint32_t lastFrame = 0;

    auto& state = State::Instance();

    // OptiScaler's own Streamline and the flip meter pace in their own present path
    if (marker != sl::PCLMarker::ePresentEnd || state.activeFgInput != FGInput::NvngxFG ||
        state.activeFgOutput == FGOutput::DLSSG || state.activeFgOutput == FGOutput::FlipMeter ||
        ReflexHooks::optiScalerCall)
    {
        return;
    }

    // Some games send a marker twice
    const uint32_t frameId = frame;
    if (lastFrame.exchange(frameId) == frameId)
        return;

    FGOverlapPacer::OnPresent();
}

// Every game marker goes through here: the NR present path follows the present markers whatever the FG input is
sl::Result StreamlineHooks::SendGameMarker(sl::PCLMarker marker, const sl::FrameToken& frame)
{
    const auto result = o_slPCLSetMarker(marker, frame);
    if (DlssNr::SlPresent::Enabled() && marker == sl::PCLMarker::ePresentStart)
    {
        if (result == sl::Result::eOk && renderApi == sl::RenderAPI::eD3D12 &&
            State::Instance().streamlineVersion.major >= 2)
            DlssNr::SlPresent::MarkerStart(static_cast<uint32_t>(frame));
        else
            DlssNr::SlPresent::MarkerEnd();
    }
    else if (marker == sl::PCLMarker::ePresentEnd)
        DlssNr::SlPresent::MarkerEnd();
    return result;
}

sl::Result StreamlineHooks::hkslPCLSetMarker(sl::PCLMarker marker, const sl::FrameToken& frame)
{
    if (o_slPCLSetMarker == nullptr)
    {
        DlssNr::SlPresent::MarkerEnd();
        return sl::Result::eErrorFeatureMissing;
    }

    // Indiana Jones sends a nullptr on startup :)
    const void* volatile framePtr = &frame;
    if (framePtr == nullptr)
    {
        DlssNr::SlPresent::MarkerEnd();
        LOG_WARN("Null frame token for marker {}", (uint32_t) marker);
        return o_slPCLSetMarker(marker, frame);
    }

    // DLSSG via Nvngx hooks this only for the FG overlap's pacing, the rest is for the DLSSG input and game quirks
    if (State::Instance().activeFgInput == FGInput::NvngxFG &&
        !(State::Instance().gameQuirks & GameQuirk::FixSlSimulationMarkers))
    {
        const auto result = SendGameMarker(marker, frame);
        PaceGamePresent(marker, frame);
        return result;
    }

    // HACK for broken games
    if (State::Instance().gameQuirks & GameQuirk::FixSlSimulationMarkers)
    {
        static uint64_t last_simulation_end_id = 0;
        if (marker == sl::PCLMarker::eSimulationEnd)
        {
            last_simulation_end_id = frame;
        }

        if (marker == sl::PCLMarker::eSimulationStart && last_simulation_end_id >= frame && o_slGetNewFrameToken)
        {
            const uint64_t correction_offset = last_simulation_end_id - frame + 1;
            uint32_t newFrameId = static_cast<uint32_t>(frame + correction_offset);

            sl::FrameToken* newFramePointer {};
            auto result = o_slGetNewFrameToken(newFramePointer, &newFrameId);

            // On failure send the marker uncorrected
            if (result == sl::Result::eOk && newFramePointer != nullptr)
            {
                LOG_WARN("Simulation start marker sent after end marker, offset: {}", correction_offset);
                InputCollection::getInstance().startCollectingForFrame(newFrameId);

                result = o_slPCLSetMarker(marker, *newFramePointer);
                return result;
            }
        }
    }

    if (marker == sl::PCLMarker::eSimulationStart)
        InputCollection::getInstance().startCollectingForFrame(frame);
    else if (marker == sl::PCLMarker::ePresentStart)
        InputCollection::getInstance().markPresentStart(frame);

    if (State::Instance().activeFgInput == FGInput::DLSSG)
    {
        if (State::Instance().streamlineVersion.major == 1)
        {
            if (marker == sl::PCLMarker::eRenderSubmitStart)
            {
                State::Instance().s_sl1FGInputs.evaluateState();
            }
            else if (marker == sl::PCLMarker::ePresentStart)
            {
                State::Instance().s_sl1FGInputs.markPresent(frame);
            }
        }
        else
        {
            if (marker == sl::PCLMarker::eRenderSubmitStart)
            {
                State::Instance().slFGInputs.evaluateState();
            }
            else if (marker == sl::PCLMarker::ePresentStart)
            {
                State::Instance().slFGInputs.markPresent(frame);
            }
        }
    }

    const auto result = SendGameMarker(marker, frame);
    PaceGamePresent(marker, frame);
    return result;
}

bool StreamlineHooks::hkpcl_slOnPluginLoad(sl::param::IParameters* params, const char* loaderJSON,
                                           const char** pluginJSON)
{
    LOG_FUNC();

    uint32_t currentArch = 0;
    if (Config::Instance()->StreamlineSpoofing.value_or_default())
    {
        hookSystemCaps(params);
        currentArch = getSystemCapsArch();
        spoofArch(currentArch, sl::kFeaturePCL);
    }

    auto result = o_pcl_slOnPluginLoad != nullptr && o_pcl_slOnPluginLoad(params, loaderJSON, pluginJSON);

    if (Config::Instance()->StreamlineSpoofing.value_or_default())
        setArch(currentArch);

    return result;
}

void* StreamlineHooks::hkpcl_slGetPluginFunction(PFN_slGetPluginFunction original, const char* functionName,
                                                 void* caller)
{
    // LOG_DEBUG("{}", functionName);

    // DLSSG via Nvngx: the FG overlap's pacing waits at the game's present end marker (PaceGamePresent). Only with
    // the overlap on when the game loads Streamline, it changes nothing otherwise.
    if (strcmp(functionName, "slPCLSetMarker") == 0 &&
        (State::Instance().gameQuirks & GameQuirk::FixSlSimulationMarkers ||
         State::Instance().activeFgInput == FGInput::DLSSG ||
         (DlssNr::SlPresent::Enabled() && State::Instance().streamlineVersion.major >= 2 &&
          renderApi == sl::RenderAPI::eD3D12) ||
         (State::Instance().activeFgInput == FGInput::NvngxFG && FGOverlap::Mode() != FGOverlapMode::Off)))
    {
        o_slPCLSetMarker = (decltype(&slPCLSetMarker)) original(functionName);
        return &hkslPCLSetMarker;
    }

    if (strcmp(functionName, "slOnPluginLoad") == 0)
    {
        o_pcl_slOnPluginLoad = (PFN_slOnPluginLoad) original(functionName);
        return &hkpcl_slOnPluginLoad;
    }

    return original(functionName);
}

bool StreamlineHooks::hk_setVoid(void* self, const char* key, void** value)
{
    // LOG_DEBUG("{}", key);

    if (strcmp(key, sl::param::common::kSystemCaps) == 0)
    {
        LOG_TRACE("Attempting to change system caps for Streamline v1, this could fail depending on the exact version");

        // SystemCapsSl15 is not entirely correct for Streamline 1.3
        // But we here only use the beginning that matches + extra
        auto caps = (SystemCapsSl15*) value;

        if (caps)
        {
            caps->gpuCount = 1;
            caps->architecture[0] = UINT_MAX;
            caps->driverVersionMajor = 999;

            // HAGS
            *((char*) value + 56) = (char) 0x01;
        }
    }

    return o_setVoid(self, key, value);
}

void StreamlineHooks::hkcommon_slSetParameters_sl1(void* params)
{
    LOG_FUNC();

    if (o_setVoid == nullptr && params)
    {
        void** vtable = *(void***) params;

        // It's flipped, 0 -> set void*, 7 -> get void*
        o_setVoid = (PFN_setVoid) vtable[0];

        std::lock_guard<std::mutex> detoursLock(g_detoursTransactionMutex);
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());

        if (o_setVoid != nullptr)
            DetourAttach(&(PVOID&) o_setVoid, hk_setVoid);

        auto detourResult = DetourTransactionCommit();
        if (detourResult != NO_ERROR)
        {
            LOG_ERROR("Failed to hook setVoid: {:X}", detourResult);
            o_setVoid = nullptr;
        }
    }

    if (o_common_slSetParameters_sl1 != nullptr)
        o_common_slSetParameters_sl1(params);
}

// Streamline's vkQueuePresentKHR returns the result of this one instead of the present's, the game would never see that
// its swapchain has to be recreated
VkResult StreamlineHooks::hkcommon_slHookVkAfterPresent()
{
    const auto result = o_common_slHookVkAfterPresent != nullptr ? o_common_slHookVkAfterPresent() : VK_SUCCESS;
    const auto request = VulkanHooks::TakeRecreateRequest();

    return result == VK_SUCCESS ? request : result;
}

void* StreamlineHooks::hkcommon_slGetPluginFunction(PFN_slGetPluginFunction original, const char* functionName,
                                                    void* caller)
{
    // LOG_DEBUG("{}", functionName);

    if (strcmp(functionName, "slOnPluginLoad") == 0)
    {
        o_common_slOnPluginLoad = (PFN_slOnPluginLoad) original(functionName);
        return &hkcommon_slOnPluginLoad;
    }

    // Used around Streamline v1.3, as 1.5 doesn't seem to have it anymore
    if (strcmp(functionName, "slSetParameters") == 0)
    {
        o_common_slSetParameters_sl1 = (PFN_slSetParameters_sl1) original(functionName);
        return &hkcommon_slSetParameters_sl1;
    }

    if (strcmp(functionName, "slHookVkAfterPresent") == 0)
    {
        o_common_slHookVkAfterPresent = (PFN_slHookVkAfterPresent) original(functionName);
        return o_common_slHookVkAfterPresent != nullptr ? (void*) &hkcommon_slHookVkAfterPresent : nullptr;
    }

    return original(functionName);
}

void StreamlineHooks::updateDlssgOptions()
{
    if (o_slDLSSGSetOptions)
    {
        LOG_FUNC();
        // A game's send in progress leaves it to the game's next slSetConstants or slDLSSGGetState
        dlssgMenuResendPending = true;
        resendDlssgOptions();
    }
}

void StreamlineHooks::applyMenuDlssgInterlock(sl::DLSSGOptions& options, bool dlssgPotentiallyActive)
{
    // DLSS-G off while our menu is open, whichever overlay draws it.
    //  - Vulkan (d8275824): the overlay's submit competes with DLSS-G's pacer under vkd3d-proton (fence
    //    timeouts, device loss).
    //  - D3D11/D3D12: DLSS-G rereads the real buffer after the overlay draws and blends the
    //    menu into generated frames. The menu re-sends options on open and close.
    if (!MenuOverlayBase::IsVisible())
        return;

    options.mode = sl::DLSSGMode::eOff;
    options.flags |= sl::DLSSGFlags::eRetainResourcesWhenOff;
    ReflexHooks::setDlssgFrameCount(0);
}

// SL INTERPOSER

// The interposer hooks really attached, by the transaction that committed them (retoque/hooks/DetourRecord.h). Read
// and changed only by hookInterposer, and unhookInterposer from it, while s_interposerSwap is held.
static Retoque::Hooks::DetourRecord s_interposerHooks;
static std::atomic<bool> s_interposerSwap { false };

static void AttachInterposerHook(PVOID* target, PVOID detour)
{
    s_interposerHooks.Attach([](void** t, void* d) { return DetourAttach(t, d); }, target, detour);
}

bool StreamlineHooks::unhookInterposer()
{
    LOG_FUNC();

    DlssNr::SlBoundaryProbe::Uninstall();

    std::lock_guard<std::mutex> detoursLock(g_detoursTransactionMutex);
    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());

    // Exactly the detours hookInterposer attached, newest first (retoque/hooks/DetourRecord.h). Detaching one that
    // was never attached fails the whole transaction.
    s_interposerHooks.DetachAll([](void** target, void* detour) { return DetourDetach(target, detour); });

    // if (o_logCallback)
    //     DetourDetach(&(PVOID&) o_logCallback, streamlineLogCallback);
    // else if (o_logCallback_sl1)
    //     DetourDetach(&(PVOID&) o_logCallback_sl1, streamlineLogCallback);

    auto detourResult = DetourTransactionCommit();
    s_interposerHooks.Detached(detourResult == NO_ERROR);
    if (detourResult != NO_ERROR)
    {
        LOG_ERROR("DetourTransactionCommit error: {:X}", detourResult);
    }
    else
    {
        o_slInit = nullptr;
        o_slInit_sl1 = nullptr;
        o_slSetTag = nullptr;
        o_slSetTagForFrame = nullptr;
        o_slEvaluateFeature = nullptr;
        o_slSetConstants = nullptr;
        {
            std::scoped_lock lock(slUpgradeMutex);
            o_slUpgradeInterface = nullptr;
        }
        o_slSetTag_sl1 = nullptr;
        o_slSetConstants_interposer_sl1 = nullptr;
        o_slEvaluateFeature_sl1 = nullptr;
        o_logCallback = nullptr;
        o_logCallback_sl1 = nullptr;
        hookedInterposerModule = nullptr;
        hookedInterposerInit = nullptr;
        hookedInterposerPath.clear();
    }
    return detourResult == NO_ERROR;
}

// The image and its detours are gone, nothing to detach
void StreamlineHooks::forgetInterposer()
{
    std::lock_guard<std::mutex> detoursLock(g_detoursTransactionMutex);
    // The image is gone: no trampoline may be detached against its replacement.
    s_interposerHooks.Detached(true);
    o_slInit = nullptr;
    o_slInit_sl1 = nullptr;
    o_slSetTag = nullptr;
    o_slSetTagForFrame = nullptr;
    o_slEvaluateFeature = nullptr;
    o_slSetConstants = nullptr;
    o_slSetTag_sl1 = nullptr;
    o_slSetConstants_interposer_sl1 = nullptr;
    o_slEvaluateFeature_sl1 = nullptr;
    o_slGetNativeInterface = nullptr;
    o_slSetD3DDevice = nullptr;
    {
        std::scoped_lock lock(slUpgradeMutex);
        o_slUpgradeInterface = nullptr;
    }
    o_slGetNewFrameToken = nullptr;
    o_slIsFeatureSupported = nullptr;
    o_slIsFeatureLoaded = nullptr;
    o_slGetFeatureRequirements = nullptr;
    o_slGetFeatureVersion = nullptr;
    o_slGetFeatureFunction = nullptr;
    o_slSetFeatureLoaded = nullptr;
    o_slAllocateResources = nullptr;
    o_slFreeResources = nullptr;
    o_logCallback = nullptr;
    o_logCallback_sl1 = nullptr;
    hookedInterposerModule = nullptr;
    hookedInterposerInit = nullptr;
    hookedInterposerPath.clear();
}

// Call it just after sl.interposer's load or if sl.interposer is already loaded
void StreamlineHooks::hookInterposer(HMODULE slInterposer)
{
    LOG_FUNC();

    if (!slInterposer)
    {
        LOG_WARN("Streamline module in NULL");
        return;
    }

    State::Instance().TrackGameSlModule(slInterposer);

    // One interposer swap at a time (docs/linux-proton/sl-interposer-unhook.md): the record, the originals and the
    // hooked module change together. Never waited for: a caller can be inside DllMain under the loader lock, and the
    // thread holding the swap may need that lock. A second caller meanwhile leaves its interposer unhooked, and says
    // so.
    bool idle = false;
    if (!s_interposerSwap.compare_exchange_strong(idle, true))
    {
        LOG_WARN("Streamline: another sl.interposer is being hooked on another thread; this one is left unhooked");
        return;
    }
    struct SwapDone
    {
        ~SwapDone() { s_interposerSwap.store(false); }
    } swapDone;

    // Interposer needs this or it might end in an infinite loop calling itself
    if (hookedInterposerModule == slInterposer)
    {
        // Same path at the same address is the same layout, so the export can be read
        if (hookedInterposerInit == nullptr || (GetModulePath(slInterposer) == hookedInterposerPath &&
                                                memcmp(hookedInterposerInit, hookedInterposerPatch, kPatchBytes) == 0))
        {
            return;
        }

        LOG_DEBUG("sl.interposer was reloaded without its unload being seen");
        forgetInterposer();
    }

    // Looks like when reading DLL version load methods are called
    // To prevent loops disabling checks for sl.interposer.dll
    auto owner = State::GetOwner();
    State::DisableChecks(owner, "sl.interposer");

    // A second interposer: the first one's hooks come off first. If they cannot, this one is not hooked: hooking it
    // would overwrite the originals the first one's still-attached hooks call.
    if (s_interposerHooks.Size() != 0 && !unhookInterposer())
    {
        LOG_ERROR("Streamline: the previous sl.interposer's hooks could not be removed; this one is left unhooked");
        State::EnableChecks(owner);
        return;
    }

    // After unhookInterposer, it resets hookedInterposerModule
    hookedInterposerModule = slInterposer;

    {
        // Wide on purpose. The A variant returns the path in the process's ANSI codepage while
        // string_to_wstring() decodes UTF-8, so a game installed under a path with non-ASCII characters
        // got a mangled name here, GetFileVersion() failed and sl_version stayed 0.0.0. Every hook below
        // is gated on that number, so none was installed.
        wchar_t dllPath[MAX_PATH] = {};
        GetModuleFileNameW(slInterposer, dllPath, MAX_PATH);

        LOG_TRACE("slInterposer path: {}", wstring_to_string(dllPath));

        version_t sl_version;
        if (!Util::GetFileVersion(dllPath, &sl_version))
            LOG_WARN("Could not read sl.interposer.dll's version, reporting it as 0.0.0");

        State::Instance().streamlineVersion.major = sl_version.major;
        State::Instance().streamlineVersion.minor = sl_version.minor;
        State::Instance().streamlineVersion.patch = sl_version.patch;

        LOG_INFO("Streamline version: {}.{}.{}", sl_version.major, sl_version.minor, sl_version.patch);

        if (sl_version.major >= 2)
        {
            o_slSetTag =
                reinterpret_cast<decltype(&slSetTag)>(KernelBaseProxy::GetProcAddress_()(slInterposer, "slSetTag"));
            o_slSetTagForFrame = reinterpret_cast<decltype(&slSetTagForFrame)>(
                KernelBaseProxy::GetProcAddress_()(slInterposer, "slSetTagForFrame"));
            o_slInit = reinterpret_cast<decltype(&slInit)>(KernelBaseProxy::GetProcAddress_()(slInterposer, "slInit"));
            o_slEvaluateFeature = reinterpret_cast<decltype(&slEvaluateFeature)>(
                KernelBaseProxy::GetProcAddress_()(slInterposer, "slEvaluateFeature"));
            o_slSetConstants = reinterpret_cast<decltype(&slSetConstants)>(
                KernelBaseProxy::GetProcAddress_()(slInterposer, "slSetConstants"));
            o_slGetNativeInterface = reinterpret_cast<decltype(&slGetNativeInterface)>(
                KernelBaseProxy::GetProcAddress_()(slInterposer, "slGetNativeInterface"));
            o_slSetD3DDevice = reinterpret_cast<decltype(&slSetD3DDevice)>(
                KernelBaseProxy::GetProcAddress_()(slInterposer, "slSetD3DDevice"));
            if (nvngxUpgrade())
            {
                std::scoped_lock lock(slUpgradeMutex);
                o_slUpgradeInterface = reinterpret_cast<decltype(&slUpgradeInterface)>(
                    KernelBaseProxy::GetProcAddress_()(slInterposer, "slUpgradeInterface"));
            }
            o_slGetNewFrameToken = reinterpret_cast<decltype(&slGetNewFrameToken)>(
                KernelBaseProxy::GetProcAddress_()(slInterposer, "slGetNewFrameToken")); // Not hooked

            // For making the game think DLSSG is loaded and supported
            // but making SL not actually load the plugin
            o_slIsFeatureSupported = reinterpret_cast<decltype(&slIsFeatureSupported)>(
                KernelBaseProxy::GetProcAddress_()(slInterposer, "slIsFeatureSupported"));
            o_slIsFeatureLoaded = reinterpret_cast<decltype(&slIsFeatureLoaded)>(
                KernelBaseProxy::GetProcAddress_()(slInterposer, "slIsFeatureLoaded"));
            o_slGetFeatureRequirements = reinterpret_cast<decltype(&slGetFeatureRequirements)>(
                KernelBaseProxy::GetProcAddress_()(slInterposer, "slGetFeatureRequirements"));
            o_slGetFeatureVersion = reinterpret_cast<decltype(&slGetFeatureVersion)>(
                KernelBaseProxy::GetProcAddress_()(slInterposer, "slGetFeatureVersion"));
            o_slGetFeatureFunction = reinterpret_cast<decltype(&slGetFeatureFunction)>(
                KernelBaseProxy::GetProcAddress_()(slInterposer, "slGetFeatureFunction"));
            o_slSetFeatureLoaded = reinterpret_cast<decltype(&slSetFeatureLoaded)>(
                KernelBaseProxy::GetProcAddress_()(slInterposer, "slSetFeatureLoaded"));
            o_slAllocateResources = reinterpret_cast<decltype(&slAllocateResources)>(
                KernelBaseProxy::GetProcAddress_()(slInterposer, "slAllocateResources"));
            o_slFreeResources = reinterpret_cast<decltype(&slFreeResources)>(
                KernelBaseProxy::GetProcAddress_()(slInterposer, "slFreeResources"));

            if (o_slInit != nullptr)
            {
                LOG_TRACE("Hooking v2");
                const bool belowAda = MfgUnlock::BelowAdaEligible();
                std::lock_guard<std::mutex> detoursLock(g_detoursTransactionMutex);
                DetourTransactionBegin();
                s_interposerHooks.Begin();
                DetourUpdateThread(GetCurrentThread());

                AttachInterposerHook(&(PVOID&) o_slInit, (PVOID) hkslInit);

                if (o_slEvaluateFeature != nullptr)
                    AttachInterposerHook(&(PVOID&) o_slEvaluateFeature, (PVOID) hkslEvaluateFeature);

                // With NR on, which tags the game sets is recorded (DlssNr_SlTagInventory.h); fixed at hook time.
                const bool nrOn = Config::Instance()->DlssNrEnabled.value_or_default();
                if (nrOn)
                    DlssNr::SlTagInventory::Instance().Arm();

                if (State::Instance().activeFgInput == FGInput::NvngxFG ||
                    State::Instance().activeFgInput == FGInput::DLSSG)
                {
                    if (o_slSetTag != nullptr)
                    {
                        AttachInterposerHook(&(PVOID&) o_slSetTag, (PVOID) hkslSetTag);
                    }

                    if (o_slSetTagForFrame != nullptr)
                    {
                        AttachInterposerHook(&(PVOID&) o_slSetTagForFrame, (PVOID) hkslSetTagForFrame);
                    }

                    if (o_slSetConstants != nullptr)
                        AttachInterposerHook(&(PVOID&) o_slSetConstants, (PVOID) hkslSetConstants);
                }
                else if (nrOn)
                {
                    // Constants carry camera cuts even when the game keeps its own FG provider.
                    if (o_slSetConstants != nullptr)
                        AttachInterposerHook(&(PVOID&) o_slSetConstants, (PVOID) hkslSetConstants);

                    // No Streamline FG input: inventory and optional b1 transport; original tags are forwarded
                    // untouched.
                    if (o_slSetTag != nullptr)
                    {
                        AttachInterposerHook(&(PVOID&) o_slSetTag, (PVOID) hkslSetTagNoteOnly);
                    }

                    if (o_slSetTagForFrame != nullptr)
                    {
                        AttachInterposerHook(&(PVOID&) o_slSetTagForFrame, (PVOID) hkslSetTagForFrameNoteOnly);
                    }
                }
                else if (o_slSetConstants && belowAda)
                {
                    AttachInterposerHook(&(PVOID&) o_slSetConstants, (PVOID) hkslSetConstants);
                }

                if (o_slUpgradeInterface != nullptr)
                    AttachInterposerHook(&(PVOID&) o_slUpgradeInterface, (PVOID) hkslUpgradeInterface);

                if (State::Instance().activeFgInput == FGInput::DLSSG)
                {
                    if (o_slIsFeatureSupported != nullptr)
                        AttachInterposerHook(&(PVOID&) o_slIsFeatureSupported, (PVOID) hkslIsFeatureSupported);

                    if (o_slIsFeatureLoaded != nullptr)
                        AttachInterposerHook(&(PVOID&) o_slIsFeatureLoaded, (PVOID) hkslIsFeatureLoaded);

                    if (o_slGetFeatureRequirements != nullptr)
                        AttachInterposerHook(&(PVOID&) o_slGetFeatureRequirements, (PVOID) hkslGetFeatureRequirements);

                    if (o_slGetFeatureVersion != nullptr)
                        AttachInterposerHook(&(PVOID&) o_slGetFeatureVersion, (PVOID) hkslGetFeatureVersion);

                    if (o_slGetFeatureFunction != nullptr)
                        AttachInterposerHook(&(PVOID&) o_slGetFeatureFunction, (PVOID) hkslGetFeatureFunction);

                    if (o_slSetFeatureLoaded != nullptr)
                        AttachInterposerHook(&(PVOID&) o_slSetFeatureLoaded, (PVOID) hkslSetFeatureLoaded);

                    if (o_slAllocateResources != nullptr)
                        AttachInterposerHook(&(PVOID&) o_slAllocateResources, (PVOID) hkslAllocateResources);

                    if (o_slFreeResources != nullptr)
                        AttachInterposerHook(&(PVOID&) o_slFreeResources, (PVOID) hkslFreeResources);
                }

                // if (o_slGetNativeInterface != nullptr)
                //     DetourAttach(&(PVOID&) o_slGetNativeInterface, hkslGetNativeInterface);

                // if (o_slSetD3DDevice != nullptr)
                //     DetourAttach(&(PVOID&) o_slSetD3DDevice, hkslSetD3DDevice);

                auto detourResult = DetourTransactionCommit();
                s_interposerHooks.Committed(detourResult == NO_ERROR);
                if (detourResult != NO_ERROR)
                {
                    LOG_ERROR("Failed to hook sl.interposer v2: {:X}", detourResult);
                    o_slSetTag = nullptr;
                    o_slSetTagForFrame = nullptr;
                    o_slInit = nullptr;
                    o_slEvaluateFeature = nullptr;
                    o_slAllocateResources = nullptr;
                    o_slSetConstants = nullptr;
                    o_slGetNativeInterface = nullptr;
                    o_slSetD3DDevice = nullptr;
                    {
                        std::scoped_lock lock(slUpgradeMutex);
                        o_slUpgradeInterface = nullptr;
                    }
                    o_slIsFeatureSupported = nullptr;
                    o_slIsFeatureLoaded = nullptr;
                    o_slGetFeatureRequirements = nullptr;
                    o_slGetFeatureVersion = nullptr;
                    o_slGetFeatureFunction = nullptr;
                    o_slSetFeatureLoaded = nullptr;
                }
            }
        }
        else if (sl_version.major == 1)
        {
            o_slInit_sl1 =
                reinterpret_cast<decltype(&sl1::slInit)>(KernelBaseProxy::GetProcAddress_()(slInterposer, "slInit"));
            o_slSetTag_sl1 = reinterpret_cast<decltype(&sl1::slSetTag)>(
                KernelBaseProxy::GetProcAddress_()(slInterposer, "slSetTag"));
            o_slSetConstants_interposer_sl1 = reinterpret_cast<decltype(&sl1::slSetConstants)>(
                KernelBaseProxy::GetProcAddress_()(slInterposer, "slSetConstants"));
            o_slEvaluateFeature_sl1 = reinterpret_cast<decltype(&sl1::slEvaluateFeature)>(
                KernelBaseProxy::GetProcAddress_()(slInterposer, "slEvaluateFeature"));

            LOG_INFO("SL1 exports - slInit: {}, slSetTag: {}, slSetConstants: {}, slEvaluateFeature: {}",
                     o_slInit_sl1 != nullptr, o_slSetTag_sl1 != nullptr, o_slSetConstants_interposer_sl1 != nullptr,
                     o_slEvaluateFeature_sl1 != nullptr);

            if (o_slInit_sl1 || o_slSetTag_sl1 || o_slSetConstants_interposer_sl1 || o_slEvaluateFeature_sl1)
            {
                LOG_TRACE("Hooking v1");
                std::lock_guard<std::mutex> detoursLock(g_detoursTransactionMutex);
                DetourTransactionBegin();
                s_interposerHooks.Begin();
                DetourUpdateThread(GetCurrentThread());

                if (o_slInit_sl1)
                    AttachInterposerHook(&(PVOID&) o_slInit_sl1, (PVOID) hkslInit_sl1);

                if (IsSL1AndFGActive() || Config::Instance()->DlssNrEnabled.value_or_default())
                {
                    if (o_slSetConstants_interposer_sl1)
                        AttachInterposerHook(&(PVOID&) o_slSetConstants_interposer_sl1, (PVOID) hkslSetConstants_sl1);
                }

                if (IsSL1AndFGActive())
                {
                    if (o_slSetTag_sl1)
                        AttachInterposerHook(&(PVOID&) o_slSetTag_sl1, (PVOID) hkslSetTag_sl1);

                    if (o_slEvaluateFeature_sl1)
                        AttachInterposerHook(&(PVOID&) o_slEvaluateFeature_sl1, (PVOID) hkslEvaluateFeature_sl1);
                }

                auto detourResult = DetourTransactionCommit();
                s_interposerHooks.Committed(detourResult == NO_ERROR);
                if (detourResult != NO_ERROR)
                {
                    LOG_ERROR("Failed to hook sl.interposer v1: {:X}", detourResult);
                    o_slInit_sl1 = nullptr;
                    o_slSetTag_sl1 = nullptr;
                    o_slSetConstants_interposer_sl1 = nullptr;
                    o_slEvaluateFeature_sl1 = nullptr;
                }
            }
        }
    }

    DlssNr::SlBoundaryProbe::Install(slInterposer);
    if (o_slInit != nullptr || o_slInit_sl1 != nullptr)
    {
        hookedInterposerInit = KernelBaseProxy::GetProcAddress_()(slInterposer, "slInit");
        hookedInterposerPath = GetModulePath(slInterposer);

        if (hookedInterposerInit != nullptr)
            memcpy(hookedInterposerPatch, hookedInterposerInit, kPatchBytes);
    }

    State::EnableChecks(owner);
}

// SL PLUGINS (sl.dlss, sl.dlss_g, sl.reflex, sl.pcl, sl.common)
//
// Streamline may load several copies of the same plugin, e.g. the game's sl.reflex.dll and then an OTA
// 1B0_E658703.dll, decide that one of them is not allowed (OTA denylist) and FreeLibrary it while it keeps
// using the other one. So every copy gets its own detour slot and stays hooked for as long as it's mapped.
// A slot is released after the module has been unmapped (onModuleFreed / releaseDeadSlots), which never
// writes into the freed (and possibly reused) address range.

const char* StreamlineHooks::pluginName(SlPlugin plugin)
{
    switch (plugin)
    {
    case SlPlugin::Dlss:
        return "sl.dlss";
    case SlPlugin::Dlssg:
        return "sl.dlss_g";
    case SlPlugin::LocalDlssg:
        return "local sl.dlss_g";
    case SlPlugin::Reflex:
        return "sl.reflex";
    case SlPlugin::Pcl:
        return "sl.pcl";
    case SlPlugin::Common:
        return "sl.common";
    case SlPlugin::Dlssd:
        return "sl.dlss_d";
    default:
        return "unknown";
    }
}

std::mutex& StreamlineHooks::pluginMutex(SlPlugin plugin)
{
    switch (plugin)
    {
    case SlPlugin::Dlss:
        return mutexHookDlss;
    case SlPlugin::Dlssg:
        return mutexHookDlssg;
    case SlPlugin::LocalDlssg:
        return mutexHookLocalDlssg;
    case SlPlugin::Reflex:
        return mutexHookReflex;
    case SlPlugin::Pcl:
        return mutexHookPcl;
    case SlPlugin::Dlssd:
        return mutexHookDlssd;
    case SlPlugin::Common:
    default:
        return mutexHookCommon;
    }
}

HMODULE& StreamlineHooks::activePluginModule(SlPlugin plugin)
{
    switch (plugin)
    {
    case SlPlugin::Dlss:
        return hookedDlssModule;
    case SlPlugin::Dlssg:
        return hookedDlssgModule;
    case SlPlugin::LocalDlssg:
        return hookedLocalDlssgModule;
    case SlPlugin::Reflex:
        return hookedReflexModule;
    case SlPlugin::Pcl:
        return hookedPclModule;
    case SlPlugin::Dlssd:
        return hookedDlssdModule;
    case SlPlugin::Common:
    default:
        return hookedCommonModule;
    }
}

template <StreamlineHooks::SlPlugin P, size_t I> void* StreamlineHooks::slotGetPluginFunction(const char* functionName)
{
    const auto& slot = pluginSlots[(size_t) P][I];
    auto original = slot.original;

    // Can't happen while the module is mapped, but don't crash if it somehow does
    if (original == nullptr)
        return nullptr;

    return dispatchGetPluginFunction(P, original, functionName, _ReturnAddress(),
                                     slot.shared.load(std::memory_order_acquire));
}

void* StreamlineHooks::dispatchGetPluginFunction(SlPlugin plugin, PFN_slGetPluginFunction original,
                                                 const char* functionName, void* caller, bool shared)
{
    if (functionName == nullptr)
        return original(functionName);

    // OptiScaler must not cache the game's callbacks or run its per-game policy, even if the
    // game loaded the exact same DLL first. Only its own DLSS-G replacement policy is applicable.
    if (StreamlineProxy::IsOwnCallOnCurrentThread())
    {
        if ((plugin == SlPlugin::Dlssg || plugin == SlPlugin::LocalDlssg) &&
            State::Instance().activeFgOutput == FGOutput::DLSSG)
        {
            return hklocal_dlssg_slGetPluginFunction(original, functionName, caller);
        }

        return original(functionName);
    }

    switch (plugin)
    {
    case SlPlugin::Dlss:
        return hkdlss_slGetPluginFunction(original, functionName, caller);
    case SlPlugin::Dlssg:
        return hkdlssg_slGetPluginFunction(original, functionName, caller);
    case SlPlugin::LocalDlssg:
        if (shared)
            return hkdlssg_slGetPluginFunction(original, functionName, caller);
        return hklocal_dlssg_slGetPluginFunction(original, functionName, caller);
    case SlPlugin::Reflex:
        return hkreflex_slGetPluginFunction(original, functionName, caller);
    case SlPlugin::Pcl:
        return hkpcl_slGetPluginFunction(original, functionName, caller);
    case SlPlugin::Common:
        return hkcommon_slGetPluginFunction(original, functionName, caller);
    case SlPlugin::Dlssd:
        return hkdlssd_slGetPluginFunction(original, functionName, caller);
    default:
        return original(functionName);
    }
}

StreamlineHooks::PFN_slGetPluginFunction StreamlineHooks::slotDetour(SlPlugin plugin, size_t index)
{
    static_assert(kMaxPluginInstances == 4, "Update the detour table below");
    static_assert((size_t) SlPlugin::Count == 7, "Update the detour table below");

    using PFN = PFN_slGetPluginFunction;
    static const PFN table[(size_t) SlPlugin::Count][kMaxPluginInstances] = {
        { &slotGetPluginFunction<SlPlugin::Dlss, 0>, &slotGetPluginFunction<SlPlugin::Dlss, 1>,
          &slotGetPluginFunction<SlPlugin::Dlss, 2>, &slotGetPluginFunction<SlPlugin::Dlss, 3> },
        { &slotGetPluginFunction<SlPlugin::Dlssg, 0>, &slotGetPluginFunction<SlPlugin::Dlssg, 1>,
          &slotGetPluginFunction<SlPlugin::Dlssg, 2>, &slotGetPluginFunction<SlPlugin::Dlssg, 3> },
        { &slotGetPluginFunction<SlPlugin::LocalDlssg, 0>, &slotGetPluginFunction<SlPlugin::LocalDlssg, 1>,
          &slotGetPluginFunction<SlPlugin::LocalDlssg, 2>, &slotGetPluginFunction<SlPlugin::LocalDlssg, 3> },
        { &slotGetPluginFunction<SlPlugin::Reflex, 0>, &slotGetPluginFunction<SlPlugin::Reflex, 1>,
          &slotGetPluginFunction<SlPlugin::Reflex, 2>, &slotGetPluginFunction<SlPlugin::Reflex, 3> },
        { &slotGetPluginFunction<SlPlugin::Pcl, 0>, &slotGetPluginFunction<SlPlugin::Pcl, 1>,
          &slotGetPluginFunction<SlPlugin::Pcl, 2>, &slotGetPluginFunction<SlPlugin::Pcl, 3> },
        { &slotGetPluginFunction<SlPlugin::Common, 0>, &slotGetPluginFunction<SlPlugin::Common, 1>,
          &slotGetPluginFunction<SlPlugin::Common, 2>, &slotGetPluginFunction<SlPlugin::Common, 3> },
        { &slotGetPluginFunction<SlPlugin::Dlssd, 0>, &slotGetPluginFunction<SlPlugin::Dlssd, 1>,
          &slotGetPluginFunction<SlPlugin::Dlssd, 2>, &slotGetPluginFunction<SlPlugin::Dlssd, 3> },
    };

    return table[(size_t) plugin][index];
}

// Module still mapped at the same base, same file, and our patch is still in place
// (a freed + reloaded copy of the same dll at the same base would have fresh, unpatched code)
bool StreamlineHooks::isSlotAlive(const PluginHookSlot& slot)
{
    if (slot.module == nullptr || slot.target == nullptr || slot.path.empty())
        return false;

    const auto current = GetMappedPath(slot.module.load(std::memory_order_acquire));
    if (current.empty() || _wcsicmp(current.c_str(), slot.path.c_str()) != 0)
        return false;

    // Safe to read, the module checked above is mapped
    return memcmp(slot.target, slot.patchBytes, kPatchBytes) == 0;
}

// Plugin provided function pointers that point into the module that is gone
void StreamlineHooks::clearPluginPointersInRange(uintptr_t base, size_t size)
{
    if (base == 0 || size == 0)
        return;

    auto clear = [base, size](auto& ptr, const char* name)
    {
        const auto address = reinterpret_cast<uintptr_t>(ptr);
        if (ptr != nullptr && address >= base && address < base + size)
        {
            LOG_DEBUG("Clearing {}, it pointed into an unloaded plugin", name);
            ptr = nullptr;
        }
    };

    clear(o_dlss_slOnPluginLoad, "o_dlss_slOnPluginLoad");
    clear(o_slDLSSGetOptimalSettings, "o_slDLSSGetOptimalSettings");

    clear(o_dlssd_slOnPluginLoad, "o_dlssd_slOnPluginLoad");

    clear(o_dlssg_slOnPluginLoad, "o_dlssg_slOnPluginLoad");
    clear(o_dlssg_slGetPluginJSONConfig_sl1, "o_dlssg_slGetPluginJSONConfig_sl1");
    clear(o_slDLSSGSetOptions, "o_slDLSSGSetOptions");
    clear(o_slDLSSGGetState, "o_slDLSSGGetState");

    clear(o_local_dlssg_slOnPluginLoad, "o_local_dlssg_slOnPluginLoad");

    clear(o_reflex_slOnPluginLoad, "o_reflex_slOnPluginLoad");
    clear(o_reflex_slSetConstants_sl1, "o_reflex_slSetConstants_sl1");
    clear(o_slReflexSetOptions, "o_slReflexSetOptions");
    clear(o_slReflexSleep, "o_slReflexSleep");

    clear(o_pcl_slOnPluginLoad, "o_pcl_slOnPluginLoad");
    clear(o_slPCLSetMarker, "o_slPCLSetMarker");

    clear(o_common_slOnPluginLoad, "o_common_slOnPluginLoad");
    clear(systemCaps, "systemCaps");
    clear(systemCapsSl15, "systemCapsSl15");
    clear(o_common_slSetParameters_sl1, "o_common_slSetParameters_sl1");
    clear(o_common_slHookVkAfterPresent, "o_common_slHookVkAfterPresent");
}

// Caller holds pluginMutex(plugin) (and both DLSS-G mutexes for Dlssg/LocalDlssg)
void StreamlineHooks::releaseSlot(SlPlugin plugin, size_t index)
{
    auto& slot = pluginSlots[(size_t) plugin][index];

    const auto releasedModule = slot.module.load(std::memory_order_acquire);
    if (releasedModule == nullptr)
        return;

    if (!isSlotAlive(slot))
    {
        // Never touch the memory, it's gone or belongs to another image now
        LOG_DEBUG("{} at {:X} is no longer loaded, releasing its hook slot", pluginName(plugin),
                  (size_t) releasedModule);

        clearPluginPointersInRange(reinterpret_cast<uintptr_t>(releasedModule), slot.imageSize);
    }

    const bool wasShared = slot.shared.exchange(false, std::memory_order_acq_rel);

    slot.module.store(nullptr, std::memory_order_release);
    slot.original = nullptr;
    slot.target = nullptr;
    slot.imageSize = 0;
    slot.path.clear();
    memset(slot.patchBytes, 0, sizeof(slot.patchBytes));

    auto updateActive = [releasedModule](SlPlugin targetPlugin)
    {
        auto& active = activePluginModule(targetPlugin);
        if (active != releasedModule)
            return;

        active = nullptr;

        for (const auto& other : pluginSlots[(size_t) targetPlugin])
        {
            if (other.module != nullptr)
            {
                active = other.module;
                return;
            }
        }

        if (const auto peer = dlssgPeer(targetPlugin); peer != SlPlugin::Count)
        {
            for (const auto& other : pluginSlots[(size_t) peer])
            {
                if (other.module != nullptr && other.shared.load(std::memory_order_acquire))
                {
                    active = other.module;
                    return;
                }
            }
        }
    };

    // Point "active" module to another live copy, if any
    updateActive(plugin);

    if (wasShared)
    {
        if (const auto peer = dlssgPeer(plugin); peer != SlPlugin::Count)
            updateActive(peer);
    }
}

// Caller holds pluginMutex(plugin)
void StreamlineHooks::releaseDeadSlots(SlPlugin plugin)
{
    for (size_t i = 0; i < kMaxPluginInstances; i++)
    {
        const auto& slot = pluginSlots[(size_t) plugin][i];

        if (slot.module != nullptr && !isSlotAlive(slot))
            releaseSlot(plugin, i);
    }
}

// Caller holds pluginMutex(plugin) (and both DLSS-G mutexes for Dlssg/LocalDlssg)
void StreamlineHooks::hookPlugin(SlPlugin plugin, HMODULE module)
{
    const auto name = pluginName(plugin);

    if (module == nullptr)
    {
        LOG_WARN("{} module is NULL", name);
        return;
    }

    // Record game use even if all slots are occupied or attaching a hook fails.
    if (plugin != SlPlugin::LocalDlssg)
        State::Instance().TrackGameSlModule(module);

    // Drop copies that Streamline already unloaded (e.g. a rejected OTA plugin)
    releaseDeadSlots(plugin);

    const auto peer = dlssgPeer(plugin);
    if (peer != SlPlugin::Count)
        releaseDeadSlots(peer);

    auto& slots = pluginSlots[(size_t) plugin];

    for (auto& slot : slots)
    {
        if (slot.module == module)
        {
            LOG_TRACE("{} at {:X} is already hooked", name, (size_t) module);
            activePluginModule(plugin) = module;
            return;
        }
    }

    // Never attach a second detour onto the same sl.dlss_g module: overwriting the target prologue
    // invalidates the first slot's patchBytes and breaks isSlotAlive()/slGetPluginFunction.
    if (peer != SlPlugin::Count)
    {
        for (auto& peerSlot : pluginSlots[(size_t) peer])
        {
            if (peerSlot.module == module)
            {
                peerSlot.shared.store(true, std::memory_order_release);
                activePluginModule(plugin) = module;
                LOG_TRACE("{} at {:X} is already hooked as {}, sharing hook slot", name, (size_t) module,
                          pluginName(peer));
                return;
            }
        }
    }

    auto target = reinterpret_cast<PFN_slGetPluginFunction>(FindExport(module, "slGetPluginFunction"));

    if (target == nullptr)
    {
        LOG_WARN("{} at {:X} has no slGetPluginFunction", name, (size_t) module);
        return;
    }

    size_t index = kMaxPluginInstances;
    for (size_t i = 0; i < kMaxPluginInstances; i++)
    {
        if (slots[i].module == nullptr)
        {
            index = i;
            break;
        }
    }

    if (index == kMaxPluginInstances)
    {
        LOG_ERROR("No free hook slot for {} at {:X}, {} copies are already loaded", name, (size_t) module,
                  kMaxPluginInstances);
        return;
    }

    auto& slot = slots[index];
    slot.original = target;

    LOG_TRACE("Hooking slGetPluginFunction in {} (slot {})", name, index);

    std::lock_guard<std::mutex> detoursLock(g_detoursTransactionMutex);
    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    DetourAttach(&(PVOID&) slot.original, (PVOID) slotDetour(plugin, index));

    if (auto r = DetourTransactionCommit(); r != NO_ERROR)
    {
        LOG_ERROR("Failed to hook {}: {:X}", name, r);
        slot.original = nullptr;
        return;
    }

    size_t imageSize = 0;
    {
        auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(module);
        if (dos->e_magic == IMAGE_DOS_SIGNATURE)
        {
            auto nt =
                reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const uint8_t*>(module) + dos->e_lfanew);
            if (nt->Signature == IMAGE_NT_SIGNATURE)
                imageSize = nt->OptionalHeader.SizeOfImage;
        }
    }

    slot.target = reinterpret_cast<void*>(target);
    slot.imageSize = imageSize;
    slot.path = GetMappedPath(module);
    slot.shared.store(false, std::memory_order_release);
    memcpy(slot.patchBytes, slot.target, kPatchBytes);
    slot.module.store(module, std::memory_order_release);

    activePluginModule(plugin) = module;

    LOG_TRACE("Hooked {} at {:X} (slot {}): {}", name, (size_t) module, index, wstring_to_string(slot.path));
}

bool StreamlineHooks::isPluginHooked(SlPlugin plugin)
{
    for (const auto& slot : pluginSlots[(size_t) plugin])
    {
        if (slot.module != nullptr)
            return true;
    }

    if (const auto peer = dlssgPeer(plugin); peer != SlPlugin::Count)
    {
        for (const auto& slot : pluginSlots[(size_t) peer])
        {
            if (slot.module != nullptr && slot.shared.load(std::memory_order_acquire))
                return true;
        }
    }

    return false;
}

void StreamlineHooks::onModuleFreed(PVOID module)
{
    if (module == nullptr)
        return;

    // A reload at the same address has to be hooked again
    if ((HMODULE) module == hookedInterposerModule && GetModulePath(hookedInterposerModule).empty())
    {
        LOG_DEBUG("sl.interposer unloaded");
        forgetInterposer();
    }

    for (size_t p = 0; p < (size_t) SlPlugin::Count; p++)
    {
        const auto plugin = (SlPlugin) p;

        // Cheap pre-check without the lock, worst case we miss it here and releaseDeadSlots catches it later
        bool ours = false;
        for (const auto& slot : pluginSlots[p])
        {
            if (slot.module == (HMODULE) module)
            {
                ours = true;
                break;
            }
        }

        if (!ours)
            continue;

        // try_lock: never block here, FreeLibrary can be called from places we don't control.
        // If it's busy, the hook call holding it will release dead slots itself.
        if (dlssgPeer(plugin) != SlPlugin::Count)
        {
            // Lock in the same order as LibraryLoad_Hooks (Dlssg, then LocalDlssg)
            std::unique_lock lockDlssg(mutexHookDlssg, std::try_to_lock);
            std::unique_lock lockLocalDlssg(mutexHookLocalDlssg, std::try_to_lock);
            if (!lockDlssg.owns_lock() || !lockLocalDlssg.owns_lock())
                continue;

            releaseDeadSlots(plugin);
            continue;
        }

        std::unique_lock lock(pluginMutex(plugin), std::try_to_lock);
        if (!lock.owns_lock())
            continue;

        releaseDeadSlots(plugin);
    }
}

// SL DLSS

void StreamlineHooks::hookDlss(HMODULE slDlss)
{
    LOG_FUNC();
    hookPlugin(SlPlugin::Dlss, slDlss);
}

// SL DLSSD

void StreamlineHooks::hookDlssd(HMODULE slDlssd)
{
    LOG_FUNC();
    hookPlugin(SlPlugin::Dlssd, slDlssd);
}

// SL DLSSG

void StreamlineHooks::hookDlssg(HMODULE slDlssg)
{
    LOG_FUNC();
    hookPlugin(SlPlugin::Dlssg, slDlssg);
}

// Local SL DLSSG

void StreamlineHooks::hookLocalDlssg(HMODULE slDlssg)
{
    LOG_FUNC();
    hookPlugin(SlPlugin::LocalDlssg, slDlssg);
}

// SL REFLEX

void StreamlineHooks::hookReflex(HMODULE slReflex)
{
    LOG_FUNC();
    hookPlugin(SlPlugin::Reflex, slReflex);
}

// SL PCL

void StreamlineHooks::hookPcl(HMODULE slPcl)
{
    LOG_FUNC();
    hookPlugin(SlPlugin::Pcl, slPcl);
}

// SL COMMON

void StreamlineHooks::hookCommon(HMODULE slCommon)
{
    LOG_FUNC();
    hookPlugin(SlPlugin::Common, slCommon);
}

bool StreamlineHooks::isInterposerHooked() { return o_slInit != nullptr || o_slInit_sl1 != nullptr; }

bool StreamlineHooks::isDlssHooked() { return isPluginHooked(SlPlugin::Dlss); }

bool StreamlineHooks::isDlssdHooked() { return isPluginHooked(SlPlugin::Dlssd); }

bool StreamlineHooks::isDlssgHooked() { return isPluginHooked(SlPlugin::Dlssg); }

bool StreamlineHooks::isLocalDlssgHooked() { return isPluginHooked(SlPlugin::LocalDlssg); }

bool StreamlineHooks::isCommonHooked() { return isPluginHooked(SlPlugin::Common); }

bool StreamlineHooks::isPclHooked() { return isPluginHooked(SlPlugin::Pcl); }

bool StreamlineHooks::isReflexHooked() { return isPluginHooked(SlPlugin::Reflex); }
