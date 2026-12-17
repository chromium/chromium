# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Table tests for the per-type PoC checks and their safety limits.

Each row is a synthetic fixture from `testdata/` and the one check it must
fail, so a regression in any rule shows up as a single failing row.
"""

import datetime
import os
import shutil
import socket
import sys
import tempfile
import time
import unittest
from unittest import mock

TESTS_DIR = os.path.dirname(os.path.abspath(__file__))
ROOT_DIR = os.path.dirname(TESTS_DIR)
for _path in (TESTS_DIR, ROOT_DIR):
    if _path not in sys.path:
        sys.path.insert(0, _path)

import fixture_staging  # noqa: E402
from checks import common  # noqa: E402
from checks import patch_diff  # noqa: E402
from checks import poc_html  # noqa: E402
from checks import poc_js  # noqa: E402
from checks import poc_py  # noqa: E402

TESTDATA = os.path.join(ROOT_DIR, 'testdata')
# Fixed "today" so date-based checks give the same result on every run.
TODAY = datetime.datetime(2026, 10, 20, tzinfo=datetime.timezone.utc)
POC_HTML = '<!doctype html><script>window.onload = () => {};</script>\n'


def _failures(checks):
    """Returns the ids of the checks that failed.

    Tests compare this set to the expected ids, so passing and unknown
    results do not matter here.
    """
    return {c.id for c in checks if c.status == common.FAIL}


class PocChecksTest(unittest.TestCase):
    """Tests the checks for each PoC file type and their safety limits."""

    def setUp(self):
        """Creates a fresh temp folder for each test and removes it after."""
        super().setUp()
        self.dir = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.dir)

    def _write(self, name, content, directory=None):
        """Writes a small text file for a test and returns its path.

        Args:
            name: File name, as the researcher would attach it.
            content: Text to write.
            directory: Folder to write into. Defaults to the test's temp
                folder.

        Returns:
            Path of the written file.
        """
        path = os.path.join(directory or self.dir, name)
        with open(path, 'w', encoding='utf-8') as handle:
            handle.write(content)
        return path

    def _stage(self, subdir, fixture, submitted_as, directory=None):
        """Copies a stored fixture into a folder under the name to test.

        The checks look at the file name, so the same fixture can be
        submitted under a right or a wrong name.

        Args:
            subdir: Folder under `testdata/` that holds the fixture.
            fixture: Stored fixture file name.
            submitted_as: Name the researcher would attach it under.
            directory: Folder to copy into. Defaults to the test's temp
                folder.

        Returns:
            Path of the copied file, as a string.
        """
        return str(
            fixture_staging.stage_fixture_file(
                os.path.join(TESTDATA, subdir, fixture),
                directory or self.dir,
                target_name=submitted_as,
            )
        )

    def test_each_fixture_fails_only_its_rule(self):
        """Checks that each common PoC mistake is caught by its own rule.

        Each row is one realistic researcher mistake in an HTML page, a d8
        (V8's command-line JavaScript shell) script, a Python server, or a
        patch file. Examples: a Python syntax error, loading files from the
        internet, a wrong file name, or a patch pasted with Markdown fences.
        Valid fixtures must pass with no failures. Each row must fail only its
        own check, so a broken rule shows up in exactly one row.
        """
        cases = [
            dict(
                name='html_valid',
                module=poc_html,
                subdir='poc_html',
                fixture='ok_dom_poc.html',
                submitted_as='poc.html',
                expected=set(),
            ),
            dict(
                name='html_loads_from_internet',
                module=poc_html,
                subdir='poc_html',
                fixture='not_ok_network_poc.html',
                submitted_as='poc.html',
                expected={'html.no_external_network'},
            ),
            dict(
                name='html_needs_http_origin',
                module=poc_html,
                subdir='poc_html',
                fixture='not_ok_file_origin_poc.html',
                submitted_as='poc.html',
                expected={'html.file_origin_safe'},
            ),
            dict(
                name='html_uses_test_shell_api',
                module=poc_html,
                subdir='poc_html',
                fixture='not_ok_testrunner_poc.html',
                submitted_as='poc.html',
                expected={'supported_apis'},
            ),
            dict(
                name='js_valid',
                module=poc_js,
                subdir='poc_js',
                fixture='ok_natives_poc.js.txt',
                submitted_as='poc.js',
                expected=set(),
            ),
            dict(
                name='js_loads_other_file',
                module=poc_js,
                subdir='poc_js',
                fixture='not_ok_deps_poc.js.txt',
                submitted_as='poc.js',
                expected={'deps_available'},
            ),
            dict(
                name='js_uses_dom_in_d8',
                module=poc_js,
                subdir='poc_js',
                fixture='not_ok_dom_poc.js.txt',
                submitted_as='poc.js',
                expected={'supported_apis'},
            ),
            dict(
                name='py_valid',
                module=poc_py,
                subdir='poc_py',
                fixture='ok_headers_server.py',
                submitted_as='server.py',
                expected=set(),
            ),
            dict(
                name='py_wrong_file_name',
                module=poc_py,
                subdir='poc_py',
                fixture='ok_headers_server.py',
                submitted_as='serve.py',
                expected={'py.file_name'},
            ),
            dict(
                name='py_syntax_error',
                module=poc_py,
                subdir='poc_py',
                fixture='not_ok_syntax_server.py',
                submitted_as='server.py',
                expected={'compiles'},
            ),
            dict(
                name='py_third_party_import',
                module=poc_py,
                subdir='poc_py',
                fixture='not_ok_imports_server.py',
                submitted_as='server.py',
                expected={'deps_available'},
            ),
            dict(
                name='py_launches_browser',
                module=poc_py,
                subdir='poc_py',
                fixture='not_ok_apis_server.py',
                submitted_as='server.py',
                expected={'supported_apis'},
            ),
            dict(
                name='py_prints_output',
                module=poc_py,
                subdir='poc_py',
                fixture='not_ok_fake_output_server.py',
                submitted_as='server.py',
                expected={'py.no_logging'},
            ),
            dict(
                name='py_wrong_port',
                module=poc_py,
                subdir='poc_py',
                fixture='not_ok_port_server.py',
                submitted_as='server.py',
                expected={'py.server_contract'},
            ),
            dict(
                name='patch_valid_repro_aid',
                module=patch_diff,
                subdir='patch_diff',
                fixture='ok_race_window_patch.diff',
                submitted_as='patch.diff',
                expected=set(),
            ),
            dict(
                name='patch_proposed_fix_is_only_a_note',
                module=patch_diff,
                subdir='patch_diff',
                fixture='ok_proposed_fix.diff',
                submitted_as='fix.diff',
                expected=set(),
            ),
            dict(
                name='patch_wrong_name',
                module=patch_diff,
                subdir='patch_diff',
                fixture='ok_race_window_patch.diff',
                submitted_as='repro.patch',
                expected={'patch.file_name'},
            ),
            dict(
                name='patch_corrupt',
                module=patch_diff,
                subdir='patch_diff',
                fixture='not_ok_corrupt_patch.diff',
                submitted_as='patch.diff',
                expected={'patch.valid_diff'},
            ),
        ]
        for case in cases:
            with self.subTest(case['name']):
                case_dir = os.path.join(self.dir, case['name'])
                os.makedirs(case_dir)
                paths = [
                    self._stage(
                        case['subdir'],
                        case['fixture'],
                        case['submitted_as'],
                        case_dir,
                    )
                ]
                # Python server cases also attach a `poc.html` page next to
                # `server.py`, as in a real server-based submission.
                if case['module'] is poc_py:
                    paths.append(self._write('poc.html', POC_HTML, case_dir))
                sub = common.Submission.from_inputs(paths, today=TODAY)

                checks = case['module'].check(sub)

                self.assertEqual(
                    _failures(checks),
                    case['expected'],
                    [(c.id, c.status, c.message) for c in checks],
                )

    def test_parser_errors_degrade_to_unknown_instead_of_crashing(self):
        """Guards against the checker crashing on a page it cannot parse.

        A hostile or odd HTML file can make the parser fail, for example with
        too-deep nesting. The test forces such an error. Every HTML check
        must then report "unknown" (needs human judgment) instead of
        crashing the whole run.
        """
        html_path = self._write(
            'poc.html', '<!doctype html><script>1;</script>\n'
        )
        sub = common.Submission.from_inputs([html_path], today=TODAY)

        # Simulates a parser crash on deeply nested input.
        with mock.patch.object(
            poc_html.HtmlCollector, 'feed', side_effect=RecursionError('deep')
        ):
            checks = poc_html.check(sub)

        self.assertTrue(all(c.status == common.UNKNOWN for c in checks))

    def test_hostile_long_lines_finish_quickly(self):
        """Guards against hostile files that make pattern matching very slow.

        A file with a huge run of spaces or a repeated keyword can make a
        regular expression take a very long time. The checks limit how much
        text they scan. Each check must finish in under 2 seconds and report
        "unknown" (needs human judgment) instead of hanging.
        """
        cases = [
            dict(
                name='html_import_padding',
                file='poc.html',
                # 200,000 spaces between `import` and the next word.
                content='<script>import' + ' ' * 200_000 + 'x</script>\n',
                run=poc_html.check,
                check_id='html.file_origin_safe',
            ),
            dict(
                name='js_repeated_import',
                file='poc.js',
                content='import ' * 135_000 + '\n',
                run=poc_js.check,
                check_id='deps_available',
            ),
        ]
        for case in cases:
            with self.subTest(case['name']):
                path = self._write(case['file'], case['content'])
                sub = common.Submission.from_inputs([path], today=TODAY)

                started = time.monotonic()
                checks = case['run'](sub)
                elapsed = time.monotonic() - started

                self.assertLess(elapsed, 2.0)
                item = next(c for c in checks if c.id == case['check_id'])
                self.assertEqual(item.status, common.UNKNOWN)

    def test_python_checker_never_runs_researcher_code(self):
        """Guards against the checker running an untrusted `server.py`.

        The server file first tries to create a marker file. If the marker
        exists after the check, the checker ran researcher code, which is a
        safety risk. Without the opt-in smoke run, checks must only read the
        file.
        """
        marker = os.path.join(self.dir, 'executed')
        server = self._write(
            'server.py',
            f'open({marker!r}, "w").close()\n'
            'import http.server\n'
            'http.server.ThreadingHTTPServer(\n'
            '    ("127.0.0.1", 8000), http.server.SimpleHTTPRequestHandler\n'
            ').serve_forever()\n',
        )
        sub = common.Submission.from_inputs(
            [server, self._write('poc.html', POC_HTML)], today=TODAY
        )

        poc_py.check(sub)

        self.assertFalse(os.path.exists(marker))

    def test_smoke_run_confirms_server_serves_html(self):
        """Checks the opt-in smoke run on a correct Python server.

        The smoke run is the only part that really starts the server, and
        only when asked for with `smoke=True`. A correct server must then
        serve the HTML page. The test is skipped if port 8000 is already in
        use, so a busy machine does not cause a false failure.
        """
        with socket.socket() as probe:
            if probe.connect_ex(('127.0.0.1', 8000)) == 0:
                self.skipTest('port 8000 is busy')
        server = self._stage('poc_py', 'ok_headers_server.py', 'server.py')
        sub = common.Submission.from_inputs(
            [server, self._write('poc.html', POC_HTML)], smoke=True, today=TODAY
        )

        checks = poc_py.check(sub)

        contract = next(c for c in checks if c.id == 'py.server_contract')
        self.assertEqual(contract.status, common.PASS, contract.message)


if __name__ == '__main__':
    unittest.main()
