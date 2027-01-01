#!/usr/bin/env python3
"""Production menu_overlay_vk.cpp against fake Vulkan/ImGui/Win32: the menu's swapchain lifecycle contract."""
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
FAKES = HERE / 'fake_include'

overlay = (ROOT / 'OptiScaler/menu/menu_overlay_vk.cpp').read_text()
hooks = (ROOT / 'OptiScaler/hooks/Vulkan_Hooks.cpp').read_text()

# Fake logging discards the arguments, so compilation alone cannot catch a lost production include.
if 'magic_enum::' in overlay and '#include <magic_enum.hpp>' not in overlay:
    sys.exit('FAIL: the Vulkan overlay uses magic_enum without its header')

# The surface hook's menu block, verbatim from hkvkCreateWin32SurfaceKHR: read-then-act on the
# menu's window, the act re-checking under the overlay's locks. Sliced from its opening `if` to the
# brace that closes it.
anchor = '        if (!MenuOverlayVk::OnOtherWindow(pCreateInfo->hwnd) &&\n'
if hooks.count(anchor) != 1:
    sys.exit('FAIL: the surface hook no longer filters with MenuOverlayVk::OnOtherWindow(pCreateInfo->hwnd) once')
start = hooks.index(anchor)
end = hooks.index('\n        }\n', start) + len('\n        }\n')
surface = hooks[start:end]
if 'MenuOverlayVk::DestroyVulkanObjects(false, pCreateInfo->hwnd))' not in surface or \
        '_hwnd = pCreateInfo->hwnd;' not in surface:
    sys.exit('FAIL: the surface hook block changed shape: ' + surface)

# The swapchain hook reaches the overlay only after a successful driver create. cases.cpp's
# GameCreateSwapchain models exactly that, so hold the production hook to it.
create = hooks[hooks.index('VALIDATE_HOOK(hkvkCreateSwapchainKHR,'):]
create = create[:create.index('\nVALIDATE_HOOK(', 1)]
call = create.index('MenuOverlayVk::CreateSwapchain(')
gate = create.rindex('if (result == VK_SUCCESS && device != VK_NULL_HANDLE && pCreateInfo != nullptr && *pSwapchain != '
                     'VK_NULL_HANDLE', 0, call)
body = create[create.index('{', gate) + 1:call]
depth = 0
for ch in body:
    depth += {'{': 1, '}': -1}.get(ch, 0)
    if depth < 0:
        break
if depth < 0 or create.count('MenuOverlayVk::CreateSwapchain(') != 1:
    sys.exit('FAIL: MenuOverlayVk::CreateSwapchain is no longer called once, inside the driver-success block')
print('PASS: source shape: the overlay sees only successful creates; the surface hook block is sliced verbatim', flush=True)

# FM-01: OnOtherWindow reads MenuCommon's window and inited flag before the overlay's locks, and the
# DX backend writes them without those locks. The fake keeps MenuCommon's storage type (a plain HWND and
# bool) and reads it with the production getters' own expressions; the writers must be atomic too.
common_h = (ROOT / 'OptiScaler/menu/menu_common.h').read_text()
common = (ROOT / 'OptiScaler/menu/menu_common.cpp').read_text()
getters = {}
for name, field, fake in (('IsInited', '_isInited', 'g_menuInited'), ('Handle', '_handle', 'g_menuHandle')):
    found = re.search(r'^    static \w+ ' + name + r'\(\) \{ return (.+); \}$', common_h, re.M)
    if not found or 'std::atomic_ref<' not in found.group(1):
        sys.exit(f'FAIL: MenuCommon::{name}() no longer reads {field} through std::atomic_ref')
    getters[name] = found.group(1).replace(field, fake)
    if (re.search(r'^\s+' + field + r' = ', common, re.M) or
            common.count(f'std::atomic_ref<{"HWND" if field == "_handle" else "bool"}>({field}).store(') != 2):
        sys.exit(f'FAIL: MenuCommon::Init and Shutdown no longer both store {field} through std::atomic_ref')
