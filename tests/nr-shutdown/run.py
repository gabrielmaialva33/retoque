#!/usr/bin/env python3
"""Compile the actual NGX core shutdown adapter and getter with strict host fakes."""
from pathlib import Path
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
root = here.parents[1]
source = (root / 'OptiScaler/proxies/Nvngx_Proxy.h').read_text()
helper = (root / 'retoque/proxies/NgxDriverShutdown.h').read_text().replace('#pragma once', '')
vk_input = (root / 'OptiScaler/inputs/NVNGX_DLSS_Vk.cpp').read_text()
feature_vk = (root / 'retoque/dlssnr/DlssNrFeature_Vk.cpp').read_text()


def between(start, end, text=source):
    assert text.count(start) == 1, f'production boundary changed: {start}'
    begin = text.index(start)
    return text[begin:text.index(end, begin)]


def definition(text, signature):
    """The one definition that starts with `signature`, braces matched outside comments."""
    assert text.count(signature) == 1, f'production boundary changed: {signature}'
    begin = text.index(signature)
    depth, j = 0, text.index('{', begin)
    while True:
        if text.startswith('//', j):
            j = text.index('\n', j)
            continue
        depth += {'{': 1, '}': -1}.get(text[j], 0)
        if depth == 0:
            return text[begin:j + 1] + '\n'
        j += 1


def core_call_contract(text):
    for signature in ('    static NVSDK_NGX_Result ShutdownDx12Device(',
                      '    static NVSDK_NGX_Result ShutdownDx11Device(',
                      '    static NVSDK_NGX_Result ShutdownVulkanDevice(',
                      '    static void ShutdownCustomDx11(',
                      '    static void ShutdownCustomDx12('):
        body = definition(text, signature)
        assert body.count('NgxDriverShutdown::Call(') == 1, signature
        assert 'remaining = 0;' not in body, signature
    features = between('struct NgxFeatureModule', '// NGX runtime that runs DLSS', text)
    assert 'PFN_D3D12_Shutdown1 D3D12_Shutdown1' in features
    assert 'PFN_VULKAN_Shutdown1 VULKAN_Shutdown1' in features
    assert 'CoreShutdown1' not in features


core_call_contract(source)
# A direct raw call bypassing the common output-word helper must fail the source contract.
mutant = source.replace('NgxDriverShutdown::Call(_module.D3D12_Shutdown1, device, remaining)',
                        '_module.D3D12_Shutdown1(device, &remaining)')
assert mutant != source
try:
    core_call_contract(mutant)
except AssertionError:
    print('PASS: raw D3D12 Shutdown1 helper-bypass mutant rejected')
else:
    raise SystemExit('FAIL: raw D3D12 Shutdown1 helper-bypass mutant survived')


dx11_types = between('typedef NVSDK_NGX_Result (*PFN_D3D11_Shutdown)',
                     'typedef NVSDK_NGX_Result (*PFN_D3D11_GetParameters)')
dx11_slots = between('    PFN_D3D11_Shutdown D3D11_Shutdown = nullptr;',
                     '    PFN_D3D11_GetParameters D3D11_GetParameters = nullptr;')
# NvngxModule::LoadExports (upstream 55f231b6) loads every export through Export(prefix, name).
dx11_load = '_module.' + between('        D3D11_Shutdown1 = (', '        D3D11_GetParameters =').strip() + '\n'
dx11_getter = between('    static PFN_D3D11_Shutdown1 D3D11_Shutdown1()', '    // DirectX12')
types = between('typedef NVSDK_NGX_Result (*PFN_D3D12_Shutdown)',
                'typedef NVSDK_NGX_Result (*PFN_D3D12_GetParameters)')
adapter = between('    static NVSDK_NGX_Result ShutdownDx12Device(', '    inline static void LogCallback(')
custom = between('struct CustomNgxModule', 'class NVNGXProxy')
custom_shutdown = definition(source, '    static void ShutdownCustomDx12(')
getter = between('    static PFN_D3D12_Shutdown1 D3D12_Shutdown1()', '    // Vulkan')
vk_types = between('typedef NVSDK_NGX_Result (*PFN_VULKAN_Shutdown)',
                   'typedef NVSDK_NGX_Result (*PFN_VULKAN_GetParameters)')
