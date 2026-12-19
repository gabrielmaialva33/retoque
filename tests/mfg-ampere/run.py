"""Synthetic Ampere provider and plugin admission; no DLL or GPU."""
from pathlib import Path
import subprocess
import tempfile

here = Path(__file__).resolve().parent
repo = here.parents[1]
with tempfile.TemporaryDirectory(prefix='mfg-ampere-') as tmp:
    test = Path(tmp) / 'test'
    subprocess.run(['g++', '-std=c++20', '-Wall', '-Wextra', '-Werror', '-g',
                    '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                    '-I', str(repo / 'retoque/framegen/dlssg'), str(here / 'test.cpp'),
                    '-o', str(test)], check=True)
    subprocess.run([test], check=True, timeout=60)

hooks = (repo / 'OptiScaler/hooks/Streamline_Hooks.cpp').read_text()
plugin = hooks.split('bool StreamlineHooks::hkdlssg_slOnPluginLoad(')[1].split('\n}')[0]
for call in ('MfgUnlock::AdmitBelowAda()', 'MfgAmpere::PluginLoad('):
    assert hooks.count(call) == plugin.count(call) == 1
assert 'IsEqualLUID(adapter.id, gpu.luid)' in plugin and 'sl::RenderAPI::eD3D12' in plugin
assert plugin.index('MfgAmpere::PluginLoad(') < plugin.index('o_dlssg_slOnPluginLoad(params')
print('PASS: provider plan, decode, rollback, admission and refusal')
