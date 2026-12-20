#pragma once

#include "DlssNr_PeScan.h"

#include <filesystem>
#include <optional>
#include <string>

namespace DlssNr::NgxInfo
{
// Record the loader route and model together: model 310.8.0.0 can fault in D3D12 when the
// 616.64 driver loader routes feature 18 to nvngx_dlssnr.dll (docs/dlssnr/design/ngx-driver-616.md).
struct Snapshot
{
    std::filesystem::path loaderPath; // the _nvngx.dll the NGX proxy loaded; empty if none
    uint16_t loaderVersion[4] {};     // its file version, all zero when unreadable
    PeScan::Feature18Route route = PeScan::Feature18Route::Unknown;
    std::filesystem::path modelPath;   // the nvngx_dlssnr.dll NR is about to use
    uint16_t modelVersion[4] {};       //
    unsigned long long modelBytes = 0; //
    std::filesystem::path loadedModel; // a module named nvngx_dlssnr.dll already in the process, if any
};

// Reads the loaded loader image and the model file. Cheap: an in-memory scan of the loader, a file
// version and a size. Logs the result once per distinct model path.
const Snapshot& Describe(const std::filesystem::path& modelPath);

// What Describe found for this path, if it has run for it: a lookup that describes, adds and logs nothing. For the NR
// panel's diagnostic export (docs/dlssnr/design/diagnostic-export.md), which must not be the first to describe a path:
// Describe keeps its first answer, and LoaderRouteKnownToFault decides from it.
std::optional<Snapshot> Described(const std::filesystem::path& modelPath);

// "616.64" from a loader file version 32.0.16.1664 (NVIDIA's numbering: the last five digits of the
// third and fourth fields). Empty when the version does not have that shape.
//
// Under Proton this identifies the Wine loader's Windows-branch build, not the Linux driver.
// It is the loader that selects the feature-18 route.
std::string DriverFromLoaderVersion(const uint16_t version[4]);

// Whether creating feature 18 through the loader -- DlssNr_Proxy, [DlssNr] UseProxy -- is the pairing
// dlss5-bridge measured faulting. The forwarder and the direct runtime call the model themselves and
// never take that route, so they do not ask.
bool LoaderRouteKnownToFault(const std::filesystem::path& modelPath);

// nvngx_dlssnr.dll beside OptiScaler, else beside the executable: the host's own search order.
std::optional<std::filesystem::path> FindModel();
} // namespace DlssNr::NgxInfo
