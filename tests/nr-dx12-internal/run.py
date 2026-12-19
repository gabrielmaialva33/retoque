#!/usr/bin/env python3
"""Actual internal declarations, original owner definitions, two independent consumer TUs.

No D3D12 semantics: the verbatim header is compiled with platform/domain include stubs.
The DLL build is the real-header/MSVC gate; this host test specifically tests storage/linkage.
"""
from pathlib import Path
import hashlib
import json
import re
import os
import subprocess
import tempfile
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / '_support'))
from nr_sources import renderer_internal_header, renderer_source

HERE = Path(__file__).resolve().parent
header = renderer_internal_header()
# The stub's pass bound is the production one, so the fixture lays g_nr out as the DLL does.
production_passes = re.search(r'inline constexpr uint32_t MaxPasses = (\d+);',
                              (HERE.parents[1] / 'retoque/dlssnr/DlssNr_PassSettings.h').read_text())
assert production_passes and f'inline constexpr uint32_t MaxPasses = {production_passes[1]};' in \
    (HERE / 'platform.h').read_text(), 'platform.h MaxPasses differs from DlssNr_PassSettings.h'
source = renderer_source()
contract = json.loads((HERE / 'state-contract.json').read_text())
assert '#include "pch.h"' not in header
assert 'using namespace' not in header
assert 'namespace DlssNr::Dx12Internal\n{' in source
assert 'namespace DlssNr::Dx12Internal\n{' in header
names = re.findall(r'^extern .*?\b(g_\w+)', header, re.M)
extensions = contract.get('extensions', [])
extension_names = [entry['name'] for entry in extensions]
assert len(extension_names) == len(set(extension_names))
assert not set(extension_names) & set(contract['names'])
assert [name for name in names if name not in extension_names] == contract['names'], \
    'baseline shared state declarations changed/order drifted'
assert set(names) == set(contract['names']) | set(extension_names), 'unregistered shared state extension'
for extension in extensions:
    assert header.count(extension['declaration']) == 1, 'extension declaration changed'
    assert names.index(extension['name']) < names.index(extension['declaration_before'])
assert len(names) == len(set(names))
# Check actual definitions in original order, with original initializers. Skip function bodies.
definitions = []
baseline_definitions = []
seen = []
for match in re.finditer(r"^[A-Za-z_][^\n]*?\bg_\w+[\s\S]*?;", source, re.M):
    line = match[0]
    if '(' in line.split('g_')[0]:
        continue
    found = [n for n in re.findall(r'\bg_\w+', line) if n in names]
    if not found:
        continue
    assert not line.startswith(('static ', 'inline ', 'extern ')), line
    line = line.split(';')[0] + ';'
    definitions.append(line.replace('Dx12Internal::', ''))
    seen.extend(found)
    if not set(found) & set(extension_names):
        baseline_definitions.append(definitions[-1])
assert len(seen) == len(names) and len(seen) == len(set(seen)) and set(seen) == set(names), \
    f'missing/duplicate owner definition: {set(names)-set(seen)}, {set(seen)-set(names)}; count {len(seen)} / {len(names)}'
assert [name for name in seen if name not in extension_names] == contract['names'], \
    'baseline owner definition order drifted'
for extension in extensions:
    assert definitions.count(extension['definition']) == 1, 'extension owner definition changed'
    assert seen.index(extension['definition_after']) < seen.index(extension['name']) < seen.index(extension['definition_before'])
# Intentional 2026-11-19 ownership change: active callers hold the old composition during migration.
assert 'extern std::shared_ptr<DlssNr_Dx12> g_compose;' in header
assert 'std::shared_ptr<DlssNr_Dx12> g_compose;' in baseline_definitions
baseline_definitions = [line.replace('std::shared_ptr<DlssNr_Dx12> g_compose;',
                                     'std::unique_ptr<DlssNr_Dx12> g_compose;') for line in baseline_definitions]
