#!/usr/bin/env python3
"""Stage the assets of Retoque's component mirror (gabrielmaialva33/retoque-components).

Every file is downloaded from its upstream source and checked against the same pins the app enforces (read from
the Rust sources, so there is one source of truth). Nothing is published: the output holds one directory per
release tag plus `publish.sh`, which a maintainer reviews and runs by hand.

    python3 -I tools/app/scripts/build-components-mirror.py --out <dir> [--sm86 0.4.3] [--only dlss,reshade,sm86,models]

Lossless Scaling/LSFG files are never mirrored.
"""

from __future__ import annotations

import argparse
import hashlib
import io
import json
import re
import shlex
import sys
import urllib.request
import zipfile
from pathlib import Path

REPO = "gabrielmaialva33/retoque-components"
UA = "Retoque-components-mirror"
DATA_SRC = Path(__file__).resolve().parents[1] / "crates" / "retoque-data" / "src"
SM86_API = "https://api.github.com/repos/sdli1995/dlssg_for_sm86/releases"
RHI_PREFIX = "https://github.com/RankFTW/rhi-repo/releases/download/"
APOLLOF_CATALOG = "https://raw.githubusercontent.com/ApolloF/DLSS5-Updater-catalog/main/catalog.json"
MODEL_DLL = "nvngx_dlssnr.dll"


def fetch(url: str, limit: int) -> bytes:
    req = urllib.request.Request(url, headers={"User-Agent": UA})
    with urllib.request.urlopen(req, timeout=120) as r:  # fixed HTTPS URLs only
        if not url.startswith("https://") or not r.geturl().startswith("https://"):
            raise SystemExit(f"refused non-HTTPS download: {url}")
        data = r.read(limit + 1)
    if len(data) > limit:
        raise SystemExit(f"{url}: exceeds {limit} bytes")
    return data


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def put(out: Path, tag: str, name: str, data: bytes) -> None:
    d = out / tag
    d.mkdir(parents=True, exist_ok=True)
    (d / name).write_bytes(data)
    print(f"  {tag}/{name}  {len(data)}  {sha256(data)[:16]}")


def rust(name: str) -> str:
    return (DATA_SRC / name).read_text(encoding="utf-8")


def const(src: str, name: str) -> str:
    m = re.search(rf'const {name}: &str =\s*"([^"]+)"', src)
    if not m:
        raise SystemExit(f"pin {name} not found")
    return m.group(1)


def dlss(out: Path) -> None:
    src = rust("dlss.rs")
    version, prefix = const(src, "VERSION"), const(src, "PREFIX")
    assets = re.findall(r'name: "?([^",]+)"?,\s*sha256: "([0-9a-f]{64})",\s*size: ([0-9_]+)', src)
    if len(assets) < 4:
        raise SystemExit("DLSS pin table not found")
    for name, digest, size in assets[:4]:
        name = "LICENSE.txt" if name == "LICENSE" else name
        url = prefix + ("" if name == "LICENSE.txt" else "lib/Windows_x86_64/rel/") + name
        size = int(size.replace("_", ""))
        data = fetch(url, size)
        if len(data) != size or sha256(data) != digest:
            raise SystemExit(f"DLSS {name}: pin mismatch")
        put(out, f"dlss-{version}", name, data)


def reshade(out: Path) -> None:
    src = rust("reshade.rs")
    url, digest = const(src, "URL"), const(src, "SETUP_SHA")
    size_m = re.search(r"SETUP_SIZE: u64 = ([0-9_]+)", src)
    version_m = re.search(r"ReShade_Setup_([0-9.]+)_Addon\.exe", url)
    if not size_m or not version_m:
        raise SystemExit("ReShade pins not found")
    size, version = int(size_m.group(1).replace("_", "")), version_m.group(1)
    data = fetch(url, size)
    if len(data) != size or sha256(data) != digest:
        raise SystemExit("ReShade installer: pin mismatch")
    put(out, f"reshade-{version}", url.rsplit("/", 1)[1], data)


