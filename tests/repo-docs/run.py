#!/usr/bin/env python3
"""Real filesystem fixtures for documentation destinations and catalog drift."""
import importlib.util
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
TOOL = ROOT / 'tools/check_docs.py'
checker = None
if TOOL.exists():
    spec = importlib.util.spec_from_file_location('retoque_docs_under_test', TOOL)
    checker = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(checker)


class Documentation(unittest.TestCase):
    def setUp(self):
        self.assertIsNotNone(checker, 'documentation checker is not implemented')
        temporary = tempfile.TemporaryDirectory(prefix='retoque-docs-')
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        (self.root/'docs').mkdir()
        self.doc = self.root/'docs/guide.md'

    def check(self, text):
        self.doc.write_text(text)
        return checker.missing_targets(self.root, [self.doc])

    def test_relative_markdown_and_html_targets_are_checked(self):
        (self.root/'ok.txt').write_text('ok')
        problems = self.check('[ok](../ok.txt)\n[missing](absent.md)\n<img src="lost.svg">\n')
        self.assertEqual(len(problems), 2)
        self.assertIn('absent.md', problems[0])
        self.assertIn('lost.svg', problems[1])

    def test_fences_code_remote_urls_and_anchors_are_not_fetched(self):
        self.assertEqual(self.check('```md\n[fake](missing.md)\n```\n'
                                   '`[example](missing.md)`\n[web](https://example.invalid/file)\n'
                                   '[anchor](#heading)\n![data](data:image/png;base64,abc)\n'), [])

    def test_reference_links_spaces_and_root_relative_targets(self):
        (self.root/'a b.md').write_text('# Hello')
        self.assertEqual(self.check('[a](../a%20b.md#hello)\n[x]: </a b.md>\n'), [])
        self.assertEqual(len(self.check('[missing]: nowhere.md\n')), 1)

    def test_catalog_rejects_stale_content(self):
        path = self.root/'catalog.md'
        path.write_text('old\n')
        self.assertTrue(checker.catalog_problems(path, 'new\n'))
        path.write_text('new\n')
        self.assertEqual(checker.catalog_problems(path, 'new\n'), [])

    def test_catalog_missing_is_not_success(self):
        self.assertTrue(checker.catalog_problems(self.root/'missing.md', 'expected\n'))

    def test_checked_file_list_includes_untracked_docs_but_not_ignored_artifacts(self):
        import subprocess
        subprocess.run(['git', 'init', '-q', str(self.root)], check=True)
        (self.root/'.gitignore').write_text('artifacts/\n')
        (self.root/'README.md').write_text('# Read me')
        (self.root/'docs/new.md').write_text('# New')
        (self.root/'artifacts').mkdir()
        (self.root/'artifacts/log.md').write_text('[fake](missing)')
        names = {p.relative_to(self.root).as_posix() for p in checker.markdown_files(self.root)}
        self.assertIn('docs/new.md', names)
        self.assertIn('README.md', names)
        self.assertNotIn('artifacts/log.md', names)

    def test_wiki_page_links_resolve_to_pages_in_any_wiki_folder(self):
        wiki = self.root/'docs/wiki'
        (wiki/'locale/es').mkdir(parents=True)
        (wiki/'Installation.md').write_text('# Installation')
        (wiki/'locale/es/Installation-es.md').write_text('# Instalación')
        page = wiki/'Home.md'
        page.write_text('[a](Installation)\n[b](Installation-es#requisitos)\n[c](Missing-page)\n[d](absent.md)\n')
        problems = checker.missing_targets(self.root, [page])
        self.assertEqual(len(problems), 2)
        self.assertIn('missing wiki page: Missing-page', problems[0])
        self.assertIn('missing local destination: absent.md', problems[1])
        self.assertTrue(self.check('[outside the wiki](Installation)\n'), 'bare names are pages only inside the wiki')

    def test_translations_need_every_readme_switcher_and_every_wiki_page(self):
        wiki = self.root/'docs/wiki'
        wiki.mkdir()
        (wiki/'Home.md').write_text('# Home')
        (wiki/'_Sidebar.md').write_text('[Home](Home)')
        readmes = ['README.md'] + [f'README.{locale}.md' for locale in checker.LOCALES]
        links = ' '.join(f'<a href="{name}">x</a>' for name in readmes)
        for name in readmes:
            (self.root/name).write_text(links)
        for locale in checker.LOCALES:
            (wiki/'locale'/locale).mkdir(parents=True)
            (wiki/'locale'/locale/f'Home-{locale}.md').write_text('# Home')
            (wiki/'locale'/locale/'_Sidebar.md').write_text('[Home](Home)')
        self.assertEqual(checker.translation_problems(self.root), [])
        (wiki/'locale'/checker.LOCALES[0]/'_Sidebar.md').unlink()
        (self.root/readmes[1]).write_text('<a href="README.md">English</a>')
        problems = checker.translation_problems(self.root)
        self.assertEqual(len(problems), 3, problems)
        self.assertTrue(any('_Sidebar.md: missing translation' in p for p in problems))


class SvgFreshness(unittest.TestCase):
    """The committed README SVGs must equal a fresh generator run."""

    def setUp(self):
        self.assertIsNotNone(checker, 'documentation checker is not implemented')
        temporary = tempfile.TemporaryDirectory(prefix='retoque-svg-')
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        images = self.root / 'docs/images'
        images.mkdir(parents=True)
        for svg in (ROOT / 'docs/images').glob('retoque-*.svg'):
            (images / svg.name).write_bytes(svg.read_bytes())
        tools = self.root / 'tools'
        tools.mkdir()
        self.generator = tools / 'make_readme_svgs.py'
        self.generator.write_bytes((ROOT / checker.SVG_GENERATOR).read_bytes())

    def test_clean_tree_has_no_problems(self):
        self.assertEqual(checker.svg_problems(self.root), [])

    def test_drifted_svg_is_stale(self):
        (self.root / 'docs/images/retoque-header.svg').write_text('drifted')
        problems = checker.svg_problems(self.root)
        self.assertEqual(len(problems), 1)
        self.assertIn('retoque-header.svg: stale', problems[0])

    def test_missing_generated_svg_is_reported(self):
        (self.root / 'docs/images/retoque-footer.svg').unlink()
        self.assertTrue(any('retoque-footer.svg: missing' in p for p in checker.svg_problems(self.root)))

    def test_unexpected_svg_is_reported(self):
        (self.root / 'docs/images/retoque-extra.svg').write_text('extra')
        self.assertTrue(any('retoque-extra.svg: no longer generated' in p for p in checker.svg_problems(self.root)))

    def test_missing_generator_is_reported(self):
        self.generator.unlink()
        problems = checker.svg_problems(self.root)
        self.assertEqual(len(problems), 1)
        self.assertIn('cannot be checked', problems[0])


if __name__ == '__main__':
    unittest.main()
