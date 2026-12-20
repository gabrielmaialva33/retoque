#!/usr/bin/env python3
"""Exercise the production sm86 coexistence decisions on the host, without any mod files."""
from pathlib import Path
import re
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
FLAGS = ["g++", "-std=c++20", "-Wall", "-Wextra", "-Werror", "-g", "-fsanitize=address,undefined",
         "-fno-omit-frame-pointer", "-I", str(ROOT / "retoque"), "-I", str(ROOT / "external/nvngx_dlss_sdk")]


def section(text, first, after):
    start = text.index(first)
    return text[start:text.index(after, start)]


def exercise(name, source, mutants):
    with tempfile.TemporaryDirectory(prefix="retoque-sm86-") as tmp:
        folder = Path(tmp)
        binary = folder / name
        for index, (old, new, expected) in enumerate([(None, None, None), *mutants]):
            if old and source.count(old) != 1:
                raise SystemExit(f"Mutation no longer applies: {old}")
            (folder / f"{name}.inc").write_text(source.replace(old, new) if old else source)
            subprocess.run([*FLAGS, "-I", tmp, str(HERE / f"{name}.cpp"), "-o", str(binary)], check=True)
            result = subprocess.run([binary, folder / str(index)], capture_output=True, text=True)
            if expected:
                if result.returncode != 1 or f"FAIL: {expected}" not in result.stderr:
                    raise SystemExit(f"Mutant not rejected by {expected}: {result.stderr}")
            elif result.returncode:
                raise SystemExit(result.stderr)
    print(f"PASS: {name} and {len(mutants)} rejected mutant(s)")


util = (ROOT / "OptiScaler/Util.cpp").read_text()
search = section(util, "bool Util::IsSubpath(", "int Util::GetActiveRefreshRate(")
exercise("search", search, [
    ("if (!UnrealDlssSearch::IsPrivateProviderFolder(entry.path().filename()))", "if (true)",
     "private runtimes alone are not game providers"),
])

dx12 = (ROOT / "OptiScaler/inputs/NVNGX_DLSS_Dx12.cpp").read_text()
evaluate = dx12[dx12.index("NVSDK_NGX_API NVSDK_NGX_Result NVSDK_NGX_D3D12_EvaluateFeature("):]
alloc = (ROOT / "OptiScaler/NVNGX_Parameter.h").read_text()
glue = (ROOT / "retoque/framegen/dlssg/Sm86Coexistence.cpp").read_text()
# Stop at the point where the old implementation allocates a synthetic handle. Keep the
# actual outer registration so an early return that loses the RR tag cannot pass.
route = section(alloc, "namespace NGX_AllocTypes", "} // namespace NGX_AllocTypes") + "}\n"
route += section(dx12, "struct Dx12FeatureTag", "static ID3D12Device* D3D12Device")
route += glue[glue.index("namespace Retoque::Sm86"):]
route += section(dx12, "static NVSDK_NGX_Result TryCreateOptiFeature(", "    const uint32_t handleId = IFeature::")
route += """
    return Wrapped(InCmdList, InFeatureID, InParameters, OutHandle, cfg);
}
NVSDK_NGX_Result Create(ID3D12GraphicsCommandList* InCmdList, NVSDK_NGX_Feature InFeatureID,
                        NVSDK_NGX_Parameter* InParameters, NVSDK_NGX_Handle** OutHandle)
{
    const auto& cfg = *Config::Instance();
    const bool gameFg = false;
"""
route += section(dx12, "    // Native DLSS passthrough (exclude", "NVSDK_NGX_API NVSDK_NGX_Result NVSDK_NGX_D3D12_ReleaseFeature")
route += """
NVSDK_NGX_Result Release(NVSDK_NGX_Handle* InHandle)
{
    [[maybe_unused]] const bool shutdown = false;
"""
route += section(dx12, "    auto handleId = InHandle->Id;", "    bool skipFgCleanup")
route += section(dx12, "    if (handleId < DLSS_MOD_ID_OFFSET)", "    // Clean up OptiScaler feature with framegen")
route += "    return NVSDK_NGX_Result_Fail;\n}\n"
# Both snippets can return Id 1. Exercise the actual tag lookup, FG telemetry and both NR dispatches.
route += """
NVSDK_NGX_Result Evaluate(const NVSDK_NGX_Handle* InFeatureHandle, NVSDK_NGX_Parameter* InParameters)
{
    const auto& cfg = *Config::Instance();
    const auto& state = State::Instance();
    const auto handleId = InFeatureHandle->Id;
    auto* InCmdList = &gameList;
    auto* InCallback = &callback;
"""
route += section(evaluate, "    const auto [feature, geometryKey]", "    DlssNr::RenderGeometry::Scope geometry")
route += section(evaluate, "    // Keep the six-evaluate timeout", "    // DLSSG through Nvngx_FG")
route += section(evaluate, "    // OptiScaler internal handling", "\n#pragma endregion")
nvapi = (ROOT / "OptiScaler/nvapi/NvApiHooks.cpp").read_text()
route += "void* ResolveArch(void* provider) {\n    const int InterfaceId = GET_ID(NvAPI_GPU_GetArchInfo);\n"
route += section(nvapi, "if (InterfaceId == GET_ID(NvAPI_GPU_GetArchInfo))", "if (InterfaceId == GET_ID(NvAPI_DRS_GetSetting))")
route += "    return nullptr;\n}\n"
exercise("route", route, [
    ("if (InFeatureID == NVSDK_NGX_Feature_RayReconstruction)", "if (true)",
     "SR still goes through the upscaler"),
    ('GetModuleHandleW_()(L"sm86_backend.dll") != nullptr', 'GetModuleHandleW_()(L"sm86_backend.dll") == nullptr',
     "a leftover INI alone is not a running mod"),
    ("return provider;", "return &hkNvAPI_GPU_GetArchInfo;", "the proxy sees the original architecture caller"),
    ("HandleToFeature[handle] = { feature, geometryKey };",
     "HandleToFeature[handle] = { feature, geometryKey };\n"
     "    for (auto& [h, tag] : HandleToFeature) if (h->Id == handle->Id) tag.feature = feature;",
     "FG creation cannot silence NR on a live RR handle with the same ID"),
    ("return finishRelease(result);", "DlssNr::RenderGeometry::Forget(handleId); return finishRelease(result);",
     "FG release preserves RR geometry"),
])


