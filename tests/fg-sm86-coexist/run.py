#!/usr/bin/env python3
"""Exercise the production sm86 coexistence decisions on the host, without any mod files."""
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
FLAGS = ["g++", "-std=c++20", "-Wall", "-Wextra", "-Werror", "-g", "-fsanitize=address,undefined",
         "-fno-omit-frame-pointer", "-I", str(ROOT / "retoque")]


def section(text, first, after):
    start = text.index(first)
    return text[start:text.index(after, start)]


def exercise(name, source, mutants):
    with tempfile.TemporaryDirectory(prefix="retoque-sm86-") as tmp:
        folder = Path(tmp)
        binary = folder / name
        for index, (old, new, expected) in enumerate([(None, None, None), *mutants]):
            if old and source.count(old) != 1:
                raise SystemExit(f"Mutation no longer applies: {old}")
            (folder / f"{name}.inc").write_text(source.replace(old, new) if old else source)
            subprocess.run([*FLAGS, "-I", tmp, str(HERE / f"{name}.cpp"), "-o", str(binary)], check=True)
            result = subprocess.run([binary, folder / str(index)], capture_output=True, text=True)
            if expected:
                if result.returncode != 1 or f"FAIL: {expected}" not in result.stderr:
                    raise SystemExit(f"Mutant not rejected by {expected}: {result.stderr}")
            elif result.returncode:
                raise SystemExit(result.stderr)
    print(f"PASS: {name} and {len(mutants)} rejected mutant(s)")


util = (ROOT / "OptiScaler/Util.cpp").read_text()
search = section(util, "bool Util::IsSubpath(", "int Util::GetActiveRefreshRate(")
exercise("search", search, [
    ("if (!UnrealDlssSearch::IsPrivateProviderFolder(entry.path().filename()))", "if (true)",
     "private runtimes alone are not game providers"),
])
