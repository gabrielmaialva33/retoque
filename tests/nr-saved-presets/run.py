#!/usr/bin/env python3
"""The production saved preset backend over Config's real option type and transactions. No GPU, no ImGui."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
config_h = (ROOT / 'OptiScaler/Config.h').read_text(encoding='utf-8-sig')
config_cpp = (ROOT / 'OptiScaler/Config.cpp').read_text()
source = (ROOT / 'retoque/dlssnr/DlssNr_SavedPresets.cpp').read_text(encoding='utf-8-sig')
menu = (ROOT / 'retoque/dlssnr/DlssNr_SavedPresetsMenu.cpp').read_text(encoding='utf-8-sig')

# [DlssNr] keys a preset leaves alone, by reason. A new key must be put here or in VisitKeys.
LEFT_ALONE = {
    'where and when NR runs': '''Enabled ApplyModel ToggleKey HookMethod Stage Dx11SceneStage ApplyAfterRR RRPasses
        RRWorkingScale PauseWithoutFrameGen ReleaseWhenOff RequireDlss SessionGuard YieldToAddons GameProfiles
        SkipStandDown VulkanPresentHost VulkanPresentTrace VulkanPresentFgTransport UseProxy ProxyProbe ModelLoader
        ModelFile LeanBarriers HdrPresent PresentSync''',
    "facts about the game's buffers": '''PresentGuideGrowth PresentSlGuides PresentDepth ZeroGuideReset SynthMotion
        SynthMotionSource UiProtection MatchGuides RenderMotionScale DejitterMotionVectors ScanExposure ScanAnchorValue
        ScanAnchorWhitePoint ScanAnchors ScanInverted ScanMatch ScanMeter WhitePointFromExposure ProbeD3D11''',
    'the menu, comparison and diagnostics': '''ShowAllSettings Dred MaskInspection DebugView Compare CompareSplit
        CompareZoom CompareSwap CompareTags TagScale HoldFrame PulseMetric KernelProfile GpuTiming GpuTimingInterval''',
}
left = [key for keys in LEFT_ALONE.values() for key in keys.split()]
held = re.findall(r'^    visit\("(\w+)", &Config::DlssNr(\w+)', source, re.M)
assert all(key == field for key, field in held), 'a preset key must be the option of that name'
held = [key for key, _ in held] + ['Passes']
known = set(re.findall(r'(?:read\w+(?:<\w+>)?|ini\.GetValue)\("DlssNr", "(\w+)"', config_cpp))
assert len(known) > 90, 'config key scan found too little'
assert len(set(held + left)) == len(held + left), 'a key is listed twice'
assert set(held + left) == known, f'undecided {known - set(held + left)}, unknown {set(held + left) - known}'
saved = set(re.findall(r'ini\.SetValue\("DlssNr", "(\w+)"', config_cpp))
assert set(held) <= saved, 'a preset key OptiScaler.ini does not save would be lost at restart'
print(f'PASS: all {len(known)} [DlssNr] keys decided, {len(held)} in a preset')

optional = config_h[config_h.index('enum HasDefaultValue'):config_h.index('constexpr inline int UnboundKey')]
scaler = re.search(r'enum class Scaler : uint32_t\s*\{.*?\};', config_h, re.S)[0]
scaler += '\n' + re.search(r'inline Scaler SupportedScaler\(.*?\n\}', config_h, re.S)[0]
wanted = held + ['Enabled', 'Stage']
fields = [re.search(r'^    CustomOptional<[^;\n]+> DlssNr' + key + r' \{[^;]*;', config_h, re.M)[0] for key in wanted]
api = config_h[config_h.index('    DlssNrPassSnapshot GetDlssNrPassSnapshot'):
               config_h.index('    // Multiplies the (auto or manual) white point')]
methods = config_cpp[config_cpp.index('DlssNrResolvedPassSettings Config::DlssNrMasterSettingsUnlocked'):
                     config_cpp.index('bool Config::Reload(')]
fake_config = f'''#pragma once
#include <concepts>
#include <mutex>
#include <optional>
#include <type_traits>
#include "DlssNr_PassSettings.h"
{optional}
{scaler}
class Config {{ public:
{chr(10).join(fields)}
{api}
private:
mutable std::mutex _dlssNrPassSettingsMutex;
DlssNr::PassConfig::Overrides _dlssNrPassOverrides;
DlssNrResolvedPassSettings DlssNrMasterSettingsUnlocked() const;
}};
'''


def run(folder, text):
    folder.mkdir()
    (folder / 'pch.h').write_text('#pragma once\n#include <algorithm>\n#include <array>\n#include <optional>\n'
                                  '#include <string>\n#include <strings.h>\n#define _stricmp strcasecmp\n')
    (folder / 'Config.h').write_text(fake_config)
    (folder / 'Util.h').write_text('#pragma once\n#include <filesystem>\ninline std::filesystem::path g_dll;\n'
                                   'namespace Util { inline std::filesystem::path DllPath() { return g_dll; } }\n')
    (folder / 'presets.cpp').write_text(text + '\n' + methods)
    built = subprocess.run(['g++', '-std=c++20', '-O0', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                            '-DSI_NO_CONVERSION', '-I', str(folder), '-I', str(ROOT / 'retoque/dlssnr'),
                            '-isystem', str(ROOT / 'external/simpleini'), str(folder / 'presets.cpp'),
                            str(HERE / 'cases.cpp'), '-o', str(folder / 'cases')], capture_output=True, text=True)
    assert built.returncode == 0, built.stderr[:4000]
    (folder / 'game').mkdir()
    return subprocess.run([str(folder / 'cases'), str(folder / 'game')], capture_output=True, text=True, timeout=60)


MUTANTS = [
    ('unchanged settings written anyway', 'if ((config.*member).value_or_default() != wanted)', 'if (true)'),
    ('range ignored', '(*value < low || *value > high)', '(low > high)'),
    ('missing key keeps the old value', 'value.value_or(fallback);', 'value.value_or((config.*member).value_or_default());'),
    ('pass overrides not cleared', '!(config.GetDlssNrPassOverrides(i) == wanted))',
     '!(wanted == DlssNrPassSettings {}))'),
    ('any ini accepted', 'if (ini.GetValue(Section, VersionKey) == nullptr)', 'if (false)'),
    ('written in place', 'temporary += ".tmp";', ''),
    ('temporary left behind', 'std::filesystem::remove(temporary, error);\n    return "The preset could not be written."',
     'return "The preset could not be written."'),
    ('rename replaces another', 'if (Exists(to) && ', 'if (false && '),
    ('device names', 'const auto base = Cleaned(name.substr(0, name.find(\'.\')));', 'const std::string base;'),
    ('unusable files listed', 'NameError(name) == nullptr && Cleaned(name) == name', 'true'),
    ('a setting dropped', '    visit("PostTemperature", &Config::DlssNrPostTemperature);\n', ''),
]
with tempfile.TemporaryDirectory(prefix='retoque-nr-presets-') as temporary:
    temporary = Path(temporary)
    result = run(temporary / 'production', source)
    print(result.stdout, end='')
    assert result.returncode == 0, result.stderr

    def mutate(numbered):
        number, (name, old, new) = numbered
        assert source.count(old) == 1, name
        return name, run(temporary / f'mutant{number}', source.replace(old, new)).returncode

    with ThreadPoolExecutor(4) as pool:
        survived = [name for name, code in pool.map(mutate, enumerate(MUTANTS)) if code == 0]
    assert not survived, f'mutants survived: {survived}'
    print(f'PASS: {len(MUTANTS)} mutants rejected')

# Delete asks, a new preset never replaces one, and names are not ImGui labels or formats.
assert menu.count('= Delete(selected)') == 1
assert menu.index('if (!deleting)') < menu.index('Delete it###') < menu.index('= Delete(selected)')
assert 'Exists(name) ? "A preset with that name already exists." : Save(name, *config)' in menu
assert 'ImGui::Selectable("##name"' in menu and 'TextUnformatted(name.c_str())' in menu
assert (ROOT / 'retoque/dlssnr/DlssNr_Menu.cpp').read_text().count('SavedPresets::RenderMenu(config);') == 1
# Every message the backend or the menu can show is translated.
pack = {line.split('\t')[0] for line in (ROOT / 'retoque/translations/optional/pt-BR.lang').read_text().splitlines()}
for text in re.findall(r'"((?:[^"\\]|\\.)*\.)"', source + menu) + ['A preset name cannot contain \\\\ / : * ? \\" < > |']:
    if re.search('[a-z] [a-z]', text) and '\\n' not in text:
        assert text.replace('\\"', '"') in pack, f'not translated: {text}'
for project in ('OptiScaler/OptiScaler.vcxproj', 'OptiScaler/OptiScaler.vcxproj.filters'):
    text = (ROOT / project).read_text(encoding='utf-8-sig')
    for name in ('DlssNr_SavedPresets.h', 'DlssNr_SavedPresets.cpp', 'DlssNr_SavedPresetsMenu.cpp'):
        assert text.count(f'..\\retoque\\dlssnr\\{name}"') == 1, name
print('PASS: menu guards, translations and project files')