# VULKAN_Shutdown sits in the shared NgxExports base, the runtime's two-argument VULKAN_Shutdown1 in NvngxModule.
vk_slots = ''.join(between(slot, '\n') + '\n' for slot in ('    PFN_VULKAN_Shutdown VULKAN_Shutdown = nullptr;',
                                                           '    PFN_VULKAN_CoreShutdown1 VULKAN_Shutdown1 = nullptr;'))
vk_load = '_module.' + between('        VULKAN_Shutdown1 = (PFN_VULKAN_CoreShutdown1)', '        VULKAN_GetParameters =').strip() + '\n'
vk_getter = between('    static PFN_VULKAN_Shutdown1 VULKAN_Shutdown1()', '    static PFN_UpdateFeature UpdateFeature()')
# Both consumers of the public getter: the SDK input (with the all-devices shutdown it ends in) and the NR present host.
vk_public = (definition(vk_input, 'NVSDK_NGX_API NVSDK_NGX_Result NVSDK_NGX_VULKAN_Shutdown(void)') +
             definition(vk_input, 'NVSDK_NGX_API NVSDK_NGX_Result NVSDK_NGX_VULKAN_Shutdown1(VkDevice InDevice)'))
vk_host = definition(feature_vk, 'void ShutdownPresentCore(VkCore::Token token, bool forgetOnly = false)')
vk_bookkeeping = '\n'.join(definition(source, signature) for signature in (
    '    static void SetVulkanInited(', '    static DlssNr::VkCore::Token VulkanCore()',
    '    static bool VulkanCoreMatches(', '    static bool IsVulkanInited()',
    '    static bool ShutdownOwnedVulkan('))
