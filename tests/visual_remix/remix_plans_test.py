# SPDX-License-Identifier: GPL-3.0-only
"""Visual Remix through the launcher's plan runtime: package on disk to picture.

Runs the real package discovery and selection (tools/pspref/pspllr_plans.py)
and hands the plan it writes to remix_route_driver, which plays the runtime's
part with the adapter and the public sample core.

    remix_plans_test.py <remix_route_driver> <recomp-remix-api examples dir>
"""
import copy
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ENGINE = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE / 'tools/pspref'))
sys.path.insert(0, str(ENGINE / 'tools/pspref/psp_launcher'))
import pspllr_mods
import pspllr_plans
from title_fixture import load as fixture_title

DRIVER, EXAMPLES = None, None
HOOK = 'pspllr.visual_remix'
FEATURE = 'example.visual-remix'


class RemixPlanTests(unittest.TestCase):
    def setUp(self):
        patcher = mock.patch.object(pspllr_mods, 'validate_title', side_effect=copy.deepcopy)
        patcher.start(); self.addCleanup(patcher.stop)
        self.title = fixture_title(target='test-title')
        # Resolved: package paths may not pass through a link (macOS /var).
        self.work = Path(tempfile.mkdtemp(prefix='pspllr-remix-plans-')).resolve()
        self.addCleanup(shutil.rmtree, self.work, True)
        self.package_root = self.work / 'package'
        self.profile = self.work / 'profile'
        self.plans = self.profile / 'mods/plans'
        self.plans.mkdir(parents=True)
        (self.package_root / 'mods/plans').mkdir(parents=True)
        self.launch = 0

    def package(self, name='my-remix', feature=FEATURE, hooks=(HOOK,), data=True, game=None, **plan):
        value = dict(schema='pspllr.mod-package.v1', target=self.title['target'],
                     original_sha256=self.title['input']['sha256'],
                     feature=dict(id=feature, title='Example remix', description='Authored test remix.',
                                  enabled_by_default=False, options=[]),
                     plan=dict(id=feature, phase='frame', hooks=list(hooks), **plan))
        (self.plans / (name + '.json')).write_text(json.dumps(value), encoding='utf-8')
        if data:
            folder = self.plans / name
            shutil.copytree(Path(EXAMPLES) / 'sample-remix-pack', folder)
            remix = json.loads((folder / 'remix.json').read_text(encoding='utf-8'))
            remix['game_id'] = game or self.title['target']
            (folder / 'remix.json').write_text(json.dumps(remix), encoding='utf-8')
        return self.plans / name

    def discover(self):
        return pspllr_plans.discover(self.package_root, self.profile, self.title)

    def select(self, packages, state):
        self.launch += 1
        destination = self.work / ('launch-%d' % self.launch) / 'mod-plan.json'
        destination.parent.mkdir()
        return pspllr_plans.selected(packages, state, self.title, destination)

    def run_driver(self, plan_file):
        """The runtime's part: the hook runs only for a selected plan that names it."""
        root = '-'
        if plan_file is not None:
            plan = json.loads(Path(plan_file).read_text(encoding='utf-8'))
            for item in plan['plans']:
                if HOOK in item.get('hooks', []):
                    root = item['package_root']
        result = subprocess.run([DRIVER, self.title['target'], root], capture_output=True, text=True, check=True)
        return result.stdout.strip(), result.stderr

    def test_disabled_enabled_disabled(self):
        folder = self.package()
        packages = self.discover()
        self.assertEqual(list(packages), [FEATURE])
        self.assertEqual(packages.notices, [])
        feature = packages.features()[0]
        self.assertIs(feature['enabled_by_default'], False)

        # Installed but not enabled: no plan, no remix, no log line.
        self.assertIsNone(self.select(packages, {}))
        self.assertEqual(self.run_driver(None), ('inactive 480x272', ''))
        self.assertIsNone(self.select(packages, {FEATURE: dict(enabled=False)}))

        # Enabled: the plan names the trusted hook and the package's own folder.
        plan_file = self.select(packages, {FEATURE: dict(enabled=True)})
        plan = json.loads(plan_file.read_text(encoding='utf-8'))
        self.assertEqual(plan['schema'], 'pspllr.mod-plan.v1')
        self.assertEqual(len(plan['plans']), 1)
        self.assertEqual(plan['plans'][0]['hooks'], [HOOK])
        self.assertEqual(Path(plan['plans'][0]['package_root']), folder.resolve())
        self.assertTrue(Path(plan['plans'][0]['package_root']).is_absolute())
        self.assertEqual(self.run_driver(plan_file), ('active 960x544', ''))

        # Disabled again: back to nothing.
        self.assertIsNone(self.select(packages, {FEATURE: dict(enabled=False)}))
        self.assertEqual(self.run_driver(None), ('inactive 480x272', ''))

    def test_remix_for_another_game_fails_closed(self):
        self.package(game='another-game')
        packages = self.discover()
        plan_file = self.select(packages, {FEATURE: dict(enabled=True)})
        output, log = self.run_driver(plan_file)
        self.assertEqual(output, 'inactive 480x272')
        self.assertEqual(log.count('\n'), 1)
        self.assertTrue(log.startswith('[pspllr_remix] package disabled: '))

    def test_package_without_its_data_folder_is_skipped(self):
        self.package(data=False)
        packages = self.discover()
        self.assertEqual(list(packages), [])
        self.assertEqual(len(packages.notices), 1)
        self.assertIn('Missing trusted hook data folder', packages.notices[0]['description'])
        # Its saved selection cannot start anything.
        self.assertIsNone(self.select(packages, {FEATURE: dict(enabled=True)}))

    def test_data_folder_must_be_a_real_folder_beside_the_package(self):
        if os.name == 'nt':
            self.skipTest('needs unprivileged symbolic links')
        elsewhere = self.work / 'elsewhere'
        shutil.copytree(Path(EXAMPLES) / 'sample-remix-pack', elsewhere)
        self.package(data=False)
        (self.plans / 'my-remix').symlink_to(elsewhere, target_is_directory=True)
        packages = self.discover()
        self.assertEqual(list(packages), [])
        self.assertEqual(len(packages.notices), 1)

    def test_package_cannot_choose_its_own_root(self):
        self.package(package_root=str(self.work))
        packages = self.discover()
        self.assertEqual(list(packages), [])
        self.assertIn('Unknown plan fields', packages.notices[0]['description'])

    def test_other_hooks_keep_working_beside_the_remix(self):
        self.package()
        self.package(name='observer', feature='example.observer', hooks=('psp.frame-observer',), data=False)
        packages = self.discover()
        self.assertEqual(sorted(packages), ['example.observer', FEATURE])
        self.assertEqual(packages.conflicts, {})
        both = {FEATURE: dict(enabled=True), 'example.observer': dict(enabled=True)}
        plan = json.loads(self.select(packages, both).read_text(encoding='utf-8'))
        by_id = {item['id']: item for item in plan['plans']}
        self.assertEqual(by_id['example.observer']['hooks'], ['psp.frame-observer'])
        self.assertNotIn('package_root', by_id['example.observer'])
        self.assertIn('package_root', by_id[FEATURE])
        # Only the observer enabled: no remix plan reaches the runtime.
        only = self.select(packages, {'example.observer': dict(enabled=True)})
        self.assertEqual(self.run_driver(only), ('inactive 480x272', ''))

    def test_two_remix_packages_conflict(self):
        self.package()
        self.package(name='second', feature='example.second-remix')
        packages = self.discover()
        self.assertEqual(packages.conflicts[FEATURE], ['example.second-remix'])
        both = {FEATURE: dict(enabled=True), 'example.second-remix': dict(enabled=True)}
        with self.assertRaisesRegex(ValueError, 'Conflicting selected plans'):
            self.select(packages, both)


