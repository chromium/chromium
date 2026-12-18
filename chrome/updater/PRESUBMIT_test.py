# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import os
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

import PRESUBMIT

_UPDATER_DIR = os.path.dirname(os.path.abspath(__file__))
_SRC_ROOT = os.path.normpath(os.path.join(_UPDATER_DIR, '..', '..'))
if _SRC_ROOT not in sys.path:
    sys.path.insert(0, _SRC_ROOT)
from PRESUBMIT_test_mocks import MockAffectedFile  # noqa: E402
from PRESUBMIT_test_mocks import MockInputApi, MockOutputApi  # noqa: E402

_SCRIPT_PATH = os.path.join(
    _UPDATER_DIR,
    'enterprise',
    'win',
    'google',
    'build_group_policy_template_unittest.py',
)
_PRESUBMIT_TEST_PATH = os.path.join(_UPDATER_DIR, 'PRESUBMIT_test.py')


def _MakeInputApi(files, is_committing=False, no_diffs=False):
    mock_input_api = MockInputApi()
    mock_input_api.presubmit_local_path = _UPDATER_DIR
    mock_input_api.files = files
    mock_input_api.is_committing = is_committing
    mock_input_api.no_diffs = no_diffs
    return mock_input_api


class CheckGroupPolicyTemplatesTest(unittest.TestCase):
    def testUnrelatedFilesSkipped(self):
        mock_input_api = _MakeInputApi(
            [MockAffectedFile('chrome/updater/BUILD.gn', [''])]
        )
        mock_output_api = MockOutputApi()
        with mock.patch.object(mock_input_api, 'RunTests') as mock_run_tests:
            results = PRESUBMIT.CheckGroupPolicyTemplates(
                mock_input_api, mock_output_api
            )
        self.assertEqual(results, [])
        mock_run_tests.assert_not_called()

    def testWatchedPathsTriggerCheck(self):
        watched_files = [
            MockAffectedFile(
                'chrome/updater/enterprise/win/google/'
                'generate_group_policy_template_admx.py',
                [''],
            ),
            MockAffectedFile(
                'chrome/updater/test/data/enterprise/win/google/test_gold.admx',
                [''],
            ),
            MockAffectedFile(
                'chrome/updater/test/data/enterprise/win/google/test_gold.admx',
                [],
                action='D',
            ),
            MockAffectedFile('chrome/updater/PRESUBMIT.py', ['']),
        ]
        for affected_file in watched_files:
            with self.subTest(path=affected_file.UnixLocalPath()):
                mock_input_api = _MakeInputApi([affected_file])
                mock_output_api = MockOutputApi()
                with mock.patch.object(
                    mock_input_api, 'RunTests', return_value=[]
                ) as mock_run_tests:
                    PRESUBMIT.CheckGroupPolicyTemplates(
                        mock_input_api, mock_output_api
                    )
                mock_run_tests.assert_called_once()
                commands = mock_run_tests.call_args.args[0]
                self.assertEqual(len(commands), 1)
                self.assertEqual(
                    commands[0].cmd,
                    [mock_input_api.python3_executable, _SCRIPT_PATH],
                )

    def testTemplateTestScriptAloneAlsoRunsPresubmitTest(self):
        mock_input_api = _MakeInputApi(
            [
                MockAffectedFile(
                    'chrome/updater/enterprise/win/google/'
                    'build_group_policy_template_unittest.py',
                    [''],
                )
            ]
        )
        mock_output_api = MockOutputApi()
        with mock.patch.object(
            mock_input_api, 'RunTests', return_value=[]
        ) as mock_run_tests:
            PRESUBMIT.CheckGroupPolicyTemplates(mock_input_api, mock_output_api)
        mock_run_tests.assert_called_once()
        commands = mock_run_tests.call_args.args[0]
        self.assertEqual(
            [c.cmd for c in commands],
            [
                [mock_input_api.python3_executable, _SCRIPT_PATH],
                [mock_input_api.python3_executable, _PRESUBMIT_TEST_PATH],
            ],
        )

    def testTemplateTestScriptWithPresubmitFileDoesNotDoubleRun(self):
        for presubmit_path in (
            'chrome/updater/PRESUBMIT.py',
            'chrome/updater/PRESUBMIT_test.py',
        ):
            with self.subTest(presubmit_path=presubmit_path):
                mock_input_api = _MakeInputApi(
                    [
                        MockAffectedFile(
                            'chrome/updater/enterprise/win/google/'
                            'build_group_policy_template_unittest.py',
                            [''],
                        ),
                        MockAffectedFile(presubmit_path, ['']),
                    ]
                )
                mock_output_api = MockOutputApi()
                with mock.patch.object(
                    mock_input_api, 'RunTests', return_value=[]
                ) as mock_run_tests:
                    PRESUBMIT.CheckGroupPolicyTemplates(
                        mock_input_api, mock_output_api
                    )
                mock_run_tests.assert_called_once()
                commands = mock_run_tests.call_args.args[0]
                self.assertEqual(
                    [c.cmd for c in commands],
                    [[mock_input_api.python3_executable, _SCRIPT_PATH]],
                )

    def testSeveritySelectionAndFailurePropagation(self):
        cases = [
            ('upload', False, False, MockOutputApi.PresubmitPromptWarning),
            ('commit', True, False, MockOutputApi.PresubmitError),
            ('no_diffs', False, True, MockOutputApi.PresubmitError),
        ]
        for label, is_committing, no_diffs, expected_type in cases:
            with self.subTest(mode=label):
                mock_input_api = _MakeInputApi(
                    [MockAffectedFile('chrome/updater/PRESUBMIT.py', [''])],
                    is_committing=is_committing,
                    no_diffs=no_diffs,
                )
                mock_output_api = MockOutputApi()
                fake_proc = mock.Mock()
                fake_proc.returncode = 1
                fake_proc.communicate.return_value = (
                    b'FAIL: ADMX files are not equal.\n',
                    None,
                )
                with mock.patch.object(
                    mock_input_api.subprocess, 'Popen', return_value=fake_proc
                ):
                    results = PRESUBMIT.CheckGroupPolicyTemplates(
                        mock_input_api, mock_output_api
                    )
                self.assertEqual(len(results), 1)
                self.assertIsInstance(results[0], expected_type)
                self.assertIn(
                    'FAIL: ADMX files are not equal.', results[0].message
                )

    def testRealScriptPassesOnRepoGoldFiles(self):
        mock_input_api = _MakeInputApi(
            [MockAffectedFile('chrome/updater/PRESUBMIT.py', [''])],
            is_committing=True,
        )
        mock_output_api = MockOutputApi()
        results = PRESUBMIT.CheckGroupPolicyTemplates(
            mock_input_api, mock_output_api
        )
        self.assertEqual(results, [])


