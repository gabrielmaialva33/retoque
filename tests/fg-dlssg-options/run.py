#!/usr/bin/env python3
"""Run production DLSSG option caching against the real Streamline SDK types."""
from pathlib import Path
import argparse
import re
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
repo = here.parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--baseline-config', help='read Config.cpp from a pinned git ref for the regression control')
args = parser.parse_args()


def function(signature, source):
    begin = source.index(signature)
    start = source.index('{', begin)
    depth, end = 1, start + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[begin:end]


source = (repo / 'OptiScaler/framegen/dlssg/DLSSG_Common.cpp').read_text()
header = (repo / 'OptiScaler/framegen/dlssg/DLSSG_Common.h').read_text()
hooks = (repo / 'OptiScaler/hooks/Streamline_Hooks.cpp').read_text()
config_header = (repo / 'OptiScaler/Config.h').read_text()
config = (subprocess.check_output(['git', '-C', str(repo), 'show',
                                   args.baseline_config + ':OptiScaler/Config.cpp'], text=True)
          if args.baseline_config else (repo / 'OptiScaler/Config.cpp').read_text())
state = (repo / 'OptiScaler/State.h').read_text()
# Use production cache declarations, not a separately maintained fake cache layout.
members = header[header.index('    // The DLSSG and Reflex options'):header.index('    sl::ViewportHandle')]
pending = next(line for line in header.splitlines() if 'bool _mfgReinitPending' in line)
unit = (here / 'fakes.h').read_text().replace('// @cache-members@', pending + '\n' + members)
queue = '\n'.join(line for line in header.splitlines() if 'sl::DLSSGQueueParallelismMode _' in line or 'bool _overVRAMBudget' in line)
unit = unit.replace('// @queue-members@', queue)
optional = config_header[config_header.index('enum HasDefaultValue'):config_header.index('constexpr inline int UnboundKey')]
unit = unit.replace('// @optional@', optional)
declarations = '\n'.join(re.search(r'^    CustomOptional<[^\n]+> ' + field + r'[^;]*;',
                                  config_header, re.M).group()
                         for field in ('FGEnabled', 'FGDLSSGForceDMFG'))
unit = unit.replace('// @fg-config@', declarations)
unit = unit.replace('// @fg-enums@', '\n'.join(function('enum class ' + name, state) + ';'
                                             for name in ('FGInput', 'FGOutput')))
for signature in ('bool Config::FGCanFollowGame(', 'bool Config::FGFollowsGame(', 'bool Config::IsFGEnabled('):
    unit += '\n' + function(signature, config)
unit += '\n' + function('void StreamlineHooks::applyMenuDlssgInterlock(', hooks)
unit += '\n' + function('void DLSSG_Common::LimitToProvider(', source)
unit += '\n' + function('void DLSSG_Common::FollowProvider(', source)
unit += '\n' + function('int DLSSG_Common::TargetCount(', source)
unit += '\n' + function('bool DLSSG_Common::SetOptions(', source)
unit += '\n' + (here / 'cases.cpp').read_text()
cases = ('unchanged', 'dlssg-retry', 'reflex-retry', 'generations', 'dlssg-generation-retry',
         'reflex-generation-retry', 'mfg-transition', 'mfg-off-retry', 'mfg-count-reversal', 'mfg-latest-count-retry',
         'mfg-menu-transition', 'menu', 'menu-detection', 'dynamic-reflex', 'fg-enabled-matrix', 'fg-enabled-toggles', 'live-count',
         'out-of-vram-note', 'queue-parallelism')
with tempfile.TemporaryDirectory(prefix='retoque-fg-dlssg-options-') as directory:
    cpp, binary = Path(directory) / 'test.cpp', Path(directory) / 'test'
    cpp.write_text(unit)
    subprocess.run(['g++', '-std=c++20', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-Wno-unused-parameter', '-Wno-unused-variable',
                    '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                    '-I', str(repo / 'external/streamline'), '-I', str(repo / 'retoque'), str(cpp), '-o',
                    str(binary)], check=True)
    results = [subprocess.run([str(binary), case]).returncode for case in cases]
    if any(results):
        sys.exit(1)