fakes = (HERE / 'fakes.cpp').read_text()
fakes = fakes.replace('PRODUCTION_INITED_READ', getters['IsInited']).replace('PRODUCTION_HANDLE_READ', getters['Handle'])
assert 'PRODUCTION_INITED_READ' not in fakes and 'PRODUCTION_HANDLE_READ' not in fakes
print('PASS: source shape: MenuCommon publishes its window and inited flag through std::atomic_ref', flush=True)

vkfeature = (ROOT / 'OptiScaler/framegen/IFGFeature_Vk.cpp').read_text()
srgb = vkfeature[vkfeature.index('VkFormat IFGFeature_Vk::WithoutSrgb('):vkfeature.index('static VkFormat VelocityFormat(')]
create_body = overlay[overlay.index('void MenuOverlayVk::CreateSwapchain('):]
assert create_body.index('_vkPresentMutex') < create_body.index('_vkCleanMutex') < \
       create_body.index('MenuOverlayVkPolicy::ShouldTakeOver(') < create_body.index('DestroyVulkanObjectsLocked(false)')
present_body = overlay[overlay.index('VkResult MenuOverlayVk::QueuePresent('):overlay.index('void MenuOverlayVk::CreateSwapchain(')]
assert present_body.index('pSwapchains[0] != _menuSwapchain') < present_body.index('_vkLastOwnerPresentMs =')
assert overlay.count('_vkLastOwnerPresentMs = VulkanOverlayNowMs();') == 2
assert '_vkObjectsMutex' not in overlay, 'the port must retain the two existing lock domains'
print('PASS: source shape: owner policy is inside the existing locks and before the existing drain', flush=True)
unit = overlay + '\n' + srgb + fakes + '\n'
unit += ('// ---- sliced from Vulkan_Hooks.cpp hkvkCreateWin32SurfaceKHR ----\n'
         'static HWND _hwnd = nullptr;\nstruct FakeSurfaceInfo { HWND hwnd; };\n'
         'static void SurfaceHookTail(const FakeSurfaceInfo* pCreateInfo)\n{\n' + surface + '}\n\n')
unit += (HERE / 'cases.cpp').read_text()

cxx = os.environ.get('CXX', 'g++')
with tempfile.TemporaryDirectory(prefix='retoque-vulkan-menu-lifecycle-') as tmp:
    cpp, exe = Path(tmp) / 'unit.cpp', Path(tmp) / 'unit'
    command = [cxx, '-std=c++20', '-pthread', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
               '-Wno-unused-parameter', '-Wno-unused-function', '-Wno-missing-field-initializers',
               '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer',
               '-I', str(ROOT / 'external/magic_enum/include/magic_enum'),
               '-I', str(FAKES), '-I', str(ROOT / 'retoque'), '-I', str(ROOT / 'OptiScaler'),
               '-I', str(ROOT / 'OptiScaler/menu'), '-I', str(ROOT / 'OptiScaler/include'),
               '-I', str(ROOT / 'external/vulkan/include'), str(cpp), '-o', str(exe)]
    cpp.write_text(unit)
    subprocess.run(command, check=True)
    result = subprocess.run([str(exe)], timeout=120)
    if result.returncode:
        sys.exit(result.returncode)

    # Allowing every foreign device to take over must fail the fresh-small ownership cases.
    mutated_overlay = overlay.replace('if (!MenuOverlayVkPolicy::ShouldTakeOver(',
                                      'if (false && MenuOverlayVkPolicy::ShouldTakeOver(', 1)
    assert mutated_overlay != overlay
    cpp.write_text(unit.replace(overlay, mutated_overlay, 1))
    subprocess.run(command, check=True)
    rejected = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)
    if rejected.returncode == 0:
        sys.exit('FAIL: foreign-device always-takeover mutant survived')
    print('PASS: foreign-device always-takeover mutant rejected', flush=True)
