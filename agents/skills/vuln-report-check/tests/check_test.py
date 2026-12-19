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


def _run_vrp_flag_checks(row: dict) -> dict:
    """Runs all checks on a VRP flag report changed as a table row says.

    The row may replace keys of `repro.json` (`repro`), of `vrp-flag.json`
    (`vrp`) and of its `params` object (`params`), and the text of the two
    pages. With no changes the report is valid: a Linux x64 proof whose
    read/write page is `arbw.html` and whose crash page is `poc-asan.html`.
    `crash_poc` attaches the crash page under another name, and `extra_files`
    attaches more files.
    """
    crash_poc = row.get('crash_poc', 'poc-asan.html')
    repro = _REPRO_CONFIG | {'poc': crash_poc} | row.get('repro', {})
    params = {
        'process': 'browser',
        'poc': 'arbw.html',
        'chrome_version': '142.0.7444.59',
        'os': 'linux',
        'arch': 'x64',
    } | row.get('params', {})
    vrp = {'flag': 'read', 'params': params} | row.get('vrp', {})
    return _run_checks(
        {
            'repro.json': json.dumps(repro),
            'vrp-flag.json': json.dumps(vrp),
            crash_poc: row.get('asan_html', '<p>crash</p>'),
            'arbw.html': row.get('poc_html', '<p>read</p>'),
        }
        | row.get('extra_files', {})
    )


