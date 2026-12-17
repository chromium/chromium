# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""End-to-end tests for the required `repro.json` attachment."""

import copy
import json
import os
import sys
import unittest

ROOT_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if ROOT_DIR not in sys.path:
    sys.path.insert(0, ROOT_DIR)

import check as check_runner  # noqa: E402
from checks import common  # noqa: E402

# Marker value for `_config()`: passing it removes the key instead of setting
# it. A plain `None` cannot do this, because `null` is a valid config value.
_DROP = object()

_HTML = '<!doctype html><script>document.body.remove();</script>\n'
_MOJO_HTML = (
    '<!doctype html><script>\n'
    'const pipe = Mojo.createMessagePipe();\n'
    '</script>\n'
)
_NATIVES_JS = (
    'function f(a) { return a[0]; }\n'
    '%PrepareFunctionForOptimization(f);\n'
    'f([1.1]);\n'
    '%OptimizeFunctionOnNextCall(f);\n'
    'f([1.1]);\n'
)
_ASAN = (
    '==1==ERROR: AddressSanitizer: heap-use-after-free on address 0x6020\n'
    '    #0 0x55555d123456 in blink::Node::Remove third_party/blink/node.cc:1\n'
)
_UNSYMBOLIZED = '#0 0x55a1b2c3d4e5 (<unknown module>)\n'
_RACE_PATCH = (
    '--- a/content/a.cc\n'
    '+++ b/content/a.cc\n'
    '@@ -1,2 +1,3 @@\n'
    ' void A() {\n'
    '+  base::PlatformThread::Sleep(base::Milliseconds(50));\n'
    ' }\n'
)
_SERVER_9000 = (
    'import http.server\n'
    'http.server.ThreadingHTTPServer(\n'
    '    ("127.0.0.1", 9000), http.server.SimpleHTTPRequestHandler\n'
    ').serve_forever()\n'
)
_SERVER_INLINE = (
    'import http.server\n'
    '\n'
    '\n'
    'class Handler(http.server.BaseHTTPRequestHandler):\n'
    '\n'
    '  def log_message(self, *args):\n'
    '    pass\n'
    '\n'
    '  def do_GET(self):\n'
    "    body = b'<!doctype html><script>document.body.remove();</script>'\n"
    '    self.send_response(200)\n'
    "    self.send_header('Content-Type', 'text/html')\n"
    '    self.end_headers()\n'
    '    self.wfile.write(body)\n'
    '\n'
    '\n'
    "http.server.ThreadingHTTPServer(('127.0.0.1', 8000), Handler)"
    '.serve_forever()\n'
)

_BASE_CONFIG = {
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
    'crash_log': 'asan.txt',
    'preconditions': None,
    'user_interaction': None,
}
_D8_CONFIG = {
    'environment': 'd8',
    'binary': 'd8',
    'poc': 'poc.js',
    'chrome_version': '13.2.152',
    'flags': ['--run-as-security-poc', '--allow-natives-syntax'],
}
_ANDROID_CONFIG = {
    'environment': 'chrome-android',
    'binary': None,
    'build': 'release',
    'operating_system': ['Android'],
    'arch': 'arm64',
    'crash_log': None,
    'device': 'Pixel 8 arm64',
    'os_version': 'Android 15',
    'package': 'com.android.chrome',
    'apk': 'play-store',
    'command_line': None,
    'poc_delivery': 'adb reverse tcp:8000 tcp:8000',
}
_VRP_FLAG = {
    'flag': 'read',
    'params': {
        'process': 'browser',
        'poc': 'poc.html',
        'chrome_version': '142.0.7444.59',
        'os': 'linux',
        'arch': 'x64',
        'command_line': ['--enable-blink-features=MojoJS'],
    },
}


def _config(**overrides) -> str:
    """Builds a `repro.json` text from the valid base config.

    Each test row changes only the keys it cares about, so the row shows the
    one mistake under test. Pass `_DROP` as a value to remove that key.

    Args:
        **overrides: Config keys to set, or `_DROP` to remove.

    Returns:
        The config as a JSON string, ready to attach as a file.
    """
    # Deep copy so one row's changes never leak into the shared base config.
    data = copy.deepcopy(_BASE_CONFIG)
    for key, value in overrides.items():
        if value is _DROP:
            data.pop(key, None)
        else:
            data[key] = value
    return json.dumps(data)


def _vrp_flag(**param_overrides) -> str:
    """Builds a `vrp-flag.json` text from the valid base flag file.

    Args:
        **param_overrides: Keys to change inside the `params` section.

    Returns:
        The flag file as a JSON string, ready to attach as a file.
    """
    data = copy.deepcopy(_VRP_FLAG)
    data['params'].update(param_overrides)
    return json.dumps(data)