def sm86(out: Path, version: str | None) -> None:
    api = f"{SM86_API}/tags/{version}" if version else f"{SM86_API}/latest"
    rel = json.loads(fetch(api, 1 << 20))
    if rel.get("draft") or rel.get("prerelease"):
        raise SystemExit("sm86: draft or prerelease")
    tag = rel["tag_name"]
    number = tag.removeprefix("v")
    name = f"dlssg-release-{number}-x64.zip"
    (asset,) = [a for a in rel["assets"] if a["name"] == name]
    digest = (asset.get("digest") or "").removeprefix("sha256:").lower()
    if len(digest) != 64:
        raise SystemExit("sm86: release has no SHA-256 digest")
    data = fetch(asset["browser_download_url"], 256 << 20)
    if len(data) != asset["size"] or sha256(data) != digest:
        raise SystemExit("sm86: digest mismatch")
    put(out, f"sm86-{number}", name, data)
    entry = {"version": tag, "published_at": rel["published_at"], "asset": name, "size": len(data), "sha256": digest}
    catalog = out / "catalog" / "components.json"
    current: dict[str, object] = json.loads(catalog.read_text()) if catalog.exists() else {"schema": 1}
    current["sm86"] = entry
    put(out, "catalog", "components.json", (json.dumps(current, indent=2) + "\n").encode())


def models(out: Path) -> None:
    raw = fetch(APOLLOF_CATALOG, 8 << 20)
    cat = json.loads(raw)
    nr = cat["sections"]["neural"]["dlssnr"]
    wanted = {e["url"]: e["sha256"].lower() for e in [nr["current"], *nr.get("history", [])] if e.get("sha256")}
    table = rust("model_fetch.rs").split("const PINNED_TABLE", 1)[1].split("];", 1)[0]
    for url, digest in re.findall(r'url: "([^"]+)",\s*sha256: "([0-9a-f]{64})"', table):
        wanted.setdefault(url, digest)
    for url, digest in sorted(wanted.items()):
        if not url.startswith(RHI_PREFIX):
            print(f"  skip (not rhi-repo): {url}")
            continue
        tag, name = url[len(RHI_PREFIX):].split("/", 1)
        data = fetch(url, 1 << 30)
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            dll = [i for i in z.infolist() if i.filename.rsplit("/", 1)[-1].lower() == MODEL_DLL]
            if len(dll) != 1 or sha256(z.read(dll[0])) != digest:
                raise SystemExit(f"{url}: archive does not hold the pinned {MODEL_DLL}")
        put(out, tag, name, data)
    put(out, "catalog", "models.json", raw)


def publish_script(out: Path) -> None:
    lines = ["#!/usr/bin/env bash", "# Review before running. Publishes the staged mirror assets.", "set -euo pipefail",
             f"REPO={REPO}", 'cd "$(dirname "$0")"']
    for d in sorted(p for p in out.iterdir() if p.is_dir()):
        files = " ".join(shlex.quote(f"{d.name}/{f.name}") for f in sorted(d.iterdir()))
        notes = shlex.quote(f"Byte-identical mirror of upstream files for Retoque ({d.name}). Upstream licences apply.")
        lines.append(f'gh release view {d.name} -R "$REPO" >/dev/null 2>&1 || '
                     f'gh release create {d.name} -R "$REPO" --title {d.name} --notes {notes}')
        lines.append(f'gh release upload {d.name} -R "$REPO" --clobber {files}')
    (out / "publish.sh").write_text("\n".join(lines) + "\n")
    (out / "publish.sh").chmod(0o755)
    sums = []
    for f in sorted(out.rglob("*")):
        if f.is_file() and f.name not in ("publish.sh", "SHA256SUMS"):
            sums.append(f"{sha256(f.read_bytes())}  {f.relative_to(out)}")
    (out / "SHA256SUMS").write_text("\n".join(sums) + "\n")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--sm86", help="upstream tag to mirror (default: latest)")
    ap.add_argument("--only", default="dlss,reshade,sm86,models")
    a = ap.parse_args()
    a.out.mkdir(parents=True, exist_ok=True)
    steps = {"dlss": lambda: dlss(a.out), "reshade": lambda: reshade(a.out), "sm86": lambda: sm86(a.out, a.sm86),
             "models": lambda: models(a.out)}
    for part in a.only.split(","):
        print(f"[{part}]")
        steps[part.strip()]()
    publish_script(a.out)
    print(f"staged in {a.out}; review {a.out / 'publish.sh'} before publishing")
    return 0


if __name__ == "__main__":
    sys.exit(main())
