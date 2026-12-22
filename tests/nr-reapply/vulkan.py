#!/usr/bin/env python3
"""DlssNr_Reapply_Vk and its SPIR-V on this machine's Vulkan devices, natively, with synchronization validation.

Run by hand: needs a GPU and the Khronos validation layer, so it is not part of the host suite.
VULKAN_HEADERS overrides external/vulkan/include.
"""
import os
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
HEADERS = os.environ.get('VULKAN_HEADERS', ROOT / 'external/vulkan/include')

with tempfile.TemporaryDirectory(prefix='nr-reapply-vk-') as temporary:
    folder = Path(temporary)
    (folder / 'pch.h').write_text('#pragma once\n#include <vulkan/vulkan.h>\n')
    subprocess.run(['g++', '-std=c++20', '-O1', '-g', '-Wall', '-Wextra', '-Wno-missing-field-initializers',
                    '-I', folder, '-I', ROOT / 'retoque', '-I', HEADERS, HERE / 'vulkan.cpp',
                    ROOT / 'retoque/shaders/dlssnr/DlssNr_Reapply_Vk.cpp', '-l:libvulkan.so.1', '-o', folder / 'run'],
                   check=True)
    raise SystemExit(subprocess.run([folder / 'run']).returncode)