unit = """
#include <cassert>
#include <dlssnr/DlssNr_VkCore.h>
namespace VkCore = DlssNr::VkCore;
#include <cstdint>
#include <string>
#include <type_traits>
#include <iostream>
#include <vector>
using NVSDK_NGX_Result = unsigned;
using UINT = unsigned;
// LOG_DEBUG as SysUtils.h has it, recording the function, the format and the values instead of formatting them.
struct LogRecord
{
    std::string function, format;
    std::vector<unsigned long long> values;
};
inline std::vector<LogRecord> debugLog;
template <typename... Values> void RecordDebug(const char* function, const char* format, Values... values)
{
    debugLog.push_back({ function, format, { static_cast<unsigned long long>(values)... } });
}
#define LOG_DEBUG(msg, ...) RecordDebug(__FUNCTION__, msg, ##__VA_ARGS__)
constexpr NVSDK_NGX_Result NVSDK_NGX_Result_Success = 1;
constexpr NVSDK_NGX_Result NVSDK_NGX_Result_FAIL_NotImplemented = 0xBAD00012;
struct ID3D12Device {};
struct ID3D11Device {};
struct VkDevice_T {};
using VkDevice = VkDevice_T*;
#define VK_NULL_HANDLE nullptr
""" + helper + dx11_types + types + vk_types + """
struct Module
{
    void* dll = nullptr;
""" + dx11_slots + vk_slots + """
    PFN_D3D12_Shutdown D3D12_Shutdown = nullptr;
    PFN_D3D12_CoreShutdown1 D3D12_Shutdown1 = nullptr;
};
using NvngxModule = Module;
struct KernelBaseProxy
{
    inline static void* address = nullptr;
    static void* Resolve(void*, const char*) { return address; }
    static auto GetProcAddress_() { return &Resolve; }
};
""" + custom + """
class NVNGXProxy
{
  public:
    inline static Module _module;
    inline static bool _dx12Inited = false;
    inline static bool _dx11Inited = false;
    inline static DlssNr::VkCore::State _vulkanCore;
""" + vk_bookkeeping + """
    static PFN_VULKAN_Shutdown VULKAN_Shutdown() { return IsVulkanInited() ? _module.VULKAN_Shutdown : nullptr; }
    // The loader line as NvngxModule::LoadExports has it, its Export resolved through KernelBaseProxy.
    static void* Export(const char*, const char* name) { return KernelBaseProxy::GetProcAddress_()(_module.dll, name); }
    static void LoadDx11() {
        constexpr auto prefix = "NVSDK_NGX_";
""" + dx11_load + """    }
    static void LoadVulkan() {
        constexpr auto prefix = "NVSDK_NGX_";
""" + vk_load + """    }
""" + adapter + dx11_getter + getter + vk_getter + custom_shutdown + """};

// The ABI fixture admits the caller; module/client policy is checked separately.
struct Clients { bool Remove(void*) { return true; } } _clients;
void* _ReturnAddress() { return nullptr; }
// What the SDK input around the Vulkan shutdowns touches, faked.
#define NVSDK_NGX_API
static bool shutdown = false;
void* vkInstance = nullptr;
void* vkPD = nullptr;
void* vkDevice = nullptr;
struct Enabled
{
    bool value = true;
    bool value_or_default() const { return value; }
};
struct Config
{
    Enabled DLSSEnabled;
    static Config* Instance()
    {
        static Config config;
        return &config;
    }
};
struct State
{
    void* currentFeature = nullptr;
    bool nvngxVkInited = true;
    static State& Instance()
    {
        static State state;
        return state;
    }
};
enum class API
{
    Vulkan
};
struct Nvngx_FG
{
    inline static unsigned shutdownCalls = 0, shutdown1Calls = 0, releaseRetiredCalls = 0;
    static bool Managed() { return false; }
    static void ReleaseRetired(API) { ++releaseRetiredCalls; }
    static NVSDK_NGX_Result VULKAN_Shutdown() { ++shutdownCalls; return NVSDK_NGX_Result_Success; }
    static NVSDK_NGX_Result VULKAN_Shutdown1(VkDevice) { ++shutdown1Calls; return NVSDK_NGX_Result_Success; }
};
// The custom ray reconstruction dll (upstream c2a40331), shut down beside Nvngx_FG.
struct Nvngx_RR
{
    inline static unsigned shutdownCalls = 0;
    static void ShutdownVulkan(VkDevice) { ++shutdownCalls; }
};
// The tracked upscalers (upstream b1efe62b): dropped by every all-devices shutdown, whatever the core answers.
struct UpscalerInstances
{
    inline static unsigned clearCalls = 0;
    static void Clear() { ++clearCalls; }
};
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-variable" // production keeps the core's result in an unread local
""" + vk_public + """#pragma GCC diagnostic pop
""" + vk_host + (here / 'cases.h').read_text()
with tempfile.TemporaryDirectory(prefix='optiscaler-ngx-shutdown-') as directory:
    cpp = Path(directory) / 'shutdown.cpp'
    binary = Path(directory) / 'shutdown'
    cpp.write_text(unit)
    command = ['g++', '-std=c++20', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
               '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
               '-I'+str(root/'retoque'), str(cpp), '-o', str(binary)]
    subprocess.run(command, check=True)
    subprocess.run([str(binary)], check=True)
    # Removing the driver's second argument is ill-formed against the real core typedef and must not compile.
    mutant_unit = unit.replace('return shutdown1(device, &remaining);', 'return shutdown1(device);')
    assert mutant_unit != unit
    cpp.write_text(mutant_unit)
    rejected = subprocess.run(command, capture_output=True, text=True)
    if rejected.returncode == 0:
        raise SystemExit('FAIL: one-argument driver Shutdown1 mutant compiled')
    print('PASS: one-argument driver Shutdown1 mutant rejected at compile time')
# The runtime evidence judge for the existing Vulkan cases, against synthetic runs (no Wine or GPU here).
subprocess.run([sys.executable, str(here / 'test_vk_shutdown_evidence.py')], check=True)

subprocess.run([sys.executable, str(Path(__file__).with_name("clients_cases.py"))], check=True)
