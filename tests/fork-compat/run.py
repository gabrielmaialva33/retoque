#!/usr/bin/env python3
"""Compile real INI transactions and signature hooks against host API fakes."""
from pathlib import Path
import argparse
import re
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--mutations', action='store_true', help='verify ten binding regression controls fail')
args = parser.parse_args()

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent


def function(source, anchor):
    start = source.index(anchor)
    opening = source.index('{', start)
    depth, end = 1, opening + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]


header = (ROOT / 'OptiScaler/Config.h').read_text(encoding='utf-8-sig')
config = (ROOT / 'OptiScaler/Config.cpp').read_text()
optional = header[header.index('enum HasDefaultValue'):header.index('constexpr inline int UnboundKey')]
declarations = '\n'.join(re.findall(r'^    CustomOptional<std::wstring, NoDefault> Xe(?:SS|FG|LL)Library;', header, re.M))
reads = '\n'.join(re.findall(r'^\s*\w+\.set_from_config\(readWString\("Libraries", "Xe(?:SS|FG|LL)Path"\)\);', config, re.M))
saves = '\n'.join(re.findall(r'ini\.SetValue\("Libraries", "Xe(?:SS|FG|LL)Path",.*?;', config, re.S))
# New upstream settings use the same production parser/serializer as the path checks.
new_keys = (("OptiFG", "HudlessFlip", "FGHudlessFlip"), ("Log", "CreateDumps", "CreateDumps"),
            ("V-Sync", "VulkanPresentMode", "VulkanPresentMode"))
for section, key, field in new_keys:
    declarations += '\n' + re.search(r'^    CustomOptional<[^\n]+> ' + field + r'[^;]*;', header, re.M).group(0)
    reads += '\n' + re.search(r'\b' + field + r'\.set_from_config\([^;]+;', config).group(0)
    saves += '\n' + re.search(r'ini\.SetValue\("' + section + '", "' + key + r'",.*?;', config, re.S).group(0)
    ini_text = (ROOT / 'OptiScaler.ini').read_text()
    section_text = ini_text.split('[' + section + ']', 1)[1].split('\n[', 1)[0]
    assert re.search(r'^' + key + r'=auto$', section_text, re.M), (section, key)
serializer = function(config, 'std::string GetBoolValue(') + function(config, 'template <typename T> std::string GetIntValue(')
config_source = '''#include <algorithm>
#include <cassert>
#include <cctype>
#include <concepts>
#include <format>
#include <iostream>
#include <optional>
#include <string>
#include <vector>
#define SI_NO_CONVERSION
#include <SimpleIni.h>
std::string wstring_to_string(const std::wstring& value) { return {value.begin(), value.end()}; }
std::wstring string_to_wstring(const std::string& value) { return {value.begin(), value.end()}; }
''' + optional + serializer + '''
class Config { public:
''' + declarations + '''
CSimpleIniA ini;
std::vector<std::string> _log;
static Config* current;
static Config* Instance() { return current; }
std::optional<std::string> readString(std::string section, std::string key, bool lowercase = false);
std::optional<bool> readBool(std::string section, std::string key);
std::optional<int> readInt(std::string section, std::string key);
std::optional<std::wstring> readWString(std::string section, std::string key, bool lowercase = false);
void Read() {
''' + reads + '''
}
void Save() { current = this;
''' + saves + '''
}
};
Config* Config::current = nullptr;
''' + ''.join(function(config, anchor) for anchor in ('std::optional<std::string> Config::readString(', 'std::optional<bool> Config::readBool(', 'std::optional<int> Config::readInt(')) + function(config, 'std::optional<std::wstring> Config::readWString(') + (HERE / 'config-cases.cpp').read_text()

hooks_source = (HERE / 'hook-fakes.h').read_text()
for filename, anchor in [('Crypt32_Hooks.h', 'static BOOL hkCryptQueryObject('),
                         ('Wintrust_Hooks.h', 'static LONG hkWinVerifyTrust(')]:
    hooks_source += '\n' + function((ROOT / 'OptiScaler/hooks' / filename).read_text(), anchor)
hooks_source += (HERE / 'hook-cases.cpp').read_text()

