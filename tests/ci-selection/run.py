#!/usr/bin/env python3
"""CI job selection (tools/ci_changes.py): which changed paths select the host tier, the app checks and
formatting. The real suites.toml is the registry under test; a synthetic registry exercises the tier
mapping and the safe fallback when the registry is unreadable. No CI execution."""
import importlib.util
from pathlib import Path
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('retoque_ci_changes_under_test', ROOT / 'tools/ci_changes.py')
ci = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ci)


def registry():
    import tomllib
    with (ROOT / 'tests/suites.toml').open('rb') as handle:
        return tomllib.load(handle)


class RegistryTiers(unittest.TestCase):
    def test_non_host_suites_matches_wine_and_wip(self):
        expected = {entry.get('path', name) for name, entry in registry().items()
                    if entry.get('tier') in ('wine', 'wip')}
        self.assertTrue(expected, 'the registry has no wine/wip suites to exempt')
        self.assertEqual(ci.non_host_suites(), expected)

    def test_tiers_are_known(self):
        for name, entry in registry().items():
            self.assertIn(entry.get('tier'), ('host', 'wine', 'wip'), f'{name}: unknown tier')


class Selection(unittest.TestCase):
    def test_wine_suite_edit_selects_nothing(self):
        for path in ('tests/vulkan-overlay/run.py', 'tests/dlssnr-loopback/README.md',
                     'tests/synth-motion-vk/cases.cpp'):
            self.assertEqual(ci.select([path]), (False, False, False), path)

    def test_host_suite_edit_selects_the_host_tier(self):
        self.assertEqual(ci.select(['tests/nr-menu/run.py']), (True, False, False))

    def test_shared_test_files_select_the_host_tier(self):
        for path in ('tests/suites.toml', 'tests/run_all.py', 'tests/_suite_result.py',
                     'tests/_support/cpp_source.py'):
            self.assertEqual(ci.select([path]), (True, False, False), path)

    def test_wine_edit_next_to_a_source_change_still_selects_the_host_tier(self):
        self.assertEqual(ci.select(['tests/vulkan-overlay/run.py', 'OptiScaler/Config.h']), (True, False, True))

    def test_workflow_and_classification_changes_select_everything(self):
        self.assertEqual(ci.select(['.github/workflows/nr-tests.yml']), (True, True, True))
        self.assertEqual(ci.select(['tools/ci_changes.py']), (True, True, True))

    def test_app_and_docs_paths_keep_their_rules(self):
        self.assertEqual(ci.select(['tools/app/crates/retoque-cli/src/main.rs']), (False, True, False))
        self.assertEqual(ci.select(['docs/capabilities.md']), (False, False, False))
        self.assertEqual(ci.select(['tools/make_readme_svgs.py']), (False, False, False))

    def test_formatting_is_requested_for_source_trees(self):
        self.assertEqual(ci.select(['retoque/shaders/dlssnr/DlssNr_Dx12.cpp']), (True, False, True))
        self.assertEqual(ci.select(['.clang-format']), (False, False, True))


class SyntheticRegistry(unittest.TestCase):
    """The same mapping over a hand-built registry: tier lookup by path (not name) and the safe default."""

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        root = Path(self.directory.name)
        (root / 'tests').mkdir()
        (root / 'tests/suites.toml').write_text(
            '[wine-suite]\npath = "vulkan-overlay"\ntier = "wine"\nrequires = ["python"]\n'
            '[host-suite]\npath = "nr-menu"\ntier = "host"\nrequires = ["python"]\n'
            '[draft]\npath = "not-built-yet"\ntier = "wip"\nrequires = ["python"]\n',
            encoding='utf-8')
        self.original = ci.ROOT
        ci.ROOT = root

    def tearDown(self):
        ci.ROOT = self.original
        self.directory.cleanup()

    def test_tiers_by_path(self):
        self.assertEqual(ci.non_host_suites(), {'vulkan-overlay', 'not-built-yet'})
        self.assertEqual(ci.select(['tests/vulkan-overlay/run.py']), (False, False, False))
        self.assertEqual(ci.select(['tests/not-built-yet/run.py']), (False, False, False))
        self.assertEqual(ci.select(['tests/nr-menu/run.py']), (True, False, False))

    def test_missing_registry_falls_back_to_the_host_tier(self):
        (ci.ROOT / 'tests/suites.toml').unlink()
        self.assertEqual(ci.non_host_suites(), set())
        self.assertEqual(ci.select(['tests/vulkan-overlay/run.py']), (True, False, False))


if __name__ == '__main__':
    unittest.main(verbosity=2)