class VrpFlagTest(unittest.TestCase):
    """Reports that attach `vrp-flag.json` next to `repro.json`."""

    def test_valid_pair_goes_to_a_human(self):
        """A valid pair is never a failure and never promised automation."""
        for row in (
            dict(name='linux_x64'),
            dict(
                name='windows',
                repro={'operating_system': ['Windows']},
                params={'os': 'win', 'command_line': ['--enable-features=A']},
            ),
            dict(name='uppercase_arm64', params={'arch': 'ARM64'}),
            dict(
                name='mac',
                repro={'operating_system': ['macOS']},
                params={'os': 'mac', 'arch': 'arm64'},
            ),
            dict(
                name='write_in_renderer',
                vrp={'flag': 'write'},
                params={'process': 'renderer'},
            ),
            dict(
                name='mte_crash_page_on_arm64_mac',
                crash_poc='poc-mte.html',
                repro={
                    'build': 'mte',
                    'arch': 'arm64',
                    'operating_system': ['macOS'],
                },
                params={'os': 'mac', 'arch': 'arm64'},
            ),
        ):
            with self.subTest(row['name']):
                result = _run_vrp_flag_checks(row)

                self.assertEqual(
                    result['verdict'],
                    {'report_quality': 'OK', 'auto_repro': 'MANUAL'},
                    result['summary'],
                )

    def test_missing_repro_json_template_runs_the_crash_page(self):
        """The suggested repro.json passes the pair rules when copied."""
        for crash_poc, build in (
            ('poc-asan.html', 'asan'),
            ('poc-mte.html', 'mte'),
        ):
            with self.subTest(crash_poc):
                result = _run_checks(
                    {
                        'vrp-flag.json': '{}',
                        crash_poc: '<p>crash</p>',
                        'poc.html': '<p>read</p>',
                    }
                )

                template = result['suggested_repro_config']
                self.assertEqual(
                    (template['poc'], template['build']), (crash_poc, build)
                )

    def test_broken_pair_rule_fails_the_report(self):
        """Each rule for the two JSON files fails with its own message."""
        for row in (
            dict(
                name='unknown_flag',
                vrp={'flag': 'execute'},
                summary='"flag" must be "read" or "write"',
            ),
            dict(
                name='params_not_an_object',
                vrp={'params': []},
                summary='"params" must be an object',
            ),
            dict(
                name='unknown_process',
                params={'process': 'utility'},
                summary='"params.process" must be one of',
            ),
            dict(
                name='read_write_page_not_attached',
                params={'poc': 'missing.html'},
                summary='"params.poc" must name an attached .html file',
            ),
            dict(
                name='read_write_page_is_attached_but_not_html',
                params={'poc': 'repro.json'},
                summary='"params.poc" must name an attached .html file',
            ),
            dict(
                name='read_write_page_is_the_asan_page',
                params={'poc': 'poc-asan.html'},
                summary='file other than poc-asan.html',
            ),
            dict(
                name='chrome_version_differs',
                params={'chrome_version': '143.0.7499.4'},
                summary='"params.chrome_version" must equal',
            ),
            dict(
                name='chrome_version_differs_by_a_space',
                repro={'chrome_version': '142.0.7444.59 '},
                summary='"params.chrome_version" must equal',
            ),
            dict(
                name='chrome_version_in_fullwidth_digits',
                params={'chrome_version': '\uff11\uff14\uff12.0.7444.59'},
                summary='"params.chrome_version" must look like x.x.x.x',
            ),
            dict(
                name='os_outside_the_program',
                params={'os': 'android'},
                summary='"params.os" must be win, mac or linux',
            ),
            dict(
                name='os_not_listed_in_repro_json',
                params={'os': 'mac'},
                summary='"params.os" (mac) is not in "operating_system"',
            ),
            dict(
                name='os_name_in_repro_json_in_other_case',
                repro={'operating_system': ['Linux', 'windows']},
                summary='"operating_system" in repro.json must spell each',
            ),
            dict(
                name='arch_outside_the_program',
                params={'arch': 'x86'},
                summary='"params.arch" must be x64 or arm64',
            ),
            dict(
                name='command_line_entry_is_not_a_switch',
                params={'command_line': ['arbw.html']},
                summary='"params.command_line" must be a list of switches',
            ),
            dict(
                name='command_line_entry_hides_a_second_line',
                params={'command_line': ['--a\n--b']},
                summary='"params.command_line" must be a list of switches',
            ),
            dict(
                name='command_line_entry_has_a_lone_surrogate',
                params={'command_line': ['--a\ud800']},
                summary='"params.command_line" must be a list of switches',
            ),
            dict(
                name='command_line_is_null',
                params={'command_line': None},
                summary='"params.command_line" must be a list of switches',
            ),
            dict(
                name='vrp_flag_json_over_size_limit',
                vrp={'padding': 'x' * 70000},
                summary='vrp-flag.json is larger than 65536 bytes',
            ),
            dict(
                name='repro_json_over_size_limit',
                repro={'padding': 'x' * 70000},
                summary='repro.json is larger than 65536 bytes',
            ),
            dict(
                name='repro_json_has_too_many_flags',
                repro={'flags': ['--a'] * 65},
                summary='"flags" in repro.json must have at most 64',
            ),
            dict(
                name='repro_json_flag_too_long',
                repro={'flags': ['--' + 'a' * 1023]},
                summary='"flags" in repro.json must have at most 64',
            ),
            dict(
                name='repro_json_flag_has_control_character',
                repro={'flags': ['--a\x85']},
                summary='"flags" in repro.json must have at most 64',
            ),
            dict(
                name='repro_json_flag_is_vrp_flags',
                repro={'flags': ['--vrp-flags']},
                summary='"flags" in repro.json must have at most 64',
            ),
            dict(
                name='repro_json_fails_a_rule_of_its_own',
                repro={'binary': None},
                summary='"binary" is null',
            ),
            dict(
                name='repro_json_runs_another_page',
                repro={'poc': 'arbw.html'},
                summary='"poc" in repro.json must be "poc-asan.html"',
            ),
            dict(
                name='repro_json_runs_d8',
                repro={'environment': 'd8'},
                summary='"environment" in repro.json must be "chrome-desktop"',
            ),
            dict(
                name='repro_json_build_is_not_asan',
                repro={'build': 'release'},
                summary='"build" in repro.json must be "asan"',
            ),
            dict(
                name='repro_json_build_in_other_case',
                repro={'build': 'ASAN'},
                summary='"build" in repro.json must be "asan"',
            ),
            dict(
                name='mte_build_runs_the_asan_page',
                repro={'build': 'mte', 'arch': 'arm64'},
                summary='"poc" in repro.json must be "poc-mte.html"',
            ),
            dict(
                name='mte_build_on_x64',
                crash_poc='poc-mte.html',
                repro={'build': 'mte'},
                summary='memory tagging (MTE) exists only on arm64',
            ),
            dict(
                name='asan_and_mte_crash_pages_both_attached',
                extra_files={'poc-mte.html': '<p>crash</p>'},
                summary='attach only one of poc-asan.html and poc-mte.html',
            ),
            dict(
                name='repro_json_needs_a_patch',
                repro={'patch': 'patch.diff'},
                summary='"patch" in repro.json must be null',
            ),
            dict(
                name='repro_json_needs_a_server',
                repro={'server': {'file': 'server.py', 'port': 8000}},
                summary='"server" in repro.json must be null',
            ),
        ):
            with self.subTest(row['name']):
                result = _run_vrp_flag_checks(row)

                self.assertEqual(
                    result['verdict'],
                    {'report_quality': 'NOT_OK', 'auto_repro': 'NOT_READY'},
                )
                self.assertIn(row['summary'], result['summary'])

    def test_each_page_is_checked_the_way_chrome_loads_it(self):
        """The read/write page is served over HTTP; the ASan page is a file."""
        mojo = "<script>Mojo.bindInterface('a', h)</script>"
        external = '<script src="https://cdn.example/x.js"></script>'
        for row in (
            dict(
                name='served_page_may_use_localhost_victim_and_cookies',
                poc_html="<script>open('http://victim.test:' + port);"
                "fetch('http://localhost:8000/arbw.html');"
                "document.cookie = 'a=1';</script>",
                statuses={
                    'deps_available': 'pass',
                    'html.no_external_network': 'pass',
                    'html.file_origin_safe': 'pass',
                },
                text=['arbw.html is served from http://localhost:8000'],
                auto_repro='MANUAL',
            ),
            dict(
                name='served_page_may_frame_localhost',
                poc_html='<iframe src="http://localhost:8000/x"></iframe>',
                statuses={'deps_available': 'pass'},
                text=['arbw.html is served from http://localhost:8000'],
                auto_repro='MANUAL',
            ),
            dict(
                name='served_page_may_frame_victim',
                poc_html='<iframe src="http://victim.test:8001/poc.html">',
                statuses={'html.no_external_network': 'pass'},
                text=['arbw.html is served from http://localhost:8000'],
                auto_repro='MANUAL',
            ),
            dict(
                name='victim_over_https_is_external',
                poc_html="<script>open('https://victim.test:8001/')</script>",
                statuses={'html.no_external_network': 'fail'},
                text=[
                    'arbw.html:1 (https://victim.test:8001/)',
                    'Fix: Keep the page in one file',
                ],
                auto_repro='NOT_READY',
            ),
            dict(
                name='victim_subdomain_is_external',
                poc_html='<iframe src="http://a.victim.test:8001/"></iframe>',
                statuses={'html.no_external_network': 'fail'},
                text=['arbw.html:1 (http://a.victim.test:8001/)'],
                auto_repro='NOT_READY',
            ),
            dict(
                name='served_page_may_not_need_a_second_file',
                poc_html='<script src="helper.js"></script>',
                statuses={'deps_available': 'fail'},
                text=[
                    '(only arbw.html is served). Fix: Keep the page in one',
                ],
                auto_repro='NOT_READY',
            ),
            dict(
                name='asan_page_keeps_file_rules',
                asan_html="<script>fetch('http://localhost:8000/x')</script>",
                statuses={'deps_available': 'fail'},
                text=[
                    "poc-asan.html:1 calls 'http://localhost'",
                    'arbw.html is served from http://localhost:8000',
                ],
                auto_repro='NOT_READY',
            ),
            dict(
                name='asan_page_may_not_use_victim',
                asan_html='<iframe src="http://victim.test:8001/"></iframe>',
                statuses={'html.no_external_network': 'fail'},
                text=['poc-asan.html:1 (http://victim.test:8001/)'],
                auto_repro='NOT_READY',
            ),
            dict(
                name='same_problem_in_both_pages_shows_both',
                asan_html=external,
                poc_html=external,
                statuses={'html.no_external_network': 'fail'},
                text=['in poc-asan.html:1', 'in arbw.html:1'],
                auto_repro='NOT_READY',
            ),
            dict(
                name='mojo_flag_in_repro_json_does_not_cover_served_page',
                poc_html=mojo,
                repro={'flags': ['--enable-blink-features=MojoJS']},
                statuses={'html.mojojs_flag': 'fail'},
                text=['"params.command_line" in vrp-flag.json does not'],
                auto_repro='NOT_READY',
            ),
            dict(
                name='mojo_flag_in_command_line_covers_served_page',
                poc_html=mojo,
                params={'command_line': ['--enable-blink-features=MojoJS']},
                statuses={'html.mojojs_flag': 'pass'},
                text=['arbw.html:1 and enabled in "params.command_line"'],
                auto_repro='MANUAL',
            ),
        ):
            with self.subTest(row['name']):
                result = _run_vrp_flag_checks(row)

                statuses = {c['id']: c['status'] for c in result['checks']}
                for check_id, status in row['statuses'].items():
                    self.assertEqual(statuses[check_id], status, check_id)
                # The summary has the problems; passed checks only have a
                # message.
                text = ' '.join(
                    [result['summary']]
                    + [c['message'] for c in result['checks']]
                )
                for fragment in row['text']:
                    self.assertIn(fragment, text)
                self.assertEqual(
                    result['verdict']['auto_repro'], row['auto_repro']
                )


if __name__ == '__main__':
    unittest.main()