normalize = lambda s: re.sub(r'\s+', '', s)
digest = hashlib.sha256(normalize('\n'.join(baseline_definitions)).encode()).hexdigest()
assert digest == contract['initializers_sha256'], 'shared initializers changed from pre-refactor'

with tempfile.TemporaryDirectory(prefix='nr-dx12-internal-') as tmp:
    out = Path(tmp)
    # A verbatim copy keeps quoted project includes from finding real Windows headers on this host.
    # Standard library includes remain real. No state/type text is rewritten for this link test.
    (out / 'DlssNr_Dx12_Internal.h').write_text(header)
    (out / 'platform.h').write_text((HERE / 'platform.h').read_text())
    for include in re.findall(r'^#include [<"]([^>"]+)[>"]', header, re.M):
        if include.endswith('.h'):
            p = out / include
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text('#pragma once\n')
    preamble = '#include "platform.h"\n#include "DlssNr_Dx12_Internal.h"\n'
    (out / 'owner.cpp').write_text(preamble + 'namespace DlssNr::Dx12Internal {\n' + '\n'.join(definitions) + '\n}\n')
    address = ',\n'.join('&' + name for name in names)
    for letter in ('a', 'b'):
        (out / f'{letter}.cpp').write_text(preamble + f'''
using namespace DlssNr::Dx12Internal;
const void* address_{letter}(unsigned i) {{
    static const void* values[] = {{ {address} }};
    return values[i];
}}
bool admit_owner_{letter}(ID3D12Device* device) {{
    std::lock_guard<std::mutex> lock(g_nrMutex);
    return g_nrDeviceOwner.Accept(device);
}}
void mutate_{letter}() {{
    std::lock_guard<std::mutex> lock(g_nrMutex);
    ++g_cadenceEvaluations;
    ++g_nrScratchGeneration;
    g_nr.width += 7;
    g_pre.width += 11;
    g_presentFlip += 13;
    g_sourceIsPresent = true;
}}
''')
    (out / 'main.cpp').write_text(preamble + f'''
#include <cassert>
using namespace DlssNr::Dx12Internal;
const void* address_a(unsigned); const void* address_b(unsigned);
void mutate_a(); void mutate_b();
bool admit_owner_a(ID3D12Device*); bool admit_owner_b(ID3D12Device*);
int main() {{
    const void* expected[] = {{ {address} }};
    for (unsigned i = 0; i < {len(names)}; ++i) {{
        assert(address_a(i) == expected[i]);
        assert(address_b(i) == expected[i]);
    }}
    ID3D12Device device, other;
    assert(g_nrDeviceOwner.device == nullptr);
    assert(admit_owner_a(&device) && device.refs == 2);
    assert(admit_owner_b(&device) && device.refs == 2);
    assert(!admit_owner_b(&other) && other.refs == 1 && g_nrDeviceOwner.device == &device);
    g_nrDeviceOwner.Reset();
    assert(device.refs == 1 && other.refs == 1);
    const auto evals = g_cadenceEvaluations, generation = g_nrScratchGeneration;
    mutate_a(); mutate_b();
    assert(g_cadenceEvaluations == evals + 2 && g_nrScratchGeneration == generation + 2);
    assert(g_nr.width == 14 && g_pre.width == 22 && g_presentFlip == 26);
    assert(g_sourceIsPresent.load());
}}
''')
    flags = ['g++', '-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror', '-pthread', '-I' + tmp]
    objects = []
    for name in ('owner', 'a', 'b', 'main'):
        obj = out / f'{name}.o'
        subprocess.run(flags + ['-c', str(out / f'{name}.cpp'), '-o', str(obj)], check=True)
        objects.append(str(obj))
    exe = out / 'identity'
    subprocess.run(flags + objects + ['-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
    # The consumers must not silently own storage: removing the one owner must fail to link.
    # The linker's diagnostics are localized; the negative controls read them in the C locale.
    c_locale = dict(os.environ, LC_ALL='C', LANG='C')
    negative = subprocess.run(flags + objects[1:] + ['-o', str(out / 'missing-owner')], capture_output=True,
                              env=c_locale)
    assert negative.returncode != 0 and b'undefined reference' in negative.stderr
    assert b'g_nrDeviceOwner' in negative.stderr, 'new owner must require the owner TU'
    # A second owner must likewise be diagnosed, not hidden by internal/inline linkage.
    negative = subprocess.run(flags + objects + [objects[0], '-o', str(out / 'duplicate-owner')], capture_output=True,
                              env=c_locale)
    assert negative.returncode != 0 and b'multiple definition' in negative.stderr
    assert b'g_nrDeviceOwner' in negative.stderr, 'new owner must reject duplicate storage'

# Functions moved out of the main unit: one definition each, in the unit that owns it (function-owners.json).
from nr_sources import renderer_paths  # noqa: E402
units = {p.name: p.read_text(encoding='utf-8-sig') for p in renderer_paths()}
owners = json.loads((HERE / 'function-owners.json').read_text())['owners']
moved = 0
for unit, signatures in owners.items():
    assert unit in units, f'{unit} is listed as an owner but is not a renderer unit'
    for signature in signatures:
        homes = [name for name, text in units.items() if signature in text]
        assert homes == [unit] and units[unit].count(signature) == 1, f'{signature!r} defined in {homes}, not once in {unit}'
        moved += 1
print(f'PASS: {len(contract["names"])} baseline + {len(extension_names)} explicit extension shared objects, separate-TU identity/mutations, missing/duplicate owner controls; '
      f'{moved} moved functions defined once in their owning unit')

# Resource extraction contract: same helper definitions, allowing clang-format whitespace only.
resource_contract = json.loads((HERE / 'resource-contract.json').read_text())
resource_source = units['DlssNr_Dx12_Resources.cpp']
for name, expected in resource_contract['definitions'].items():
    match = re.search(r'^([\w:*]+ ' + name + r'\([^;{]*\))\s*\{', resource_source, re.M)
    assert match, f'missing resource definition: {name}'
    start = resource_source.index('{', match.start())
    level, end = 1, start + 1
    while level:
        level += (resource_source[end] == '{') - (resource_source[end] == '}')
        end += 1
    actual = hashlib.sha256(normalize(resource_source[match.start():end]).encode()).hexdigest()
    assert actual == expected, f'{name} changed from {resource_contract["base"]}'
assert 'uint64_t g_nrScratchGeneration = 1;' in units['DlssNr_Dx12.cpp']
assert 'bool DescriptorReuseAvailable()' in units['DlssNr_Dx12.cpp']
print('PASS: resource helper baselines and explicit hardening updates pinned; scratch generation/descriptor reuse remain in core')

# Every extracted present-guide body is pinned, with reviewed updates recorded separately.
present_contract = json.loads((HERE / 'present-guides-contract.json').read_text())
present_owner = 'DlssNr_Dx12_PresentGuides.cpp'
from present_contract import definition_pattern, present_body, present_digest  # noqa: E402
def check_present(name, expected, candidates):
    pattern = definition_pattern(name)
    homes = [unit for unit, text in candidates.items() for _ in pattern.finditer(text)]
    assert homes == [present_owner], f'{name}: expected one in {present_owner}, found {homes}'
    assert present_digest(present_body(candidates[present_owner], name)) == expected, f'{name}: base body changed'
assert present_digest('int f() { return a - -b; }') != present_digest('int f() { return a--b; }')
assert present_digest('int f() { return x + +y; }') != present_digest('int f() { return x++y; }')
assert present_digest('int f(){return a - -b;}') == present_digest('int f ( ) { return a - - b ; }')
check_present('CaptureGuides', present_contract['definitions']['CaptureGuides'],
              {**units, present_owner: units[present_owner] + '\nif (CaptureGuides(x)) { }\n'})
for name, expected in present_contract['definitions'].items():
    check_present(name, expected, units)
# 2026-11-26: the bridge wrapper latches a reset before capture admission; its resource/copy body stays pinned.
bridge_reset = present_body(units[present_owner], 'CaptureBridgedGuides')
bridge_reset = bridge_reset.replace(
    '    const auto frame = GatherGuideFrame(params);\n'
    '    PresentReset::Instance().Observe(Config::Instance()->DlssNrEnabled.value_or_default(), frame.Reset);\n'
    '    return CaptureGuides(cmdList, source, frame);',
    '    return CaptureGuides(cmdList, source, GatherGuideFrame(params));')
assert present_digest(bridge_reset) == '328ea6beb2b62c4d8d2ab8cfc952882e1994291da86f376c315c37d79ac6c6ca', 'bridge capture changed beyond reset forwarding'
# Private helpers are defined in Dx12Internal; feature APIs stay in DlssNr.
public_present = {'CaptureBridgedGuides', 'BridgePresentedExtent', 'CapturedPresentGuides',
                  'AbandonCapturedGuides', 'NotePresentGuideFallback', 'PresentGuidesLine'}
private_prefix = 'namespace Dx12Internal\n{\n'
for name in present_contract['definitions']:
    position = definition_pattern(name).search(units[present_owner]).start()
    is_private = units[present_owner][position - len(private_prefix):position] == private_prefix
    assert is_private == (name not in public_present), f'{name} has the wrong namespace'
assert header.index('namespace DlssNr::Dx12Internal\n{') < header.index('struct GuideAsk\n') < \
       header.index('} // namespace DlssNr::Dx12Internal')
assert units['DlssNr_Dx12.cpp'].count('long long Dx12Internal::NowMs()') == 1
# The contract must reject missing/duplicate definitions and changed copy/track decisions.
body = present_body(units[present_owner], 'CaptureGuides')
expected = present_contract['definitions']['CaptureGuides']
# 12a23174 adds only observer bookkeeping. Keep an independent pin on every original
# decision/copy/track token, as well as the updated full-body pin above.
capture_base = body
# Strip only the reviewed Step 2 selection, size accounting and post-copy capacity changes.
# The full-body digest above independently covers every stripped token.
def restore(start, end, original=''):
    global capture_base
    a = capture_base.index(start)
    b = capture_base.index(end, a)
    capture_base = capture_base[:a] + original + capture_base[b:]

restore('    const bool enabled = Config::Instance()->DlssNrPresentGuideGrowth', '    if (slot >=',
        '    const size_t slot = g_presentGuideRing.AcquireForRecord(isReadInFlight, isWriteInFlight, isShapeMatch, &acquire);\n')
capture_base = capture_base.replace('replaceMotion || growing)', 'replaceMotion)')
restore('    uint64_t depthBytes = 0, motionBytes = 0;', '    Microsoft::WRL::ComPtr<ID3D12Resource> newDepth;')
restore('        // An optional extra allocation', '        if (candDepth == nullptr &&')
capture_base = capture_base.replace(' && slot < PresentGuides::kMinRingSize)', ')')
restore('    if (enabled && (needDepth || needMotion))', '    device->Release();',
        '    const uint64_t nextDepthBytes = needDepth ? PresentGuideCloneBytes(device, newDepth.Get()) : clone.depthBytes;\n'
        '    const uint64_t nextMotionBytes = needMotion ? PresentGuideCloneBytes(device, newMotion.Get()) : clone.motionBytes;\n')
capture_base = capture_base.replace('clone.depthBytes = depthBytes;', 'clone.depthBytes = nextDepthBytes;')
capture_base = capture_base.replace('clone.motionBytes = motionBytes;', 'clone.motionBytes = nextMotionBytes;')
restore('    if (growing)', '    StampPresentGuide(')
restore('    if (trim && g_presentGuideRing.TryRetireLast', '    NoteGuideCapture(')
assert present_digest(capture_base) == '9a2976e7525e90953f43930079ad4ddd9309e176852519b883848d7a37d32882'
# b1 admission and owned source references reuse the existing retirement proof; every old token stays pinned.
for addition in ('    // All tag metadata is rechecked under the same lock as the ring, before allocation or GPU recording.\n    if (source.output.streamline &&\n        (!SlPresent::Enabled() || slGuides.ambiguous || slGuides.device != device ||\n         slGuides.width != source.output.outputWidth || slGuides.height != source.output.outputHeight ||\n         SlUpscalerCaptured(g_guideIdentity.tracker.Epoch()) ||\n         !slGuides.frames.Capture(source.output.slToken, source.output.slRevision, g_guideIdentity.tracker.Epoch())))\n    {\n        device->Release();\n        return false;\n    }\n', '    if (source.output.streamline && !SlSourceRetirementCapacity(2 + size_t(replaceDepth) + size_t(replaceMotion)))\n    {\n        device->Release();\n        NoteGuideCapture(DlssNr::PresentGuideIdentity::ProducerReason::RetiredCap, acquire, ResidentGuideBytes(),\n                         ParkedGuideBytes());\n        return false;\n    }\n\n', '    if (source.output.streamline)\n    {\n        // Track succeeded and retirement capacity was reserved before any AddRef/copy. ParkNrClone consumes\n        // these references; release requires Settled on captureWriteUsage, including reset/replay/device loss.\n        ID3D12Resource* retainedDepth = depth;\n        ID3D12Resource* retainedMotion = motion;\n        retainedDepth->AddRef();\n        retainedMotion->AddRef();\n        ParkNrClone(retainedDepth, clone.captureWriteUsage, true);\n        ParkNrClone(retainedMotion, clone.captureWriteUsage, true);\n    }\n\n'):
    assert capture_base.count(addition) == 1
    capture_base = capture_base.replace(addition, '', 1)
for addition in (
    '    DlssNr::PresentDepthDx12::InternalScope depthInternal;\n',
    '    DlssNr::PresentDepthDx12::Captured(slot, source.depth, frame.DepthInverted,\n'
    '                                       frame.DepthSubrectBaseX == 0 && frame.DepthSubrectBaseY == 0 &&\n'
    '                                           frame.RenderSubrectWidth == depthDesc.Width &&\n'
    '                                           frame.RenderSubrectHeight == depthDesc.Height);\n',
):
    assert capture_base.count(addition) == 1
    capture_base = capture_base.replace(addition, '', 1)
assert present_digest(capture_base) == '8dc612390c29321209cd383905adbbd3b0d5895e7295ebf0e8905a9a114ebe48', \
    'CaptureGuides changed beyond the reviewed observer additions'
for candidate in (units[present_owner].replace(body, '', 1), units[present_owner] + '\n' + body,
                  units[present_owner].replace('if (!trackedNow)', 'if (trackedNow)', 1),
                  units[present_owner].replace('DlssNr::Submission::Track(cmdList, clone.writeUsage) &&',
                                               'DlssNr::Submission::Track(cmdList, clone.writeUsage) ||', 1),
                  units[present_owner].replace(
                      'DlssNr::Submission::Track(cmdList, clone.writeUsage) &&\n                            DlssNr::Submission::Track(cmdList, clone.captureWriteUsage)',
                      'DlssNr::Submission::Track(cmdList, clone.captureWriteUsage) &&\n                            DlssNr::Submission::Track(cmdList, clone.writeUsage)', 1),
                  units[present_owner].replace('!PresentGuideRetirementCapacity()', 'true'),
                  units[present_owner].replace('!AdmitGuideAllocation(', 'AdmitGuideAllocation(', 1),
                  units[present_owner].replace('isReadInFlight, isWriteInFlight, isShapeMatch',
                                               'isReadInFlight, isReadInFlight, isShapeMatch', 1)):
    assert candidate != units[present_owner]
    try:
        check_present('CaptureGuides', expected, {**units, present_owner: candidate})
    except AssertionError:
        pass
    else:
        raise AssertionError('present-guide negative control escaped')
print(f'PASS: {len(present_contract["definitions"])} present-guide owners and immutable bodies; missing/duplicate/decision/tracking order mutations rejected')