def require(text, token):
    if re.sub(r"\s+", "", token) not in re.sub(r"\s+", "", re.sub(r"//[^\n]*", "", text)):
        raise SystemExit(f"Missing wiring: {token}")


create = section(dx12, "NVSDK_NGX_API NVSDK_NGX_Result NVSDK_NGX_D3D12_CreateFeature(", "const bool rememberGeometry =")
require(create, "InFeatureID == NVSDK_NGX_Feature_FrameGeneration && Nvngx_FG::RoutesFrameGeneration(API::DX12)")
require(create, "InFeatureID != NVSDK_NGX_Feature_SuperSampling && InFeatureID != NVSDK_NGX_Feature_RayReconstruction")
native = section(evaluate, "if (handleId < DLSS_MOD_ID_OFFSET)", "// DLSSG through Nvngx_FG")
require(native, "NVNGXProxy::D3D12_EvaluateFeature()(NVNGXProxy::NgxCommandList(InCmdList), InFeatureHandle, "
                "InParameters, InCallback)")
require(native, "pre.emplace(InCmdList, InParameters, feature != NVSDK_NGX_Feature_RayReconstruction);")
require(native, "DlssNr::EvaluateAfterUpscale(InCmdList, InParameters, nullptr, preUpscaleDeclined, "
                "feature == NVSDK_NGX_Feature_RayReconstruction);")
require((ROOT / "OptiScaler/Config.h").read_text(), "CustomOptional<bool> DLSSDSm86Passthrough { true };")
config = (ROOT / "OptiScaler/Config.cpp").read_text()
require(config, 'DLSSDSm86Passthrough.set_from_config(readBool("DLSSD", "Sm86Passthrough"));')
require(config, 'ini.SetValue("DLSSD", "Sm86Passthrough", '
                'GetBoolValue(Instance()->DLSSDSm86Passthrough.value_for_config()).c_str());')
require(section((ROOT / "OptiScaler.ini").read_text(), "[DLSSD]", "\n["), "Sm86Passthrough=auto")
print("PASS: D3D12 native evaluation, FG routing and INI wiring")
