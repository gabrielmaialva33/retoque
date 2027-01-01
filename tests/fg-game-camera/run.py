#!/usr/bin/env python3
"""Compile production camera construction and input-frame mapping with real Streamline types."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
repo = here.parents[1]
source = (repo / 'OptiScaler/framegen/dlssg/DLSSG_Common.cpp').read_text()
dx12 = (repo / 'OptiScaler/framegen/dlssg/DLSSG_Dx12.cpp').read_text()


def function(signature, text):
    begin = text.index(signature)
    start = text.index('{', begin)
    depth, end = 1, start + 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}')
        end += 1
    return text[begin:end]


begin = source.index('    sl::Constants constData = {};')
end = source.index('    constData.jitterOffset.x', begin)
camera = source[begin:end]
# Keep the real forwarding statements and actual SetConstants argument; unrelated token/GPU work is fake.
extra = ''
if '_gameCamera.Apply' in source:
    start = source.index('    const bool gameCamera =')
    extra = source[start:source.index(';', start) + 1] + '\n    (void) gameCamera;\n'
forward = next(line for line in source.splitlines() if 'auto result = StreamlineProxy::Call(StreamlineProxy::SetConstants()' in line)
harness = (here / 'test.cpp').read_text()
frame_source = (repo / 'OptiScaler/framegen/IFGFeature.cpp').read_text()
frame_slices = ''
for signature in ('int IFGFeature::GetIndex()', 'UINT64 IFGFeature::StartNewFrame()',
                  'UINT64 IFGFeature::NextDispatchFrame()', 'int IFGFeature::GetDispatchIndex(', 'bool IFGFeature::IsActive()',
                  'bool IFGFeature::IsPaused()', 'bool IFGFeature::IsDispatched()',
                  'void IFGFeature::SetFrameCount(', 'void IFGFeature::SetPresentFrame(',
                  'UINT64 IFGFeature::FrameCount()'):
    frame_slices += function(signature, frame_source) + '\n'
harness = harness.replace('// @frame-counter@', frame_slices)
inputs = (repo / 'OptiScaler/inputs/FG/Streamline_Inputs.cpp').read_text()
header = (repo / 'OptiScaler/inputs/FG/Streamline_Inputs.h').read_text()
declarations = header[header.index('    // Camera position added up'):header.index('  public:')]
mapping = 'class Sl_Inputs { public:\n' + declarations + '\nvoid markPresent(uint64_t frameId);\n};\n'
for signature in ('static IFGFeature* CurrentOutput()', 'void Sl_Inputs::CheckForFrame(',
                  'int Sl_Inputs::IndexForFrameId(', 'void Sl_Inputs::CaptureGameCamera(', 'void Sl_Inputs::markPresent('):
    mapping += function(signature, inputs) + '\n'
harness = harness.replace('// @mapping@', mapping)
for name, tail in [('Deactivate', '    if (_isActive)'), ('ReleaseObjects', '    for (size_t')]:
    body = function('void DLSSG_' + ('Common' if name == 'Deactivate' else 'Dx12') + '::' + name + '()', source if name == 'Deactivate' else dx12)
    body = body[body.index('{') + 1:body.index(tail)]
    harness = harness.replace('// @' + name + '@', body)
assert 'CaptureGameCamera(fgOutput, frameId, data, dataFound);' in inputs
# Sl_Inputs registers its own frames; only Streamline 1 inputs, which have none, store through the output's frame.
assert 'SetGameConstants(' not in inputs
sl1 = (repo / 'OptiScaler/inputs/FG/Streamline_Inputs_Sl1_Dx12.cpp').read_text()
assert sl1.count('fgOutput->SetGameConstants(ToSl2(data));') == 1
# The near, far and FOV both inputs hand to the output: from the projection when it is one, else the game's values.
chooser = ('struct Chosen { CameraFrustum frustum; float cameraFar; };\n'
           'static bool IsTrue(sl::Boolean value) { return value == sl::Boolean::eTrue; }\n')
for name, text in (('ChooseSl2', inputs), ('ChooseSl1', sl1)):
    choice = text[text.index('CameraFrustum frustum {'):text.index('LOG_TRACE(', text.index('CameraFrustum frustum {'))]
    placeholder = text[text.index('const float cameraFar = '):]
    chooser += ('static Chosen ' + name + '(sl::Constants data)\n{\n' + choice + '(void) fromProjection;\n'
                + placeholder[:placeholder.index(';') + 1] + '\nreturn { frustum, cameraFar };\n}\n')
    assert 'SetCameraValues(frustum.nearPlane, cameraFar, frustum.verticalFov,' in text
    assert 'if (frustum.IsInfinite())' in text
harness = harness.replace('// @frustum@', chooser)
harness = harness.replace('// @SetGameConstants@', function('void DLSSG_Common::SetGameConstants(', source)
                          .replace('DLSSG_Common::', ''))
metadata = source[source.index('    constData.cameraMotionIncluded = '):source.index('    constData.orthographicProjection = ')]
harness = harness.replace('// @camera@', camera + metadata + '''
    constData.mvecScale = { 0.5f, 0.25f };
    constData.reset = sl::Boolean::eTrue;
    constData.motionVectorsDilated = sl::Boolean::eTrue;
''' + extra + '''
    Token token; auto* _frameToken = &token; int _viewport = 0;
''' + forward + '\n    (void)result; return received;')
projection = (repo / 'OptiScaler/framegen/CameraProjection.h').read_text()


def run(folder, unit, header):
    (folder / 'framegen').mkdir(parents=True)
    (folder / 'framegen/CameraProjection.h').write_text(header)
    (folder / 'SysUtils.h').write_text('#pragma once\n#include <cstring>\n')
    (folder / 'test.cpp').write_text(unit)
    subprocess.run(['g++', '-std=c++20', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-type-limits', '-pthread',
                    '-fsanitize=address,undefined', '-fno-omit-frame-pointer', '-I', str(folder), '-I', str(here),
                    '-I', str(repo / 'external/streamline'), '-I', str(repo / 'retoque'), str(folder / 'test.cpp'),
                    '-o', str(folder / 'test')], check=True)
    return subprocess.run([str(folder / 'test')], capture_output=True, text=True)


MUTANTS = {  # (in the header, text, replacement)
    'orthographic projection read': (False, 'data.orthographicProjection != sl::Boolean::eTrue &&', 'true &&'),
    'separate values left as sent': (False, 'CameraProjection::FixSeparateValues(frustum);', '(void) 0;'),
    'swapped planes kept': (True, 'frustum.nearPlane > frustum.farPlane)', 'false)'),
    'depth direction ignored': (True, 'std::abs(atOne) < std::abs(atZero)', 'false'),
    'infinite plane left to DirectXMath': (True, 'std::isfinite(zeroPlane) && std::isfinite(onePlane)', 'true'),
}
with tempfile.TemporaryDirectory(prefix='retoque-fg-camera-') as directory, ThreadPoolExecutor(3) as pool:
    production = pool.submit(run, Path(directory) / 'production', harness, projection)
    jobs = {}
    for number, (name, (in_header, old, new)) in enumerate(MUTANTS.items()):
        assert old in (projection if in_header else harness), name
        unit, header = ((harness, projection.replace(old, new)) if in_header else (harness.replace(old, new), projection))
        jobs[name] = pool.submit(run, Path(directory) / f'mutant{number}', unit, header)
    result = production.result()
    assert result.returncode == 0, result.stdout + result.stderr
    for name, job in jobs.items():
        assert job.result().returncode != 0, 'camera mutant survived: ' + name
print(f'PASS: camera frustum, forwarding and frame lifetime; {len(MUTANTS)} mutants rejected')
subprocess.run([sys.executable, str(here / 'nvngx_lifetime.py')], check=True)