def _run(files: dict[str, str], report: str | None = None) -> dict[str, object]:
    """Runs every check on in-memory attachments and returns the full result.

    This goes through the same entry point as `check.py`, so the tests cover
    the real pipeline. Files stay in memory, so no temp folder is needed.

    Args:
        files: Map of attached file name to its text content.
        report: Optional report text, as if read from `report.md`.

    Returns:
        The result dict with the verdict, findings, fields and template.
    """
    submission = common.Submission(
        report=report,
        report_source='report.md' if report is not None else None,
        files=[
            common.FileInput(
                path=name,
                name=name,
                content=content,
                size_bytes=len(content.encode('utf-8')),
            )
            for name, content in files.items()
        ],
    )
    return common.build_result(
        submission, check_runner.run_all_checks(submission)
    )


def _failing_ids(result: dict[str, object]) -> set[str]:
    """Returns the ids of findings that block submission (`must_fix`).

    Tips and other softer findings are left out, so tests can say exactly
    which checks must fail.
    """
    return {f['id'] for f in result['findings'] if f['severity'] == 'must_fix'}


class ReproConfigPipelineTest(unittest.TestCase):
    """Runs `repro.json` cases through the real `check.py` pipeline."""

    def test_config_drives_both_verdict_axes(self):
        """Checks common config mistakes against both parts of the verdict.

        The verdict has two parts: report quality (OK or NOT_OK) and
        automatic reproduction (for example NOT_READY or MANUAL). Each row is
        one realistic mistake a researcher makes in `repro.json`, such
        as a missing key, a wrong port, a missing flag, or an attached file
        the config does not mention. The row names the single check that must
        catch it, so a broken rule fails only its own row.
        """
        # The report is fine, but whether it reproduces still needs a human
        # to judge.
        ok_judgment = {'report_quality': 'OK', 'auto_repro': 'NEEDS_JUDGMENT'}
        both_fail = {'report_quality': 'NOT_OK', 'auto_repro': 'NOT_READY'}
        cases = [
            dict(
                testcase_name='valid_html_config_only_awaits_judgment',
                files={
                    'poc.html': _HTML,
                    'asan.txt': _ASAN,
                    'repro.json': _config(),
                },
                report=None,
                verdict=ok_judgment,
                fails=set(),
                fields={
                    'repro_type': ('VALUE', 'poc.html'),
                    'preconditions': ('NONE', None),
                    'flags': ('VALUE', []),
                },
            ),
            dict(
                testcase_name='missing_config_fails_config_present_only',
                files={'poc.html': _HTML, 'asan.txt': _ASAN},
                report=None,
                verdict=both_fail,
                fails={'config.present'},
                fields={},
            ),
            dict(
                testcase_name='unparseable_json_fails_config_valid',
                files={
                    'poc.html': _HTML,
                    'asan.txt': _ASAN,
                    'repro.json': '{"version": 1,',
                },
                report=None,
                verdict=both_fail,
                fails={'config.valid'},
                fields={},
            ),
            dict(
                testcase_name='json_array_instead_of_object_fails_config_valid',
                files={'poc.html': _HTML, 'repro.json': '[]'},
                report=None,
                verdict=both_fail,
                fails={'config.valid'},
                fields={},
            ),
            dict(
                testcase_name='deeply_nested_json_fails_cleanly',
                # Hostile input: 200,000 open brackets. The JSON parser must
                # report "invalid config", not crash with a recursion error.
                files={'poc.html': _HTML, 'repro.json': '[' * 200_000},
                report=None,
                verdict=both_fail,
                fails={'config.valid'},
                fields={},
            ),
            dict(
                testcase_name='missing_key_fails_even_though_null_is_allowed',
                files={
                    'poc.html': _HTML,
                    'asan.txt': _ASAN,
                    'repro.json': _config(preconditions=_DROP),
                },
                report=None,
                verdict=both_fail,
                fails={'config.valid'},
                fields={'preconditions': ('MISSING', None)},
            ),
            dict(
                testcase_name='wrong_version_fails_config_valid',
                files={
                    'poc.html': _HTML,
                    'asan.txt': _ASAN,
                    'repro.json': _config(version=2),
                },
                report=None,
                verdict=both_fail,
                fails={'config.valid'},
                fields={},
            ),
            dict(
                testcase_name='server_port_9000_fails_auto_repro_only',
                files={
                    'server.py': _SERVER_9000,
                    'poc.html': _HTML,
                    'asan.txt': _ASAN,
                    'repro.json': _config(
                        server={'file': 'server.py', 'port': 9000}
                    ),
                },
                report=None,
                verdict={'report_quality': 'OK', 'auto_repro': 'NOT_READY'},
                fails={'config.server_port'},
                fields={'repro_type': ('VALUE', 'poc.py')},
            ),
            dict(
                testcase_name='server_serving_inline_html_needs_no_poc',
                files={
                    'server.py': _SERVER_INLINE,
                    'asan.txt': _ASAN,
                    'repro.json': _config(
                        poc=None, server={'file': 'server.py', 'port': 8000}
                    ),
                },
                report=None,
                verdict=ok_judgment,
                fails=set(),
                fields={
                    'repro_type': ('VALUE', 'poc.py'),
                    'poc': ('NONE', None),
                    'server': ('VALUE', 'server.py'),
                },
            ),
            dict(
                testcase_name='entry_file_not_attached_fails_config_entry',
                files={'asan.txt': _ASAN, 'repro.json': _config()},
                report=None,
                verdict=both_fail,
                fails={'config.entry'},
                fields={'poc': ('CONFLICT', 'poc.html')},
            ),
            dict(
                testcase_name='no_poc_and_no_server_fails_config_entry',
                files={
                    'poc.html': _HTML,
                    'asan.txt': _ASAN,
                    'repro.json': _config(poc=None),
                },
                report=None,
                verdict=both_fail,
                fails={'config.entry'},
                fields={},
            ),
            dict(
                testcase_name='named_entry_means_extra_pages_do_not_compete',
                files={
                    'poc.html': _HTML,
                    'variant.html': _HTML,
                    'poc.js': 'const x = 1;\n',
                    'asan.txt': _ASAN,
                    'repro.json': _config(),
                },
                report=None,
                verdict=ok_judgment,
                fails=set(),
                fields={},
            ),
            dict(
                testcase_name='d8_security_poc_flag_must_come_first',
                files={
                    'poc.js': _NATIVES_JS,
                    'asan.txt': _ASAN,
                    'repro.json': _config(
                        **dict(
                            _D8_CONFIG,
                            flags=[
                                '--allow-natives-syntax',
                                '--run-as-security-poc',
                            ],
                        )
                    ),
                },
                report=None,
                verdict={'report_quality': 'OK', 'auto_repro': 'NOT_READY'},
                fails={'js.flags_compatible'},
                fields={'repro_type': ('VALUE', 'poc.js')},
            ),
            dict(
                testcase_name='mojo_page_without_mojojs_flag_fails',
                files={
                    'poc.html': _MOJO_HTML,
                    'asan.txt': _ASAN,
                    'repro.json': _config(),
                },
                report=None,
                verdict={'report_quality': 'OK', 'auto_repro': 'NOT_READY'},
                fails={'html.mojojs_flag'},
                fields={},
            ),
            dict(
                testcase_name='mojo_page_with_mojojs_flag_passes',
                files={
                    'poc.html': _MOJO_HTML,
                    'asan.txt': _ASAN,
                    'repro.json': _config(
                        flags=['--enable-blink-features=Foo,MojoJS']
                    ),
                },
                report=None,
                verdict=ok_judgment,
                fails=set(),
                fields={},
            ),
            dict(
                testcase_name='flag_without_leading_dashes_fails_config_flags',
                files={
                    'poc.html': _HTML,
                    'asan.txt': _ASAN,
                    'repro.json': _config(flags=['poc.html']),
                },
                report=None,
                verdict=both_fail,
                fails={'config.flags'},
                fields={},
            ),
            dict(
                testcase_name='missing_chrome_version_fails_config_valid',
                files={
                    'poc.html': _HTML,
                    'asan.txt': _ASAN,
                    'repro.json': _config(chrome_version=_DROP),
                },
                report=None,
                verdict=both_fail,
                fails={'config.valid'},
                fields={'chrome_version': ('MISSING', None)},
            ),
            dict(
                testcase_name='malformed_chrome_version_fails',
                files={
                    'poc.html': _HTML,
                    'asan.txt': _ASAN,
                    'repro.json': _config(chrome_version='142'),
                },
                report=None,
                verdict=both_fail,
                fails={'config.chrome_version'},
                fields={'chrome_version': ('INVALID', None)},
            ),
            dict(
                testcase_name='non_canonical_binary_fails_config_binary',
                files={
                    'poc.html': _HTML,
                    'asan.txt': _ASAN,
                    'repro.json': _config(binary='google-chrome'),
                },
                report=None,
                verdict=both_fail,
                fails={'config.binary'},
                fields={'binary': ('INVALID', None)},
            ),
            dict(
                testcase_name='crash_log_points_to_unattached_file_is_tip',
                files={'poc.html': _HTML, 'repro.json': _config()},
                report=None,
                verdict=ok_judgment,
                fails=set(),
                fields={'crash_log': ('CONFLICT', 'asan.txt')},
            ),
            dict(
                testcase_name='unsymbolized_crash_log_is_tip_not_blocker',
                files={
                    'poc.html': _HTML,
                    'asan.txt': _ASAN + _UNSYMBOLIZED,
                    'repro.json': _config(),
                },
                report=None,
                verdict=ok_judgment,
                fails=set(),
                fields={'crash_log': ('INVALID', None)},
            ),
            dict(
                testcase_name='crash_log_null_with_trace_attached_is_tip',
                files={
                    'poc.html': _HTML,
                    'asan.txt': _ASAN,
                    'repro.json': _config(crash_log=None),
                },
                report=None,
                verdict=ok_judgment,
                fails=set(),
                fields={'crash_log': ('CONFLICT', None)},
            ),
            dict(
                testcase_name='release_build_with_asan_crash_log_conflicts',
                files={
                    'poc.html': _HTML,
                    'asan.txt': _ASAN,
                    'repro.json': _config(build='release'),
                },
                report=None,
                verdict=both_fail,
                fails={'config.build'},
                fields={'build': ('CONFLICT', 'release')},
            ),
            dict(
                testcase_name='patch_null_but_patch_diff_attached',
                files={
                    'poc.html': _HTML,
                    'asan.txt': _ASAN,
                    'patch.diff': _RACE_PATCH,
                    'repro.json': _config(),
                },
                report=None,
                verdict=both_fail,
                fails={'config.patch'},
                fields={'patch': ('CONFLICT', None)},
            ),
            dict(
                testcase_name='proposed_fix_null_but_fix_diff_attached',
                files={
                    'poc.html': _HTML,
                    'asan.txt': _ASAN,
                    'fix.diff': _RACE_PATCH,
                    'repro.json': _config(),
                },
                report=None,
                verdict=both_fail,
                fails={'config.proposed_fix'},
                fields={'proposed_fix': ('CONFLICT', None)},
            ),
            dict(
                testcase_name='user_interaction_null_but_steps_need_a_click',
                files={
                    'poc.html': _HTML,
                    'asan.txt': _ASAN,
                    'repro.json': _config(),
                },
                report='Steps:\n1. Open poc.html.\n2. Click the button.\n',
                verdict=both_fail,
                fails={'config.context'},
                fields={'user_interaction': ('CONFLICT', None)},
            ),
            dict(
                testcase_name='manual_android_missing_device_is_manual_not_ok',
                files={
                    'poc.html': _HTML,
                    'repro.json': _config(
                        **dict(_ANDROID_CONFIG, device=_DROP)
                    ),
                },
                report=None,
                verdict={'report_quality': 'NOT_OK', 'auto_repro': 'MANUAL'},
                fails={'config.environment'},
                fields={},
            ),
            dict(
                testcase_name='complete_manual_android_routes_to_manual',
                files={
                    'poc.html': _HTML,
                    'repro.json': _config(**_ANDROID_CONFIG),
                },
                report=None,
                verdict={'report_quality': 'OK', 'auto_repro': 'MANUAL'},
                fails=set(),
                fields={'binary': ('NONE', None)},
            ),
            dict(
                testcase_name='gtest_environment_is_not_accepted',
                files={
                    'poc.html': _HTML,
                    'repro.json': _config(environment='gtest', binary=None),
                },
                report=None,
                verdict=both_fail,
                fails={'config.environment'},
                fields={'environment': ('INVALID', None)},
            ),
            dict(
                testcase_name='valid_vrp_flag_routes_to_manual',
                files={
                    'poc.html': _HTML,
                    'poc-asan.html': _HTML,
                    'asan.txt': _ASAN,
                    'vrp-flag.json': _vrp_flag(),
                    'repro.json': _config(),
                },
                report=None,
                verdict={'report_quality': 'OK', 'auto_repro': 'MANUAL'},
                fails=set(),
                fields={'vrp_flag': ('VALUE', 'vrp-flag.json')},
            ),
            dict(
                testcase_name='vrp_flag_poc_must_match_config_poc',
                files={
                    'poc.html': _HTML,
                    'poc-asan.html': _HTML,
                    'asan.txt': _ASAN,
                    'vrp-flag.json': _vrp_flag(poc='poc-asan.html'),
                    'repro.json': _config(),
                },
                report=None,
                verdict={'report_quality': 'NOT_OK', 'auto_repro': 'MANUAL'},
                fails={'config.vrp_flag'},
                fields={'vrp_flag': ('INVALID', None)},
            ),
            dict(
                testcase_name='vrp_flag_requires_poc_asan_html',
                files={
                    'poc.html': _HTML,
                    'asan.txt': _ASAN,
                    'vrp-flag.json': _vrp_flag(),
                    'repro.json': _config(),
                },
                report=None,
                verdict={'report_quality': 'NOT_OK', 'auto_repro': 'MANUAL'},
                fails={'config.vrp_flag'},
                fields={},
            ),
            # The 8,000-character report limit is a hard rule: a report one
            # character over it is not accepted, so both answers fail.
            dict(
                testcase_name='report_at_the_length_limit_is_accepted',
                files={
                    'poc.html': _HTML,
                    'asan.txt': _ASAN,
                    'repro.json': _config(),
                },
                report='a' * common.REPORT_MAX_CHARS,
                verdict=ok_judgment,
                fails=set(),
                fields={},
            ),
            dict(
                testcase_name='report_over_the_length_limit_fails_both_axes',
                files={
                    'poc.html': _HTML,
                    'asan.txt': _ASAN,
                    'repro.json': _config(),
                },
                report='a' * (common.REPORT_MAX_CHARS + 1),
                verdict=both_fail,
                fails={'report.size'},
                fields={},
            ),
        ]

        for case in cases:
            with self.subTest(case['testcase_name']):
                result = _run(case['files'], case['report'])

                self.assertEqual(
                    result['verdict'], case['verdict'], result['findings']
                )
                self.assertEqual(
                    _failing_ids(result), case['fails'], result['findings']
                )
                for key, (state, value) in case['fields'].items():
                    self.assertEqual(
                        result['fields'].get(key),
                        {'state': state, 'value': value},
                        key,
                    )

    def test_unknown_key_is_a_tip_and_never_fails(self):
        """Guards against blocking a report just for an extra config key.

        A researcher may add a key the checker does not know, like `notes`.
        That key gets one tip and nothing else, so adding new fields later
        never breaks older reports.
        """
        result = _run(
            {
                'poc.html': _HTML,
                'asan.txt': _ASAN,
                'repro.json': _config(notes='seen on two machines'),
            }
        )

        tips = {f['id'] for f in result['findings'] if f['severity'] == 'tip'}
        self.assertEqual(_failing_ids(result), set())
        self.assertIn('config.unknown_keys', tips)

    def test_missing_config_prints_prefilled_template(self):
        """Helps a researcher who forgot to attach `repro.json`.

        The checker builds a ready-to-attach template from the files it sees
        (for example `poc.html` and `asan.txt`). Values it cannot guess, like
        the Chrome version, stay as clear placeholders. Keys follow the same
        order as `common.CONFIG_KEYS`.
        """
        result = _run({'poc.html': _HTML, 'asan.txt': _ASAN})

        template = result['suggested_repro_config']
        text = common.format_text(result)
        self.assertEqual(
            {
                k: template[k]
                for k in ('environment', 'binary', 'poc', 'crash_log')
            },
            {
                'environment': 'chrome-desktop',
                'binary': 'chrome',
                'poc': 'poc.html',
                'crash_log': 'asan.txt',
            },
        )
        self.assertEqual(template['chrome_version'], '<x.x.x.x>')
        self.assertEqual(list(template), list(common.CONFIG_KEYS))
        self.assertIn('Attach this repro.json', text)

    def test_template_prefers_canonical_crash_log_over_variants(self):
        """Guards against suggesting the wrong crash log in the template.

        A researcher may attach several crash logs. The template must pick
        the standard `asan.txt`, even when another log name sorts first
        alphabetically.
        """
        result = _run(
            {
                'poc.html': _HTML,
                'asan-poison-history.txt': _ASAN,
                'asan.txt': _ASAN,
            }
        )

        self.assertEqual(
            result['suggested_repro_config']['crash_log'], 'asan.txt'
        )

    def test_valid_config_prints_no_template(self):
        """Guards against noisy output when the config is already correct.

        If the attached config passes every check, no template is shown, so
        the researcher is not told to replace a good file.
        """
        result = _run(
            {
                'poc.html': _HTML,
                'asan.txt': _ASAN,
                'repro.json': _config(),
            }
        )

        self.assertIsNone(result['suggested_repro_config'])


if __name__ == '__main__':
    unittest.main()
