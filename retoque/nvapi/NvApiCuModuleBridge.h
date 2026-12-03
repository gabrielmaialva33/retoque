#pragma once

// Linux/vkd3d-proton D3D12 CUDA-module bridge for DLSS-G. Ported from
// ShyVortex/OptiScaler-NR-PreSR-MFG commits bfa82319, 1f34429a, 1e125a41 and 3044fed1 (GPL-3.0);
// the kernel retargeting is adapted from dniminenn/dlssg-open (MIT, Licenses/dlssg-open_LICENSE.md).
// See docs/linux-proton/cumodule-bridge-20261203.md for the Retoque differences, the coexistence
// contracts and why the default is off.

namespace NvApiCuModuleBridge
{

// Called from NvApiHooks::hkNvAPI_QueryInterface. realInterface is the function the NVAPI in use
// (the Windows driver, or dxvk-nvapi under Proton) answered for interfaceId, nullptr when it has
// none. Returns the function pointer the hook must hand to the caller instead -- the CuModule
// bridge entry point, or the retarget wrapper for the Cubin calls -- or nullptr to leave the
// answer unchanged. Never widens the environment gates: off by default ([DLSSG]
// LinuxCuModuleBridge=auto), on Windows, on non-NVIDIA GPUs and wherever the real NVAPI already
// answers a CUDA-module call. callers still run the result through DlssNr::KernelProfile::WrapNvapi,
// so the NR kernel profiler keeps working over whichever function is used.
void* TryResolveInterface(unsigned int interfaceId, void* realInterface);

} // namespace NvApiCuModuleBridge
