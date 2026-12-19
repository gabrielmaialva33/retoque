#!/usr/bin/env python3
"""Select CI jobs from both sides of renames, without GitHub path-filter limits."""
import subprocess
import sys


def select(paths):
    host = app = formatting = False
    for path in paths:
        if path.startswith(("docs/", "tests/repo-docs/")) or path.endswith(".md") or path in (
            ".github/workflows/wiki-sync.yml", "tools/check_docs.py", "tools/make_readme_svgs.py",
        ):
            continue
        if path.startswith("tools/app/"):
            app = True
            continue
        if path.startswith((".github/", ".cargo/")) or path in ("tools/ci_changes.py", "tools/check_format.sh"):
            return True, True, True
        if path.startswith(".clang-format"):
            formatting = True
            continue
        # Unclassified changes get the complete host tier. Rust also reads files outside tools/app.
        host = True
        if path.startswith(("OptiScaler/", "retoque/")):
            formatting = True
        if path.startswith(("retoque/translations/", "Licenses/", "rust-toolchain")) or path in (
            "OptiScaler.ini", "retoque/dlssnr/DlssNr_ConsumerMarkers.h", "retoque/window_host/window-host.ini",
            "tools/deploy-to-game.sh", "tools/install-windows.ps1",
        ):
            app = True
    return host, app, formatting


if __name__ == "__main__":
    base = sys.argv[1]
    if base:
        diff = subprocess.check_output(["git", "diff", "--no-renames", "--name-only", "-z", base, "HEAD", "--"])
        selected = select(diff.decode(errors="surrogateescape").split("\0")[:-1])
    else:
        selected = True, True, True
    for key, value in zip(("host", "app", "format"), selected):
        print(f"{key}={str(value).lower()}")