# Keep production binding, bundled-hook early returns, and API-selection guards intact.
# Only InitStreamline's DLL/bootstrap side effects are replaced by a scripted boundary.
proxy = (ROOT / 'OptiScaler/proxies/Streamline_Proxy.h').read_text()
session_policy = (ROOT / 'retoque/proxies/StreamlineSessionPolicy.h').read_text().replace('#pragma once', '')
binding_source = (HERE / 'binding-fakes.h').read_text()
pointer_names = ('slGetFeatureFunction', 'slShutdown', 'slSetD3DDevice', 'slSetVulkanInfo',
                 'slGetPluginFunction', 'slDLSSGSetOptions', 'slDLSSGGetState',
                 'slReflexGetState', 'slReflexSleep', 'slReflexSetOptions',
                 'slReflexSetCameraData', 'slReflexGetPredictedCameraData',
                 'slPCLGetState', 'slPCLSetMarker', 'slPCLSetOptions')
aliases = []
fields = []
for name in pointer_names:
    aliases.append(re.search(r'^    typedef .*\bPFN_' + name + r'\b.*;$', proxy, re.M).group(0))
    fields.extend(re.findall(r'^    inline static PFN_' + name + r' _\w+ = nullptr;$', proxy, re.M))
for name in ('_isD3D12Inited', '_isD3D12Requested', '_ownsD3D12Session', '_isD3D12Prepared',
             '_isVulkanInited', '_isVulkanRequested'):
    fields.append(re.search(r'^    inline static bool ' + name + r' = false;$', proxy, re.M).group(0))
fields.append(re.search(r'^    inline static std::recursive_mutex _initMutex \{\};$', proxy, re.M).group(0))
binding_source = binding_source.replace('// @aliases@', '\n'.join(aliases))
binding_source = binding_source.replace('// @fields@', '\n'.join(fields))
binding_source = binding_source.replace('class StreamlineProxy\n{', session_policy + '\nclass StreamlineProxy\n{')
anchors = ('    template <typename T>\n    static bool ResolveActiveFeature(',
           '    static bool BindActiveFeatures()',
           '    static HMODULE HookStreamlineDLSSG()',
           '    static HMODULE HookStreamlineReflex()',
           '    static HMODULE HookStreamlinePCL()',
           '    static sl::Result SetD3DDeviceAndBind(',
           '    static bool DisableReflex()',
           '    static bool PrepareD3D12(',
           '    static bool InitWithD3D12(',
           '    static void ShutdownD3D12(',
           '    static void Release()',
           '    static bool InitWithVulkan()',
           '    static bool SetVulkanInfo(')
production_binding = '\n'.join(function(proxy, anchor) for anchor in anchors)
binding_template = binding_source
binding_tail = (HERE / 'binding-cases.cpp').read_text()
binding_source = binding_template.replace('// @production@', production_binding) + binding_tail

# Lifecycle source contracts: one lock domain, ownership published after slInit, and every not-ready path refused.
lock = 'std::lock_guard<std::recursive_mutex> initLock(_initMutex);'
for signature in ('    static bool PrepareD3D12(', '    static bool InitWithD3D12(', '    static bool InitWithD3D11(',
                  '    static void ShutdownD3D12('):
    lifecycle = function(proxy, signature)
    assert lifecycle.index(lock) < lifecycle.index('if ('), signature
init12 = function(proxy, '    static bool InitWithD3D12(')
prepare12 = function(proxy, '    static bool PrepareD3D12(')
# Upstream split preparation from device binding; each failure stage still releases an owned partial session.
assert init12.count('ShutdownD3D12();') == 1
assert prepare12.count('ShutdownD3D12();') == 1
assert '_isD3D12Prepared = false;' in function(proxy, '    static void ShutdownD3D12(')
bootstrap = function(proxy, '    static bool InitStreamline(')
assert bootstrap.index('auto initResult = StreamlineProxy::Init()') < \
       bootstrap.index('_ownsD3D12Session = true;') < bootstrap.index('auto dlssgSupportedResult =')
