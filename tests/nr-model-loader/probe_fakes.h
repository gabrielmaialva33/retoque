#pragma once
// Probe control-flow fixture. No Windows loader, COM object or model is executed.
#include <dlssnr/DlssNr_DriverGate.h>
#include <gpu/NrHardware.h>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <filesystem>
#include <format>
#include <memory>
#include <mutex>
#include <thread>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <cstdio>

#define LOG_INFO(...) ((void) 0)
#define LOG_WARN(...) (calls.warning = std::format(__VA_ARGS__))
#define IID_PPV_ARGS(p) (p)
#define SUCCEEDED(hr) ((hr) >= 0)
#define FAILED(hr) ((hr) < 0)

struct OptionalBool
{
    bool value = false;
    bool value_or_default() const { return value; }
};
struct Config
{
    OptionalBool DlssNrProbeD3D11;
    static Config* Instance()
    {
        static Config cfg;
        return &cfg;
    }
};
struct State
{
    std::wstring NVNGX_ApplicationDataPath = L"fixture";
    static State& Instance()
    {
        static State state;
        return state;
    }
};

struct Counters
{
    std::string warning;
    int ensures = 0, symbols = 0, probes = 0, requirements = 0, inits = 0;
    int queried = 0, dxgiReleased = 0, gameReleased = 0;
    bool direct = false, ensureFails = false, missingExports = false, missingSnippet = false;
    bool queryFails = false, adapterFails = false, incomplete = false;
    bool descFails = false, unsupportedGpu = false, noRequirements = false, unsupported = false;
    bool requirementsFail = false, initOutdated = false;
};
inline Counters calls;
struct DXGI_ADAPTER_DESC
{
    unsigned VendorId = 0, DeviceId = 0, AdapterLuid = 0;
};
struct IDXGIAdapter
{
    int GetDesc(DXGI_ADAPTER_DESC* d)
    {
        if (calls.descFails)
            return -1;
        d->VendorId = 0x10de;
        d->DeviceId = 1;
        d->AdapterLuid = 1337;
        return 0;
    }
    void Release() { ++calls.gameReleased; }
};
inline IDXGIAdapter gameAdapter;
struct IDXGIDevice
{
    int GetAdapter(IDXGIAdapter** out)
    {
        *out = calls.adapterFails ? nullptr : &gameAdapter;
        return calls.adapterFails ? -1 : 0;
    }
    void Release() { ++calls.dxgiReleased; }
};
inline IDXGIDevice dxgi;
struct IUnknown
{
    int QueryInterface(IDXGIDevice** out)
    {
        ++calls.queried;
        *out = calls.queryFails ? nullptr : &dxgi;
        return calls.queryFails ? -1 : 0;
    }
};
using ID3D11Device = IUnknown;
namespace DlssNr
{
struct RenderAdapter
{
    float automatic;
    const char* refusal;
    const char* Activate() const { return DriverGate::Refuses() ? DriverGate::Reason() : refusal; }
};
inline RenderAdapter ResolveAdapter(unsigned luid)
{
    assert(luid == 1337);
    return { 0.5f, calls.unsupportedGpu ? "not RTX" : nullptr };
}
bool CanBridgeDx11(ID3D11Device* device);
} // namespace DlssNr
namespace Util
{
inline std::filesystem::path ExePath() { return "fixture/game.exe"; }
inline std::optional<std::filesystem::path> FindFilePath(const std::filesystem::path&, const char*)
{
    if (calls.missingSnippet)
        return std::nullopt;
    return "fixture/model.dll";
}
} // namespace Util
// [DlssNr] ModelFile at auto: the search the probe has always made (retoque/dlssnr/DlssNr_ModelFile.cpp; the rule and
// its other answers are tests/nr-model-file's).
namespace DlssNr::ModelFile
{
inline std::optional<std::filesystem::path> Find(const std::filesystem::path& siteFolder)
{
    auto snippet = Util::FindFilePath(siteFolder, "nvngx_dlssnr.dll");
    if (!snippet.has_value())
        snippet = Util::FindFilePath(Util::ExePath().remove_filename(), "nvngx_dlssnr.dll");
    return snippet;
}
} // namespace DlssNr::ModelFile
namespace DlssNr::Dx12Internal
{
struct NrState
{
    void* forwarder = nullptr;
};
extern NrState g_nr;
extern std::mutex g_nrMutex;
extern std::filesystem::path g_dllDir;
bool EnsureForwarder();
const char* NgxResultName(unsigned int);
} // namespace DlssNr::Dx12Internal
void* GetProcAddress(void* module, const char* name);
namespace DlssNr
{
void ProbeD3D11(void* device);
}
