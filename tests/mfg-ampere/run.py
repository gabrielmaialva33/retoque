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
# OptiScaler's own Streamline can load the plugin it shares with the game: that call leaves before the admission. The
# game's only reaches the plugin through MfgAmpere.
own, game = plugin.split('if (StreamlineProxy::IsOwnCallOnCurrentThread())', 1)[1].split('\n    }\n', 1)
assert own.count('o_dlssg_slOnPluginLoad(params') == 1 and 'return o_dlssg_slOnPluginLoad' in own
assert game.count('o_dlssg_slOnPluginLoad(params') == 1
assert game.index('MfgAmpere::PluginLoad(') < game.index('o_dlssg_slOnPluginLoad(params')
assert 'MfgUnlock::AdmitBelowAda()' in game and 'MfgUnlock::' not in plugin.split('if (StreamlineProxy::')[0]
print('PASS: provider plan, decode, rollback, admission and refusal')
