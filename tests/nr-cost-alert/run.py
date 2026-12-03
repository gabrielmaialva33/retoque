#!/usr/bin/env python3
"""NR cost alert (docs/dlssnr/design/nr-cost-alert.md): the pure trigger rule in retoque/dlssnr/DlssNr_CostAlert.h
compiled under ASan/UBSan and driven over synthetic observations (sustained over threshold, hysteresis, no trigger on
unknown data, once per session or until settings change, bounded per-tick credit). Source guards: stdlib-only, the
notice names the existing controls, and the menu wiring is in place. No GPU, no timing collector."""
from pathlib import Path
import re
import subprocess
import tempfile

here = Path(__file__).resolve().parent
root = here.parents[1]
retoque = root / 'retoque'
opti = root / 'OptiScaler'

header = (retoque / 'dlssnr/DlssNr_CostAlert.h').read_text()

# Pure: the standard library and nothing else, so the host can hold the production rule.
includes = re.findall(r'#include\s*[<"]([^>"]+)[>"]', header)
assert includes and all('/' not in name and '.' not in name for name in includes), includes

# The wording names the controls the notice tells the user to lower; it must not invent a new control or write Config.
assert 'Working Scale' in header and 'Cadence' in header and 'Passes' in header
assert 'Config' not in header.replace('// Menu-facing runtime, defined in DlssNr_Menu.cpp.', '').replace(
    'class Config;', '').replace('void CostAlertTick(Config* config', '')

# The rule never triggers on unknown data and never persists a dismiss across a settings change.
assert 'o.fresh' in header and 'sustainedMs_ = 0.0' in header and 'generation_' in header

# Registered in the project, once.
project = (opti / 'OptiScaler.vcxproj').read_text(encoding='utf-8-sig')
filters = (opti / 'OptiScaler.vcxproj.filters').read_text(encoding='utf-8-sig')
assert project.count('<ClInclude Include="..\\retoque\\dlssnr\\DlssNr_CostAlert.h" />') == 1
assert filters.count('<ClInclude Include="..\\retoque\\dlssnr\\DlssNr_CostAlert.h">') == 1

# The menu wiring: ticked every frame from the shell, rendered with a dismiss button in the NR panel.
common = (opti / 'menu/menu_common.cpp').read_text()
menu = (retoque / 'dlssnr/DlssNr_Menu.cpp').read_text()
assert common.count('DlssNr::CostAlertTick(ctx.config, _isVisible, ctx.frameTime, ctx.baseFrameTimeMs, ctx.now);') == 1
assert 'void CostAlertTick(Config* config, bool visible, double frameTimeMs, double baseFrameTimeMs, double nowMs)' in menu
assert 'CostAlertShown()' in menu and 'CostAlertDismiss()' in menu

print('PASS: pure rule, notice wording, project registration and menu wiring', flush=True)

with tempfile.TemporaryDirectory(prefix='optiscaler-nr-cost-alert-') as directory:
    binary = str(Path(directory) / 'test')
    subprocess.run(['g++', '-std=c++20', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer', '-I', str(retoque),
                    str(here / 'test.cpp'), '-o', binary], check=True)
    subprocess.run([binary], check=True)