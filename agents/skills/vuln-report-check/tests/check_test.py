# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Tests that run every check on small made-up bug reports.

Each test builds a report from a few files, runs all checks the way
`check.py` does, and looks at the final answers.
"""

import json
import os
import sys
import unittest

# Lets `import check` work when the tests are started from another folder.
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import check  # noqa: E402
from checks import common  # noqa: E402

_REPRO_CONFIG = {
    'version': 1,
    'environment': 'chrome-desktop',
    'binary': 'chrome',
    'build': 'asan',
    'flags': [],
    'poc': 'poc.html',
    'server': None,
    'patch': None,
    'proposed_fix': None,
    'operating_system': ['Linux'],
    'arch': 'x64',
    'chrome_version': '142.0.7444.59',
    'crash_log': None,
    'preconditions': None,
    'user_interaction': None,
}


def _run_checks(files: dict[str, str]) -> dict:
    """Runs all checks on attachments given as `{name: content}`.

    Returns the same result dict that `check.py --json --verbose` prints.
    """
    submission = common.Submission(
        files=[
            common.FileInput(
                path=name, name=name, content=content, size_bytes=len(content)
            )
            for name, content in files.items()
        ]
    )
    return common.build_result(submission, check.run_all_checks(submission))


class StandaloneHtmlTest(unittest.TestCase):
    """Reports with `repro.json` and one page opened as a local file."""

    def test_html_and_config_rules(self):
        """Checks the page rules that depend on how Chrome loads the page."""
        for row in (
            dict(
                name='loopback_url_without_server_fails_deps',
                html="<script>fetch('http://localhost:8000/x')</script>",
                flags=[],
                statuses={'deps_available': 'fail'},
                summary="calls 'http://localhost' but no server.py",
            ),
            dict(
                name='string_built_loopback_url_is_loopback_not_external',
                html="<script>open('http://localhost:' + port)</script>",
                flags=[],
                statuses={
                    'deps_available': 'fail',
                    'html.no_external_network': 'pass',
                },
                summary="calls 'http://localhost' but no server.py",
            ),
            dict(
                name='external_url_fails_network_rule',
                html='<script src="https://cdn.example/x.js"></script>',
                flags=[],
                statuses={'html.no_external_network': 'fail'},
                summary='External network URL(s) in poc.html:1',
            ),
            dict(
                name='relative_fetch_fails_file_origin_rule',
                html="<script>fetch('./data.json')</script>",
                flags=[],
                statuses={'html.file_origin_safe': 'fail'},
                summary="fetch('./data.json') on file:// origin",
            ),
            dict(
                name='mojo_without_flag_fails',
                html="<script>Mojo.bindInterface('a', h)</script>",
                flags=['--enable-features=SomeFeature'],
                statuses={'html.mojojs_flag': 'fail'},
                summary='"flags" in repro.json does not enable',
            ),
            dict(
                name='mojo_with_flag_passes',
                html="<script>Mojo.bindInterface('a', h)</script>",
                flags=['--enable-blink-features=MojoJS'],
                statuses={'html.mojojs_flag': 'pass'},
                summary='Report quality: OK; auto-repro: NEEDS_JUDGMENT',
            ),
        ):
            with self.subTest(row['name']):
                config = _REPRO_CONFIG | {'flags': row['flags']}

                result = _run_checks(
                    {'repro.json': json.dumps(config), 'poc.html': row['html']}
                )

                statuses = {c['id']: c['status'] for c in result['checks']}
                for check_id, status in row['statuses'].items():
                    self.assertEqual(statuses[check_id], status, check_id)
                self.assertIn(row['summary'], result['summary'])


class VrpFlagTest(unittest.TestCase):
    """Reports that attach `vrp-flag.json`."""

    def test_valid_vrp_flag_report_goes_to_a_human(self):
        """A report whose two JSON files name the same page is accepted."""
        vrp_flag = {
            'flag': 'read',
            'params': {
                'process': 'browser',
                'poc': 'poc.html',
                'chrome_version': '142.0.7444.59',
                'os': 'linux',
                'arch': 'x64',
                'command_line': ['--enable-features=SomeFeature'],
            },
        }

        result = _run_checks(
            {
                'repro.json': json.dumps(_REPRO_CONFIG),
                'vrp-flag.json': json.dumps(vrp_flag),
                'poc.html': '<p>read</p>',
                'poc-asan.html': '<p>crash</p>',
            }
        )

        self.assertEqual(
            result['verdict'],
            {'report_quality': 'OK', 'auto_repro': 'MANUAL'},
            result['summary'],
        )
        self.assertEqual(result['fields']['vrp_flag']['state'], 'VALUE')


if __name__ == '__main__':
    unittest.main()
