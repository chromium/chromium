#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import contextlib
import io
import os
import pathlib
import plistlib
import shlex
import tempfile
import unittest
from unittest import mock

import compile_car


def _create_fake_xcode(
    parent_dir: pathlib.Path,
    name: str = 'Xcode.app',
    *,
    create_actool: bool = True,
    executable: bool = True,
) -> pathlib.Path:
    xcode_app = parent_dir.joinpath(name)
    xcode_app.mkdir(parents=True)
    if create_actool:
        actool = xcode_app.joinpath(
            'Contents', 'Developer', 'usr', 'bin', 'actool'
        )
        actool.parent.mkdir(parents=True)
        actool.write_text('#!/bin/sh\n')
        actool.chmod(0o755 if executable else 0o644)
    return xcode_app


class CompileCarTest(unittest.TestCase):
    def test_actool_command_defaults_to_xcrun(self):
        self.assertEqual(compile_car._actool_command(None), ['xcrun', 'actool'])

    def test_actool_command_with_xcode_path(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            xcode_app = _create_fake_xcode(
                pathlib.Path(tmp_dir), 'Xcode 26.app'
            )
            expected_actool = str(
                xcode_app.resolve().joinpath(
                    'Contents', 'Developer', 'usr', 'bin', 'actool'
                )
            )
            self.assertEqual(
                compile_car._actool_command(xcode_app), [expected_actool]
            )
            # Trailing slash is handled identically.
            self.assertEqual(
                compile_car._actool_command(pathlib.Path(f'{xcode_app}/')),
                [expected_actool],
            )

    def test_actool_command_expands_tilde(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            xcode_app = _create_fake_xcode(pathlib.Path(tmp_dir))
            expected_actool = str(
                xcode_app.resolve().joinpath(
                    'Contents', 'Developer', 'usr', 'bin', 'actool'
                )
            )
            with mock.patch.dict(os.environ, {'HOME': tmp_dir}):
                self.assertEqual(
                    compile_car._actool_command(pathlib.Path('~/Xcode.app')),
                    [expected_actool],
                )

    def test_actool_command_resolves_symlink(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            tmp_path = pathlib.Path(tmp_dir)
            xcode_app = _create_fake_xcode(tmp_path)
            symlink = tmp_path.joinpath('xcode_link')
            symlink.symlink_to(xcode_app)
            expected_actool = str(
                xcode_app.resolve().joinpath(
                    'Contents', 'Developer', 'usr', 'bin', 'actool'
                )
            )
            self.assertEqual(
                compile_car._actool_command(symlink), [expected_actool]
            )

    def test_actool_command_nonexistent_path_raises(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            missing = pathlib.Path(tmp_dir).joinpath('Missing.app')
            with self.assertRaises(compile_car.AssetCatalogException):
                compile_car._actool_command(missing)

    def test_actool_command_non_directory_raises(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            not_a_dir = pathlib.Path(tmp_dir).joinpath('Fake.app')
            not_a_dir.write_text('not a bundle')
            with self.assertRaises(compile_car.AssetCatalogException):
                compile_car._actool_command(not_a_dir)

    def test_actool_command_non_app_suffix_raises(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            xcode_app = _create_fake_xcode(pathlib.Path(tmp_dir))
            developer_dir = xcode_app.joinpath('Contents', 'Developer')
            with self.assertRaises(ValueError):
                compile_car._actool_command(developer_dir)

    def test_actool_command_missing_actool_raises(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            xcode_app = _create_fake_xcode(
                pathlib.Path(tmp_dir), create_actool=False
            )
            with self.assertRaises(compile_car.AssetCatalogException):
                compile_car._actool_command(xcode_app)

    def test_actool_command_non_executable_actool_raises(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            xcode_app = _create_fake_xcode(
                pathlib.Path(tmp_dir), executable=False
            )
            if os.access(
                xcode_app.joinpath(
                    'Contents', 'Developer', 'usr', 'bin', 'actool'
                ),
                os.X_OK,
            ):
                self.skipTest('Cannot test non-executable bit as root')
            with self.assertRaises(compile_car.AssetCatalogException):
                compile_car._actool_command(xcode_app)

    def test_verify_actool_version_uses_actool_command(self):
        version_plist = plistlib.dumps(
            {'com.apple.actool.version': {'bundle-version': '24112'}}
        )
        actool_cmd = [
            '/Applications/Xcode 26.app/Contents/Developer/usr/bin/actool'
        ]
        stdout = io.StringIO()
        with (
            mock.patch.object(
                compile_car.subprocess,
                'check_output',
                return_value=version_plist,
            ) as mock_check_output,
            contextlib.redirect_stdout(stdout),
        ):
            expectations = compile_car._verify_actool_version(
                actool_cmd, verbose=True
            )
        self.assertTrue(expectations.icns_expected)
        expected_command = actool_cmd + ['--output-format=xml1', '--version']
        mock_check_output.assert_called_once_with(expected_command)
        self.assertIn(shlex.join(expected_command), stdout.getvalue())

    def test_process_path_uses_actool_command(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            tmp_path = pathlib.Path(tmp_dir)
            xcassets = tmp_path.joinpath('Assets.xcassets')
            xcassets.mkdir()
            icon = tmp_path.joinpath('AppIcon.icon')
            icon.mkdir()

            actool_cmd = [
                '/Applications/Xcode 26.app/Contents/Developer/usr/bin/actool'
            ]
            expectations = compile_car.CompatibilityExpectations()
            expectations.icns_expected = True

            def fake_popen(command, stdout, stderr):
                compile_arg = next(
                    arg for arg in command if str(arg).startswith('--compile=')
                )
                out_dir = pathlib.Path(str(compile_arg).split('=', 1)[1])
                partial_plist = out_dir.joinpath('partial.plist')
                icns = out_dir.joinpath('AppIcon.icns')
                car = out_dir.joinpath('Assets.car')
                partial_plist.write_bytes(b'')
                icns.write_bytes(b'icns-data')
                car.write_bytes(b'car-data')

                output = plistlib.dumps(
                    {
                        'com.apple.actool.compilation-results': {
                            'output-files': [
                                str(partial_plist),
                                str(icns),
                                str(car),
                            ]
                        }
                    }
                )
                proc = mock.Mock()
                proc.returncode = 0
                proc.communicate.return_value = (output, b'')
                return proc

            stdout = io.StringIO()
            with (
                mock.patch.object(
                    compile_car.subprocess, 'Popen', side_effect=fake_popen
                ) as mock_popen,
                contextlib.redirect_stdout(stdout),
            ):
                compile_car._process_path(
                    xcassets,
                    actool_cmd,
                    '12.0',
                    expectations,
                    verbose=True,
                )

            invoked_command = mock_popen.call_args[0][0]
            self.assertEqual(invoked_command[: len(actool_cmd)], actool_cmd)
            self.assertIn(shlex.quote(actool_cmd[0]), stdout.getvalue())
            self.assertEqual(
                tmp_path.joinpath('app.icns').read_bytes(), b'icns-data'
            )
            self.assertEqual(
                tmp_path.joinpath('Assets.car').read_bytes(), b'car-data'
            )

    def test_main_passes_xcode_path_flag(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            xcode_app = _create_fake_xcode(pathlib.Path(tmp_dir))
            expected_cmd = [
                str(
                    xcode_app.resolve().joinpath(
                        'Contents', 'Developer', 'usr', 'bin', 'actool'
                    )
                )
            ]
            expectations = compile_car.CompatibilityExpectations()
            expectations.icns_expected = True

            for flag in ('-x', '--xcode-path'):
                with self.subTest(flag=flag):
                    with (
                        mock.patch.object(
                            compile_car,
                            '_verify_actool_version',
                            return_value=expectations,
                        ) as mock_verify,
                        mock.patch.object(
                            compile_car,
                            '_min_deployment_target',
                            return_value='12.0',
                        ),
                        mock.patch.object(
                            compile_car, '_process_path'
                        ) as mock_process,
                    ):
                        compile_car.main(
                            [flag, str(xcode_app), 'foo/Assets.xcassets']
                        )

                    mock_verify.assert_called_once_with(expected_cmd, False)
                    mock_process.assert_called_once_with(
                        pathlib.Path('foo/Assets.xcassets'),
                        expected_cmd,
                        '12.0',
                        expectations,
                        False,
                    )

    def test_main_without_xcode_path_uses_xcrun(self):
        expectations = compile_car.CompatibilityExpectations()
        expectations.icns_expected = True

        with (
            mock.patch.object(
                compile_car,
                '_verify_actool_version',
                return_value=expectations,
            ) as mock_verify,
            mock.patch.object(
                compile_car, '_min_deployment_target', return_value='12.0'
            ),
            mock.patch.object(compile_car, '_process_path') as mock_process,
        ):
            compile_car.main(['foo/Assets.xcassets'])

        mock_verify.assert_called_once_with(['xcrun', 'actool'], False)
        mock_process.assert_called_once_with(
            pathlib.Path('foo/Assets.xcassets'),
            ['xcrun', 'actool'],
            '12.0',
            expectations,
            False,
        )


if __name__ == '__main__':
    unittest.main()
