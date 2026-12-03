#!/usr/bin/env python3
"""FPS overlay sensor parsers (retoque/menu/overlay_sensor_parsers.h): the HWiNFO64 and MSI Afterburner shared-memory
parsers on good, cut short and hostile blocks, compiled under ASan/UBSan. The View bounds every read and strings stay
inside their fields; source guards check stdlib-only and project registration. No GPU, no Windows."""
from pathlib import Path
import re
import subprocess
import tempfile

here = Path(__file__).resolve().parent
root = here.parents[1]
retoque = root / 'retoque'
opti = root / 'OptiScaler'

parsers = (retoque / 'menu/overlay_sensor_parsers.h').read_text()
telemetry = (retoque / 'menu/overlay_telemetry.h').read_text()

# The parsers are pure: the standard library and the metrics header, nothing that needs Windows or a device.
includes = re.findall(r'#include\s*[<"]([^>"]+)[>"]', parsers)
allowed = {'overlay_telemetry.h', 'cctype', 'cmath', 'cstddef', 'cstdint', 'cstring', 'optional'}
assert set(includes) <= allowed, includes

# The metrics header is also pure and only forward-declares the production State.
telemetry_includes = re.findall(r'#include\s*[<"]([^>"]+)[>"]', telemetry)
assert set(telemetry_includes) <= {'cstdint', 'optional'}, telemetry_includes
assert 'class State;' in telemetry and '#include "State.h"' not in telemetry

# Every element and string is read through the bounded View.
assert 'View' in parsers and 'strnlen' in parsers

# Registered in the project, once each.
project = (opti / 'OptiScaler.vcxproj').read_text(encoding='utf-8-sig')
filters = (opti / 'OptiScaler.vcxproj.filters').read_text(encoding='utf-8-sig')
for file in ('overlay_telemetry.h', 'overlay_sensor_parsers.h'):
    assert project.count(f'<ClInclude Include="..\\retoque\\menu\\{file}" />') == 1, file
    assert filters.count(f'<ClInclude Include="..\\retoque\\menu\\{file}">') == 1, file
assert project.count('<ClCompile Include="..\\retoque\\menu\\overlay_telemetry.cpp" />') == 1

print('PASS: pure parsers, bounded reads, project registration', flush=True)

with tempfile.TemporaryDirectory(prefix='optiscaler-overlay-sensor-parsers-') as directory:
    binary = str(Path(directory) / 'test')
    subprocess.run(['g++', '-std=c++20', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer', '-I', str(retoque),
                    str(here / 'test.cpp'), '-o', binary], check=True)
    subprocess.run([binary], check=True)