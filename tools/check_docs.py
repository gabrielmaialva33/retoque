#!/usr/bin/env python3
"""Check local documentation destinations and the generated test catalog (no network)."""
from __future__ import annotations

import argparse
import html
import importlib.util
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import tomllib
from urllib.parse import unquote, urlsplit

ROOT = Path(__file__).resolve().parents[1]
EXCLUDED = ('external/', 'OptiScaler/', 'tools/local/')
WIKI = 'docs/wiki'
# Translations of the README and the wiki; English is the source (README.md, docs/wiki/*.md).
LOCALES = ('pt-BR', 'es', 'zh-CN')
SVG_GENERATOR = 'tools/make_readme_svgs.py'
SVG_INPUT = 'docs/images/retoque-banner.svg'


def markdown_files(root: Path) -> list[Path]:
    listing = subprocess.run(['git', '-C', str(root), 'ls-files', '--cached', '--others',
                              '--exclude-standard', '-z'], check=True, capture_output=True)
    return [root / name for name in sorted(set(listing.stdout.decode().split('\0')))
            if name.endswith('.md') and not name.startswith(EXCLUDED) and (root / name).is_file()]


def local_targets(text: str):
    """Recognize ordinary inline/reference Markdown links and HTML src/href attributes.

    This deliberately is not a full CommonMark renderer or a heading-anchor validator.
    """
    fence = None
    for number, original in enumerate(text.splitlines(), 1):
        marker = re.match(r'^\s{0,3}(`{3,}|~{3,})', original)
        if marker:
            run = marker.group(1)
            if fence is None:
                fence = run
            elif run[0] == fence[0] and len(run) >= len(fence):
                fence = None
            continue
        if fence is not None:
            continue
        line = re.sub(r'(`+).*?\1', '', original)
        targets = re.findall(r'!?\[[^\]]*\]\(\s*(<[^>]+>|[^\s)]+)', line)
        reference = re.match(r'^\s*\[[^\]]+\]:\s*(<[^>]+>|\S+)', line)
        if reference:
            targets.append(reference.group(1))
        targets.extend(match[1] for match in re.findall(r'\b(?:src|href)\s*=\s*([\'"])(.*?)\1', line))
        for target in targets:
            parsed = urlsplit(html.unescape(target.strip('<>')))
            if parsed.scheme or parsed.netloc or not parsed.path:
                continue
            yield number, unquote(parsed.path)


def wiki_pages(root: Path) -> set[str]:
    """Page names of the GitHub wiki sources: the wiki serves every page by file name, whatever its folder."""
    return {path.stem for path in (root / WIKI).rglob('*.md')}


def missing_targets(root: Path, paths: list[Path]) -> list[str]:
    problems = []
    pages = wiki_pages(root)
    for source in paths:
        in_wiki = source.is_relative_to(root / WIKI)
        for number, target in local_targets(source.read_text(encoding='utf-8-sig')):
            if in_wiki and '/' not in target and '.' not in target:
                if target not in pages:
                    problems.append(f'{source.relative_to(root)}:{number}: missing wiki page: {target}')
                continue
            destination = root / target.lstrip('/') if target.startswith('/') else source.parent / target
            if not destination.exists():
                problems.append(f'{source.relative_to(root)}:{number}: missing local destination: {target}')
    return problems


def translation_problems(root: Path) -> list[str]:
    """Every README links to every other language, and every English wiki page has each translation."""
    problems = []
    readmes = ['README.md'] + [f'README.{locale}.md' for locale in LOCALES]
    for name in readmes:
        path = root / name
        if not path.is_file():
            problems.append(f'{name}: missing translation of README.md')
            continue
        text = path.read_text(encoding='utf-8')
        for other in readmes:
            if other != name and f'href="{other}"' not in text:
                problems.append(f'{name}: language switcher does not link {other}')
    wiki = root / WIKI
    for page in sorted(wiki.glob('*.md')):
        for locale in LOCALES:
            name = page.name if page.stem.startswith('_') else f'{page.stem}-{locale}.md'
            if not (wiki / 'locale' / locale / name).is_file():
                problems.append(f'{WIKI}/locale/{locale}/{name}: missing translation of {WIKI}/{page.name}')
    return problems


def svg_problems(root: Path) -> list[str]:
    """The README SVGs are generated: committed files must equal a fresh run of the generator."""
    generator = root / SVG_GENERATOR
    if not generator.is_file():
        return [f'{SVG_GENERATOR}: missing; the README SVGs cannot be checked']
    problems = []
    with tempfile.TemporaryDirectory(prefix='retoque-svg-') as output:
        try:
            run = subprocess.run([sys.executable, str(generator), str(root), output],
                                 capture_output=True, text=True, timeout=60, cwd=root)
        except (OSError, subprocess.SubprocessError) as error:
            return [f'{SVG_GENERATOR} failed to run: {error}']
        if run.returncode != 0:
            return [f'{SVG_GENERATOR} failed: {run.stderr.strip() or run.stdout.strip()}']
        generated = sorted(path.name for path in Path(output).glob('*.svg'))
        for name in generated:
            fresh = Path(output) / name
            committed = root / 'docs/images' / name
            if not committed.is_file():
                problems.append(f'docs/images/{name}: missing, regenerate with {SVG_GENERATOR}')
            elif committed.read_bytes() != fresh.read_bytes():
                problems.append(f'docs/images/{name}: stale, regenerate with {SVG_GENERATOR}')
        for name in sorted(path.name for path in (root / 'docs/images').glob('retoque-*.svg')):
            if name not in generated and name != Path(SVG_INPUT).name:
                problems.append(f'docs/images/{name}: no longer generated by {SVG_GENERATOR}')
    return problems


def catalog_text(root: Path) -> str:
    spec = importlib.util.spec_from_file_location('_retoque_catalog_runner', root / 'tests/run_all.py')
    runner = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = runner
    spec.loader.exec_module(runner)
    with (root / 'tests/suites.toml').open('rb') as handle:
        manifest = tomllib.load(handle)
    problems = runner.check_registry(manifest)
    if problems:
        raise ValueError('; '.join(problems))
    return runner.registry_markdown(manifest, sorted(manifest), 'domain')


def catalog_problems(path: Path, expected: str) -> list[str]:
    if not path.is_file() or path.read_text(encoding='utf-8') != expected:
        return ['tests/CATALOG.md is missing or stale; run python3 tools/check_docs.py --write-catalog']
    return []


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--write-catalog', action='store_true', help='regenerate only tests/CATALOG.md')
    args = parser.parse_args()
    try:
        expected = catalog_text(ROOT)
        catalog = ROOT / 'tests/CATALOG.md'
        if args.write_catalog:
            catalog.write_text(expected, encoding='utf-8', newline='\n')
        paths = markdown_files(ROOT)
        problems = (catalog_problems(catalog, expected) + missing_targets(ROOT, paths) +
                    translation_problems(ROOT) + svg_problems(ROOT))
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        print(f'FAIL: {error}', file=sys.stderr)
        return 1
    for problem in problems:
        print(f'FAIL: {problem}', file=sys.stderr)
    if problems:
        return 1
    print(f'PASS: local destinations in {len(paths)} Markdown files, translations, README SVGs and test catalog; '
          'anchors and external URLs not checked')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
