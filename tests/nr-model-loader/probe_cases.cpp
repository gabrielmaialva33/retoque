#include "pch.h"

#include "probe_fakes.h"

namespace DlssNr::Dx12Internal
{
NrState g_nr;
std::mutex g_nrMutex;
std::filesystem::path g_dllDir = "fixture";
bool EnsureForwarder()
{
    ++calls.ensures;
    // The caller must hold the same mutex. A second thread can safely test its ownership.
    bool acquired = true;
    std::thread observer(
        [&]
        {
            acquired = g_nrMutex.try_lock();
            if (acquired)
                g_nrMutex.unlock();
        });
    observer.join();
    assert(!acquired);
    g_nr.forwarder = calls.direct ? nullptr : reinterpret_cast<void*>(1);
    return !calls.ensureFails;
}
const char* NgxResultName(unsigned int) { return "fixture"; }
} // namespace DlssNr::Dx12Internal

static int Probe(const wchar_t*)
{
    ++calls.probes;
    return calls.incomplete ? 7 : 15;
}
static int Requirements(const wchar_t*, void* adapter, unsigned* supported, unsigned* arch, unsigned* os)
{
    ++calls.requirements;
    assert(adapter == &gameAdapter && !calls.gameReleased);
    *supported = calls.unsupported ? 4 : 0;
    *arch = *os = 1;
    return calls.requirementsFail ? -1 : 1;
}
static int Init(const wchar_t*, const wchar_t*, void* device, int appId, int* attempt, int* results)
{
    ++calls.inits;
    assert(device != nullptr && appId == 0x15);
    *attempt = 1;
    results[0] = calls.initOutdated ? static_cast<int>(DlssNr::DriverGate::kNgxResultOutOfDate) : 1;
    return results[0];
}
void* GetProcAddress(void* module, const char* name)
{
    assert(module != nullptr);
    ++calls.symbols;
    if (calls.missingExports)
        return nullptr;
    if (std::string_view(name) == "dlssnr_d3d11_probe")
        return reinterpret_cast<void*>(&Probe);
    if (std::string_view(name) == "dlssnr_d3d11_init")
        return reinterpret_cast<void*>(&Init);
    assert(std::string_view(name) == "dlssnr_d3d11_requirements");
    return calls.noRequirements ? nullptr : reinterpret_cast<void*>(&Requirements);
}

int main(int argc, char** argv)
{
    assert(argc == 2);
    const std::string_view mode = argv[1];
    IUnknown device;
    // Neither null nor default-off consumes the once flag or touches the loader/COM/model.
    DlssNr::ProbeD3D11(nullptr);
    DlssNr::ProbeD3D11(&device);
    assert(calls.ensures == 0 && calls.symbols == 0 && calls.queried == 0);
    Config::Instance()->DlssNrProbeD3D11.value = true;
    calls.direct = mode == "direct";
    calls.ensureFails = mode == "ensure-fails";
    calls.missingExports = mode == "no-exports";
    calls.missingSnippet = mode == "no-snippet";
    calls.queryFails = mode == "query-fails";
    calls.adapterFails = mode == "adapter-fails";
    calls.descFails = mode == "desc-fails";
    calls.unsupportedGpu = mode == "gtx";
    calls.noRequirements = mode == "no-requirements";
    calls.unsupported = mode == "unsupported";
    calls.requirementsFail = mode == "requirements-fail";
    calls.initOutdated = mode == "old-driver";
    calls.incomplete = mode == "incomplete";
    const bool blocked = mode == "blocked";
    if (blocked)
        DlssNr::DriverGate::Publish(DlssNr::DriverGate::Verdict::TooOld, 57688);
    DlssNr::ProbeD3D11(&device);
    const bool noAdapter = blocked || calls.queryFails || calls.adapterFails;
    const bool noLoader = noAdapter || calls.descFails || calls.unsupportedGpu;
    assert(calls.ensures == (noLoader ? 0 : 1));
    const bool early = noLoader || calls.direct || calls.ensureFails || calls.missingExports || calls.missingSnippet ||
                       calls.noRequirements;
    if (noLoader || calls.direct || calls.ensureFails)
        assert(calls.symbols == 0);
    assert(calls.probes == (early ? 0 : 1));
    assert(calls.requirements == (early ? 0 : 1));
    assert(calls.inits == (early || calls.incomplete || calls.unsupported || calls.requirementsFail ? 0 : 1));
    if (calls.noRequirements || calls.missingExports)
    {
        const char* missing = calls.noRequirements ? "dlssnr_d3d11_requirements" : "dlssnr_d3d11_probe";
        assert(calls.warning.find(missing) != std::string::npos);
        assert(calls.warning.find("nvngx.dll_dlssnr.dll") != std::string::npos);
    }
    assert(calls.dxgiReleased == (blocked || calls.queryFails ? 0 : 1));
    assert(calls.gameReleased == (noAdapter ? 0 : 1));
    assert(DlssNr::DriverGate::Refuses() == (blocked || calls.initOutdated));
    const auto symbols = calls.symbols;
    const auto queried = calls.queried;
    DlssNr::ProbeD3D11(&device);
    assert(calls.queried == queried && calls.symbols == symbols); // failures are one-shot too

    // The bridge choice shares the same identity lookup, without probing, loading or latching.
    assert(!DlssNr::CanBridgeDx11(nullptr));
    assert(DlssNr::CanBridgeDx11(&device) == !(noLoader || calls.initOutdated));
    assert(calls.queried == queried + 1 && calls.symbols == symbols);
    assert(calls.dxgiReleased == (calls.queryFails ? 0 : blocked ? 1 : 2));
    assert(calls.gameReleased == (calls.queryFails || calls.adapterFails ? 0 : blocked ? 1 : 2));
}
