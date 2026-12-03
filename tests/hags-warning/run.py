#!/usr/bin/env python3
"""HAGS warning for the DLSS FG / MFG unlockers (ShyVortex PR #46, ported to Retoque).

The pure rules in retoque/framegen/dlssg/HagsPolicy.h are compiled under ASan/UBSan and every rule is broken once
and must fail. The wiring is read off the source: getGpuInfo reads the real HAGS state through the D3DKMT trampoline
(never the spoofed export), only on Windows, logs it, and warns while a DLSS-G MFG unlocker drives the real runtime;
the frame generation menu shows the warning and greys the count override and the Ada preset; SpoofHAGS's default is
unchanged. No Windows, no NGX, no game.
"""
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
RULE = ROOT / 'retoque/framegen/dlssg/HagsPolicy.h'
FLAGS = ['g++', '-std=c++20', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
         '-fno-omit-frame-pointer']

UNIT = r'''
#include <framegen/dlssg/HagsPolicy.h>
#include <cstdio>
#include <cstring>
using namespace HagsPolicy;
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)
int main()
{
    // 1. Caps -> state. A failed query stays unknown, whatever the caps claim.
    CHECK(FromCaps(false, true, true) == HagsState::Unknown);
    CHECK(FromCaps(true, true, true) == HagsState::On);
    CHECK(FromCaps(true, true, false) == HagsState::Off);
    CHECK(FromCaps(true, false, false) == HagsState::NotSupported);

    // 2. Warn only on Windows, only for a known off / unsupported state, only with an unlocker owner.
    CHECK(ShouldWarn(false, HagsState::Off, true));          // Windows + off + unlocker
    CHECK(ShouldWarn(false, HagsState::NotSupported, true)); // Windows + unsupported + unlocker
    CHECK(!ShouldWarn(false, HagsState::On, true));          // on never warns
    CHECK(!ShouldWarn(false, HagsState::Unknown, true));     // query failure never warns
    CHECK(!ShouldWarn(true, HagsState::Off, true));          // Wine/Proton never warns
    CHECK(!ShouldWarn(false, HagsState::Off, false));        // no unlocker, no warning

    // 3. Text.
    CHECK(std::strcmp(StateName(HagsState::Off), "off") == 0);
    CHECK(std::strstr(WarningText(HagsState::Off), "Turn it on") != nullptr);
    CHECK(std::strstr(WarningText(HagsState::NotSupported), "Windows 10 2004") != nullptr);

    if (failures)
        return 1;
    std::puts("PASS: caps -> state, warn gate (Windows/Wine/unknown/unlocker), texts");
    return 0;
}
'''

MUTANTS = {
    'failed query becomes a state': ('if (!queried)\n        return HagsState::Unknown;', ''),
    'enabled ignored': ('if (hwSchEnabled)\n        return HagsState::On;', ''),
    'off/unsupported swapped': ('return hwSchSupported ? HagsState::Off : HagsState::NotSupported;',
                                'return hwSchSupported ? HagsState::NotSupported : HagsState::Off;'),
    'Wine warns too': ('if (isRunningOnLinux || !unlockerActive)', 'if (!unlockerActive)'),
    'unsupported no longer warns': ('return state == HagsState::Off || state == HagsState::NotSupported;',
                                    'return state == HagsState::Off;'),
}


def run(include_root, folder, expect_pass):
    (folder / 'unit.cpp').write_text(UNIT)
    built = subprocess.run(FLAGS + ['-I' + str(include_root), str(folder / 'unit.cpp'), '-o', str(folder / 'unit')],
                           capture_output=True, text=True)
    if built.returncode != 0:
        if expect_pass:
            raise SystemExit(built.stderr)
        return False
    ran = subprocess.run([str(folder / 'unit')], capture_output=True, text=True)
    if expect_pass and ran.returncode != 0:
        raise SystemExit(ran.stdout + ran.stderr)
    return ran.returncode == 0


def probe(source, start, end):
    a = source.index(start)
    b = source.index(end, a)
    return source[a:b]


