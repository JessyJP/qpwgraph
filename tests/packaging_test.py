#!/usr/bin/env python3
"""Native dispatch and installation regressions; never install real packages."""
import contextlib
import importlib.util
import io
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.dont_write_bytecode = True

spec = importlib.util.spec_from_file_location('packaging_driver', Path(__file__).resolve().parents[1] / 'packaging/package.py')
pkg = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pkg)


class PackagingTests(unittest.TestCase):
    def test_local_revisions_follow_upstream(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / 'debian').mkdir()
            (root / 'rpm').mkdir()
            (root / 'debian/changelog').write_text('qpwgraph (1.2.3-6.1) unstable; urgency=low\n')
            (root / 'rpm/qpwgraph.spec').write_text('Version: 1.2.3\nRelease: 6.1\n')
            self.assertEqual(pkg.package_revisions('1.2.3', '2', root),
                             ('6.1+local2', '6.1.local2'))
            self.assertEqual(pkg.package_revisions('9.0.0', '2', root),
                             ('1+local2', '1.local2'))

    def test_distribution_detection(self):
        for info, expected in [({'ID': 'debian'}, 'deb'),
                               ({'ID': 'linuxmint', 'ID_LIKE': 'ubuntu debian'}, 'deb'),
                               ({'ID': 'fedora'}, 'rpm'),
                               ({'ID': 'opensuse-tumbleweed', 'ID_LIKE': 'suse'}, 'rpm'),
                               ({'ID': 'arch'}, 'arch'),
                               ({'ID': 'omarchy', 'ID_LIKE': 'arch'}, 'arch')]:
            with self.subTest(info=info):
                self.assertEqual(pkg.native_format(info), expected)
        with self.assertRaisesRegex(ValueError, 'Unsupported'):
            pkg.native_format({'ID': 'unknown'})

    def test_os_release_is_parsed_without_execution(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'os-release'
            path.write_text('ID=derived\nID_LIKE="arch linux"\nNAME="$(false)"\n')
            self.assertEqual(pkg.system_info(path)['ID_LIKE'], 'arch linux')
            self.assertEqual(pkg.system_info(path)['NAME'], '$(false)')

    def test_installer_arguments_preserve_exact_artifact(self):
        artifact = Path('/tmp/path with spaces/qpwgraph.deb')
        for fmt, info, expected in [('deb', {'ID': 'debian'}, ['apt', 'install']),
                                    ('rpm', {'ID': 'fedora'}, ['dnf', 'install']),
                                    ('rpm', {'ID': 'opensuse-leap'}, ['zypper', 'install']),
                                    ('arch', {'ID': 'arch'}, ['pacman', '-U'])]:
            self.assertEqual(pkg.install_command(fmt, artifact, info), [*expected, str(artifact)])

    def test_install_uses_build_result_not_old_packages(self):
        artifact = Path('/tmp/new package/qpwgraph.deb')
        with patch.object(sys, 'argv', ['package.py', 'install']), \
             patch.object(pkg, 'system_info', return_value={'ID': 'debian'}), \
             patch.object(pkg, 'require_tools'), \
             patch.object(pkg, 'build', return_value=artifact) as build, \
             patch.object(pkg, 'run') as run:
            self.assertEqual(pkg.main(), 0)
            build.assert_called_once_with('deb', 4, '1', {'ID': 'debian'})
            run.assert_called_once_with(['sudo', 'apt', 'install', str(artifact)])

    def test_build_failure_does_not_install(self):
        with patch.object(sys, 'argv', ['package.py', 'install']), \
             patch.object(pkg, 'system_info', return_value={'ID': 'debian'}), \
             patch.object(pkg, 'require_tools'), \
             patch.object(pkg, 'build', side_effect=ValueError('failed')), \
             patch.object(pkg, 'run') as run, contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(pkg.main(), 1)
            run.assert_not_called()

    def test_missing_installer_and_invalid_options_stop_before_build(self):
        for argv in (['install'], ['package', '--jobs', '0'],
                     ['package', '--release', 'bad']):
            with self.subTest(argv=argv), \
                 patch.object(sys, 'argv', ['package.py', *argv]), \
                 patch.object(pkg, 'system_info', return_value={'ID': 'debian'}), \
                 patch.object(pkg, 'require_tools', side_effect=ValueError('missing apt')), \
                 patch.object(pkg, 'build') as build, \
                 contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(pkg.main(), 1)
                build.assert_not_called()

    def test_wrong_host_rejected_before_build(self):
        with patch.object(pkg, 'require_tools') as require:
            with self.assertRaisesRegex(ValueError, 'native distribution'):
                pkg.build('rpm', 4, '1', {'ID': 'debian'})
            require.assert_not_called()

    def test_missing_tool_reports_prerequisites(self):
        with patch.object(pkg.shutil, 'which', return_value=None):
            with self.assertRaisesRegex(ValueError, 'Missing tools: dh.*Install debhelper'):
                pkg.require_tools(['dh'], 'Install debhelper')

    def test_snapshot_includes_edits_and_additions_excludes_local_state(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder) / 'repo'
            root.mkdir()
            subprocess.run(['git', 'init', '-q', str(root)], check=True)
            (root / '.gitignore').write_text('local-test/\nbuild*/\n')
            (root / 'tracked.cpp').write_text('original')
            subprocess.run(['git', '-C', str(root), 'add', '.'], check=True)
            (root / 'tracked.cpp').write_text('edited')
            (root / 'new.cpp').write_text('new')
            (root / 'local-test').mkdir()
            (root / 'local-test/settings').write_text('private')
            (root / 'build').mkdir()
            (root / 'build/cache').write_text('generated')
            dest = Path(folder) / 'snapshot'
            dest.mkdir()
            with patch.object(pkg, 'ROOT', root):
                pkg.snapshot(dest)
            self.assertEqual((dest / 'tracked.cpp').read_text(), 'edited')
            self.assertEqual((dest / 'new.cpp').read_text(), 'new')
            self.assertFalse((dest / '.git').exists())
            self.assertFalse((dest / 'local-test').exists())
            self.assertFalse((dest / 'build').exists())


if __name__ == '__main__':
    unittest.main()
