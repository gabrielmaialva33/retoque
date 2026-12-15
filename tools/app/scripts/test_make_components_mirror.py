#!/usr/bin/env python3
"""Synthetic LSFG mirror-package contracts; no proprietary input, network or publication."""
from __future__ import annotations

import hashlib
import importlib.util
import io
import json
from pathlib import Path
import struct
import tempfile
import unittest
import zipfile

SPEC = importlib.util.spec_from_file_location("build_components_mirror", Path(__file__).with_name("build-components-mirror.py"))
mirror = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(mirror)


def x64_dll() -> bytes:
    data = bytearray(90)
    data[:2] = b"MZ"
    struct.pack_into("<I", data, 60, 64)
    data[64:68] = b"PE\0\0"
    struct.pack_into("<H", data, 68, 0x8664)
    struct.pack_into("<H", data, 84, 2)
    struct.pack_into("<H", data, 86, 0x2000)
    struct.pack_into("<H", data, 88, 0x20B)
    return bytes(data)


class LsfgMirrorTests(unittest.TestCase):
    def fixture(self, root: Path) -> tuple[Path, Path, str]:
        source = root / "source"
        cache = root / "cache"
        source.mkdir()
        cache.mkdir()
        dll = x64_dll()
        (source / "lsfg-vk.dll").write_bytes(dll)
        digest = hashlib.sha256(dll).hexdigest()
        shader = b"DXBC synthetic shader container padding"
        shader_hash = hashlib.sha256(shader).hexdigest()
        for rid in range(99):
            (cache / f"{rid}.cso").write_bytes(shader)
        (cache / "manifest.json").write_text(json.dumps({
            "pipeline": "synthetic-pipeline",
            "dll_sha256": digest,
            "shaders": [shader_hash] * 99,
        }))
        (cache / "layout.json").write_text(json.dumps({str(rid): {} for rid in range(99)}))
        return source, cache, digest

    def test_package_is_deterministic_and_allowlisted(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            source, cache, digest = self.fixture(Path(temporary))
            first = mirror.lsfg_archive(source, cache, digest, "synthetic-pipeline")
            second = mirror.lsfg_archive(source, cache, digest, "synthetic-pipeline")
            self.assertEqual(first, second)
            with zipfile.ZipFile(io.BytesIO(first)) as archive:
                self.assertEqual(len(archive.infolist()), 102)
                self.assertEqual(
                    set(archive.namelist()),
                    {f"cache/{rid}.cso" for rid in range(99)}
                    | {"cache/manifest.json", "cache/layout.json", "source/lsfg-vk.dll"},
                )
                for info in archive.infolist():
                    self.assertEqual(info.date_time, (1980, 1, 1, 0, 0, 0))
                    self.assertEqual(info.external_attr >> 16, 0o100644)
                self.assertEqual(archive.read("source/lsfg-vk.dll"), x64_dll())

    def test_changed_shader_and_missing_explicit_inputs_are_refused(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source, cache, digest = self.fixture(root)
            (cache / "42.cso").write_bytes(b"DXBC changed")
            with self.assertRaisesRegex(SystemExit, "shader 42"):
                mirror.lsfg_archive(source, cache, digest, "synthetic-pipeline")
            with self.assertRaisesRegex(SystemExit, "exceeds 4 bytes"):
                mirror.read_input(cache / "42.cso", 4)
            with self.assertRaisesRegex(SystemExit, "requires --lsfg-source and --lsfg-cache"):
                mirror.lsfg(root / "out", None, None)


if __name__ == "__main__":
    unittest.main()