# --- getGpuInfo wiring: real state through the trampoline, Windows only, logged, warned ---------------------------
dllmain = (ROOT / 'OptiScaler/dllmain.cpp').read_text()
reader = probe(dllmain, 'static HagsPolicy::HagsState ReadRealHagsState()', 'DWORD WINAPI getGpuInfo')
for guard in ('o_D3DKMTQueryAdapterInfo != nullptr',         # prefers the trampoline over the hooked export
              '? o_D3DKMTQueryAdapterInfo',                 # (the ternary's true branch is the trampoline)
              'D3DKMTOpenAdapterFromLuid',
              'KMTQAITYPE_WDDM_2_7_CAPS',                   # the WDDM 2.7 caps the spoof rewrites
              'gpu.vendorId != VendorId::Nvidia',           # the NVIDIA adapter only
              'closeAdapter(&close)',                       # the adapter handle is closed
              'HagsPolicy::FromCaps(queried, queried && caps.HwSchSupported, queried && caps.HwSchEnabled)'):
    assert guard in reader, f'ReadRealHagsState: {guard!r} not found'

gpu_info = probe(dllmain, 'DWORD WINAPI getGpuInfo', 'BOOL APIENTRY DllMain')
for guard in ('if (!state.isRunningOnLinux)\n        state.hagsState = ReadRealHagsState();',  # Windows only
              'state.hagsWarning = HagsPolicy::ShouldWarn(state.isRunningOnLinux, state.hagsState, MfgUnlockerActive());',
              'LOG_INFO("HAGS (hardware-accelerated GPU scheduling): {}", HagsPolicy::StateName(state.hagsState));',
              'LOG_WARN("DLSS FG unlocker: {}", HagsPolicy::WarningText(state.hagsState));'):
    assert guard in gpu_info, f'getGpuInfo: {guard!r} not found'

# The unlocker gate: Ada MFG unlock, or the sm86 / RTX 20-30 route (real DLSS-G + count override).
unlocker = probe(dllmain, 'static bool MfgUnlockerActive()', '// Real HAGS state of the primary NVIDIA adapter')
for guard in ('FGDLSSGAdaMfgUnlock.value_or_default()',
              'State::Instance().activeFgNvngx == FGNvngxReplacement::None',
              'FGDLSSGOverrideInterpolationCount.has_value()'):
    assert guard in unlocker, f'MfgUnlockerActive: {guard!r} not found'

# --- Menu wiring: amber warning + greyed controls, saved values untouched -------------------------------------------
menu = (ROOT / 'OptiScaler/menu/menu_common.cpp').read_text()
for guard in ('if (state.hagsWarning)',
              'ImGui::TextWrapped("%s", HagsPolicy::WarningText(state.hagsState));',
              'ImGui::BeginDisabled(state.hagsWarning ||',
              'DlssgPresetPolicy::RenderMenu(state.activeFgOutput == FGOutput::DLSSG ||',
              'state.hagsWarning);'):
    assert guard in menu, f'menu: {guard!r} not found'

preset_menu = (ROOT / 'retoque/framegen/dlssg/DlssgPresetMenu.h').read_text()
for guard in ('RenderMenu(bool nativeDlssg, bool disabled = false)', 'ImGui::BeginDisabled(disabled);'):
    assert guard in preset_menu, f'DlssgPresetMenu: {guard!r} not found'

# The spoof is untouched: SpoofHAGS still defaults to DLSS-G inputs only.
config = (ROOT / 'OptiScaler/Config.cpp').read_text()
assert ('SpoofHAGS.set_volatile_value(FGInput.value_or_default() == FGInput::NvngxFG ||'
        in config), 'SpoofHAGS default unchanged'

with tempfile.TemporaryDirectory(prefix='retoque-hags-warning-') as folder:
    folder = Path(folder)
    run(ROOT / 'retoque', folder, True)
    rule = RULE.read_text()
    survivors = []
    for index, (name, (old, new)) in enumerate(MUTANTS.items()):
        assert rule.count(old) == 1, f'mutant {name!r} no longer applies'
        root = folder / f'm{index}'
        (root / 'framegen/dlssg').mkdir(parents=True)
        (root / 'framegen/dlssg/HagsPolicy.h').write_text(rule.replace(old, new))
        if run(root, root, False):
            survivors.append(name)
    if survivors:
        raise SystemExit(f'mutants survived: {survivors}')
print(f'PASS: {len(MUTANTS)} rule mutants fail; trampoline read, Windows-only wiring, log, menu and SpoofHAGS default present')