class BuildGroupPolicyTemplateUnittestScriptTest(unittest.TestCase):
    def _RunScript(self, *args):
        return subprocess.run(
            [sys.executable, _SCRIPT_PATH, *args],
            capture_output=True,
            text=True,
            check=False,
        )

    def _GoldArgs(self, gold_dir):
        return (
            '--test_gold_adm_file',
            os.path.join(gold_dir, 'test_gold.adm'),
            '--test_gold_admx_file',
            os.path.join(gold_dir, 'test_gold.admx'),
            '--test_gold_adml_file',
            os.path.join(gold_dir, 'test_gold.adml'),
        )

    def testUpdateAndCompareGoldFiles(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            gold_dir = os.path.join(tmp_dir, 'gold')
            gold_args = self._GoldArgs(gold_dir)

            update_res = self._RunScript(*gold_args, '--update')
            self.assertEqual(update_res.returncode, 0, update_res.stderr)
            self.assertIn('Updated gold files.', update_res.stdout)

            compare_res = self._RunScript(*gold_args)
            self.assertEqual(compare_res.returncode, 0, compare_res.stderr)
            self.assertIn('SUCCESS. contents are equal', compare_res.stdout)

    def testMismatchPrintsUpdateCommandAndExitsNonZero(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            gold_dir = os.path.join(tmp_dir, 'gold')
            gold_args = self._GoldArgs(gold_dir)

            update_res = self._RunScript(*gold_args, '--update')
            self.assertEqual(update_res.returncode, 0, update_res.stderr)

            with open(os.path.join(gold_dir, 'test_gold.admx'), 'wb') as f:
                f.write(b'stale')

            compare_res = self._RunScript(*gold_args)
            self.assertEqual(compare_res.returncode, 1)
            self.assertIn('FAIL: ADMX files are not equal.', compare_res.stdout)
            self.assertIn(
                'build_group_policy_template_unittest.py --update',
                compare_res.stdout,
            )

    def testMissingGoldFileReportsFailureAndUpdateCommand(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            gold_dir = os.path.join(tmp_dir, 'gold')
            gold_args = self._GoldArgs(gold_dir)

            update_res = self._RunScript(*gold_args, '--update')
            self.assertEqual(update_res.returncode, 0, update_res.stderr)

            os.remove(os.path.join(gold_dir, 'test_gold.adm'))
            with open(os.path.join(gold_dir, 'test_gold.admx'), 'wb') as f:
                f.write(b'stale')

            compare_res = self._RunScript(*gold_args)
            self.assertEqual(compare_res.returncode, 1)
            self.assertIn(
                'FAIL: ADM gold file does not exist:', compare_res.stdout
            )
            self.assertIn('FAIL: ADMX files are not equal.', compare_res.stdout)
            self.assertIn(
                'build_group_policy_template_unittest.py --update',
                compare_res.stdout,
            )
            self.assertEqual(compare_res.stderr, '')

    def testExplicitOutputPathWritesGeneratedFiles(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            gold_dir = os.path.join(tmp_dir, 'gold')
            out_dir = os.path.join(tmp_dir, 'out')
            gold_args = self._GoldArgs(gold_dir)

            update_res = self._RunScript(*gold_args, '--update')
            self.assertEqual(update_res.returncode, 0, update_res.stderr)

            compare_res = self._RunScript(*gold_args, '--output_path', out_dir)
            self.assertEqual(compare_res.returncode, 0, compare_res.stderr)
            for ext in ('adm', 'admx', 'adml'):
                self.assertTrue(
                    os.path.isfile(os.path.join(out_dir, f'test_out.{ext}'))
                )

    def testUpdateRejectsOutputPath(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            gold_dir = os.path.join(tmp_dir, 'gold')
            out_dir = os.path.join(tmp_dir, 'out')
            res = self._RunScript(
                *self._GoldArgs(gold_dir), '--update', '--output_path', out_dir
            )
            self.assertEqual(res.returncode, 2)
            self.assertIn(
                '--output_path cannot be used with --update', res.stderr
            )
            self.assertFalse(os.path.exists(gold_dir))


if __name__ == '__main__':
    unittest.main()