class RemixExportTests(unittest.TestCase):
    """The player build exports the adapter only when it is asked for."""

    def setUp(self):
        self.runtime = Path(tempfile.mkdtemp(prefix='pspllr-remix-export-')).resolve()
        self.addCleanup(shutil.rmtree, self.runtime, True)

    def exported(self):
        return sorted(path.relative_to(self.runtime).as_posix() for path in self.runtime.rglob('*') if path.is_file())

    def stage(self, enabled, previous):
        """What the build does with the adapter's files: install the set, drop what left it."""
        import native_source
        sources = native_source.visual_remix_files(ENGINE) if enabled else {}
        files = {name: path.read_bytes() for name, path in sources.items()}
        native_source.install_files(self.runtime / 'donor', self.runtime / 'tree', files, previous)
        return dict(files=sorted(files))

    def test_export_follows_the_option(self):
        import native_source
        tree = self.runtime / 'tree'
        tree.mkdir()
        (self.runtime / 'donor').mkdir()
        marker = self.stage(True, dict(files=[]))
        expected = sorted(['tree/' + name for name in native_source.REMIX_OWNED_FILES] +
                          ['tree/ext/recomp-remix-api/' + name for name in native_source.REMIX_API_FILES])
        self.assertEqual(self.exported(), expected)
        for name in native_source.REMIX_API_FILES:
            self.assertEqual((tree / 'ext/recomp-remix-api' / name).read_bytes(),
                             (ENGINE / 'external/recomp-remix-api' / name).read_bytes())
        # Turned off again: a tree prepared earlier keeps none of it.
        self.stage(False, marker)
        self.assertEqual(self.exported(), [])

    def test_player_sources_carry_the_adapter_only_when_asked(self):
        import inspect, native_source
        self.assertIs(inspect.signature(native_source.materialize).parameters['visual_remix'].default, False)
        self.assertIs(inspect.signature(native_source.owned_files).parameters['visual_remix'].default, False)

    def test_missing_submodule_names_the_command(self):
        import native_source
        with self.assertRaisesRegex(ValueError, 'git submodule update --init external/recomp-remix-api'):
            native_source.visual_remix_files(self.runtime)

    def test_patch_series_ends_with_the_adapter_hooks(self):
        import native_source
        self.assertEqual(native_source.PATCHES[-1], '0022-visual-remix.patch')
        patch = (ENGINE / 'tools/pspref/runtime/patches/0022-visual-remix.patch').read_text(encoding='utf-8')
        added = [line[1:] for line in patch.splitlines() if line.startswith('+') and not line.startswith('+++')]
        # Every added C++ line sits inside the option's guard.
        depth, unguarded = 0, []
        for line in added:
            text = line.strip()
            if text == '#if PSPLLR_ENABLE_VISUAL_REMIX': depth += 1
            elif text == '#endif' and depth: depth -= 1
            elif not depth and text and not text.startswith(('#', 'option(', 'if(', 'endif(', 'set(', 'include(',
                    'target_', 'foreach(', 'endforeach(')):
                unguarded.append(line)
        self.assertEqual(depth, 0)
        self.assertEqual(unguarded, [])


if __name__ == '__main__':
    DRIVER, EXAMPLES = sys.argv[1], sys.argv[2]
    unittest.main(argv=sys.argv[:1])
