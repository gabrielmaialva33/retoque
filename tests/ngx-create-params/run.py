#!/usr/bin/env python3
"""The DLSS and Ray Reconstruction create overrides reach NGX and leave the game's parameter block as it was."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
UPSCALERS = ROOT / 'OptiScaler/upscalers'

# The overrides as each feature writes them, and nothing else in the block that outlives the create unnoticed
overrides = {}
for feature in ('dlss/DLSSFeature', 'dlssd/DLSSDFeature'):
    text = (UPSCALERS / f'{feature}.cpp').read_text()
    found = re.search(r'    for \(auto name : \{ NVSDK_NGX_Parameter_ResourceAllocCallback.*?'
                      r'InParameters->Set\(NVSDK_NGX_Parameter_FreeMemOnReleaseFeature, 1\);\n', text, re.S)
    assert found, feature
    overrides[feature] = found.group(0)
    for api in ('Dx11', 'Dx12', 'Vk'):
        create = (UPSCALERS / f'{feature}_{api}.cpp').read_text()
        # Same scope as the create call: directly before the overrides, at their indentation
        assert len(re.findall(r'^( +)const NgxCreateParamsRestore restoreParams\(InParameters\);\n'
                              r'\1ProcessInitParams\(InParameters\);\n', create, re.M)) == 1, f'{feature}_{api}'
        assert create.count('ProcessInitParams(') == 1, f'{feature}_{api}'

header = (ROOT / 'retoque/proxies/NgxCreateParamsRestore.h').read_text()
MUTANTS = {
    'callbacks not restored': ('            _params->Set(kCallbacks[i], _callbacks[i]);\n', '            (void) i;\n'),
    'FreeMemOnReleaseFeature not restored': (
        '        _params->Set(NVSDK_NGX_Parameter_FreeMemOnReleaseFeature, _freeMem);\n', ''),
}


def run(folder, name, feature, header):
    folder = Path(folder) / name
    (folder / 'proxies').mkdir(parents=True)
    (folder / 'proxies/NgxCreateParamsRestore.h').write_text(header)
    cpp, binary = folder / 'unit.cpp', folder / 'unit'
    cpp.write_text((HERE / 'cases.cpp').read_text().replace('// @overrides@', overrides[feature]))
    subprocess.run(['g++', '-std=c++20', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', '-I', str(folder), '-isystem',
                    str(ROOT / 'external/nvngx_dlss_sdk'), str(cpp), '-o', str(binary)], check=True)
    return subprocess.run([str(binary)], capture_output=True, text=True)


with tempfile.TemporaryDirectory(prefix='ngx-create-params-') as folder, ThreadPoolExecutor(4) as pool:
    production = {f: pool.submit(run, folder, Path(f).name, f, header) for f in overrides}
    mutants = {}
    for index, (name, (old, new)) in enumerate(MUTANTS.items()):
        assert header.count(old) == 1, name
        mutants[name] = pool.submit(run, folder, f'mutant{index}', 'dlss/DLSSFeature', header.replace(old, new))
    for feature, job in production.items():
        result = job.result()
        print(f'{feature}: {result.stdout}{result.stderr[-3000:]}', end='')
        if result.returncode:
            raise SystemExit('FAIL: ' + feature)
    for name, job in mutants.items():
        result = job.result()
        if result.returncode == 0 or 'the game\'s next feature' not in result.stderr:
            raise SystemExit(f'FAIL: mutant survived: {name}\n{result.stderr[-2000:]}')
        print('PASS: mutant rejected: ' + name)