shutdown12 = function(proxy, '    static void ShutdownD3D12(')
assert shutdown12.index('MayShutdown(_ownsD3D12Session, _slShutdown != nullptr)') < shutdown12.index('_slShutdown();')
dlssg = (ROOT / 'OptiScaler/framegen/dlssg/DLSSG_Dx12.cpp').read_text()
assert dlssg.count('StreamlineSessionPolicy::SwapchainMayUseStreamline(') == 2
assert 'StreamlineProxy::ShutdownD3D12();' in function(dlssg, 'bool DLSSG_Dx12::Shutdown()')
evaluate = function(dlssg, 'void DLSSG_Dx12::EvaluateState(')
assert 'StreamlineProxy::IsD3D12Inited()' in evaluate and 'StreamlineProxy::LoadStreamline()' not in evaluate
assert '_swapChain == nullptr' in evaluate
# Vulkan's separate hosted session retains its existing raw shutdown path.
assert 'StreamlineProxy::Shutdown()();' in (ROOT / 'OptiScaler/framegen/dlssg/DLSSG_Vk.cpp').read_text()

failed = []
with tempfile.TemporaryDirectory(prefix='fork-compat-') as folder:
    folder = Path(folder)
    def compile_and_run(name, source, expect_failure=False):
        translation_unit = folder / f'{name}.cpp'
        translation_unit.write_text(source)
        executable = folder / name
        subprocess.run(['g++', '-std=c++20' if name.startswith('binding') else '-std=c++23', '-O1', '-g', '-fsanitize=address,undefined',
                        '-fno-omit-frame-pointer', '-Wall', '-Wextra', '-Werror',
                        '-Wno-unused-variable', '-Wno-type-limits', '-pthread',
                        '-isystem', str(ROOT / 'external/simpleini'),
                        '-isystem', str(ROOT / 'external/streamline'),
                        '-isystem', str(ROOT / 'external/vulkan/include'),
                        str(translation_unit), '-o', str(executable)], check=True)
        result = subprocess.run([str(executable)], cwd=folder, capture_output=expect_failure)
        if expect_failure:
            if result.returncode == 0:
                raise SystemExit('FAIL: regression control survived: ' + name)
        elif result.returncode:
            failed.append(name)

    for name, source in [('config', config_source), ('signature', hooks_source), ('binding', binding_source)]:
        compile_and_run(name, source)

    if args.mutations and not failed:
        controls = []
        for group, pointer in [('dlssg', '_slDLSSGSetOptions'), ('reflex', '_slReflexGetState'),
                               ('pcl', '_slPCLSetMarker')]:
            before = '            ' + pointer + ' = nullptr;'
            assert production_binding.count(before) == 1
            controls.append(('uncleared-' + group, production_binding.replace(before, '')))
        before = ' &&\n            State::Instance().currentD3D11Device == nullptr'
        assert production_binding.count(before) == 1
        controls.append(('defer-bridge', production_binding.replace(before, '')))
        before = '        if (_isVulkanRequested)\n        {'
        assert production_binding.count(before) == 1
        controls.append(('interop-steals-vulkan', production_binding.replace(before, '        if (false)\n        {')))
        before = 'result != sl::Result::eOk || !_isD3D12Requested'
        assert production_binding.count(before) == 1
        controls.append(('bind-failed-device', production_binding.replace(before, '!_isD3D12Requested')))
        before = 'return _slReflexSetOptions != nullptr && _slReflexSetOptions(options)'
        assert production_binding.count(before) == 1
        controls.append(('null-reflex-call', production_binding.replace(before, 'return _slReflexSetOptions(options)')))
        binding = function(proxy, '    static bool BindActiveFeatures()')
        # The final required-pointer completeness check, reverting the integration defect seen RED.
        incomplete = re.sub(r'        return [^;]+;\s*}\Z', '        return true;\n    }', binding)
        assert incomplete != binding
        controls.append(('incomplete-vulkan-success', production_binding.replace(binding, incomplete)))
        unserialized = init12.replace(lock + '\n\n', '', 1)
        assert unserialized != init12
        controls.append(('unserialized-d3d12-init', production_binding.replace(init12, unserialized)))
        retained = '\n'.join(line for line in init12.splitlines()
                             if 'StreamlineSessionPolicy::ReleaseAfterInit' not in line and
                             'ShutdownD3D12();' not in line)
        assert retained != init12
        controls.append(('retained-half-created-session', production_binding.replace(init12, retained)))
        for name, mutated in controls:
            compile_and_run('binding-' + name,
                            binding_template.replace('// @production@', mutated) + binding_tail, True)
        print(f'PASS: {len(controls)} Streamline regression controls rejected')
if failed:
    raise SystemExit('FAIL: ' + ', '.join(failed))

subprocess.run(["python3", str(HERE / "parameter_cases.py")], check=True)
