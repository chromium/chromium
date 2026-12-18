# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Presubmit script for changes affecting chrome/updater."""

PRESUBMIT_VERSION = '2.0.0'

_TEMPLATE_TEST_SCRIPT = (
    'chrome/updater/enterprise/win/google/'
    'build_group_policy_template_unittest.py'
)
_PRESUBMIT_FILES = frozenset(
    ('chrome/updater/PRESUBMIT.py', 'chrome/updater/PRESUBMIT_test.py')
)


def CheckGroupPolicyTemplates(input_api, output_api):
    """Verifies Windows ADM/ADMX/ADML gold files match their generators."""
    watched_prefixes = (
        'chrome/updater/enterprise/win/',
        'chrome/updater/test/data/enterprise/win/',
    )
    affected_paths = {
        f.UnixLocalPath() for f in input_api.AffectedFiles(include_deletes=True)
    }
    affected = any(
        path == 'chrome/updater/PRESUBMIT.py'
        or path.startswith(watched_prefixes)
        for path in affected_paths
    )
    if not affected:
        return []

    updater_dir = input_api.PresubmitLocalPath()
    script_path = input_api.os_path.join(
        updater_dir,
        'enterprise',
        'win',
        'google',
        'build_group_policy_template_unittest.py',
    )
    message_type = (
        output_api.PresubmitError
        if input_api.is_committing or input_api.no_diffs
        else output_api.PresubmitPromptWarning
    )
    commands = [
        input_api.Command(
            name='build_group_policy_template_unittest',
            cmd=[input_api.python3_executable, script_path],
            kwargs={},
            message=message_type,
        )
    ]
    # Root PRESUBMIT.py runs PRESUBMIT_test.py only when PRESUBMIT.py or
    # PRESUBMIT_test.py changes. Run it here as well when the template test
    # script changes on its own so its CLI tests still execute on CQ.
    if _TEMPLATE_TEST_SCRIPT in affected_paths and not (
        _PRESUBMIT_FILES & affected_paths
    ):
        commands.append(
            input_api.Command(
                name='chrome/updater/PRESUBMIT_test.py',
                cmd=[
                    input_api.python3_executable,
                    input_api.os_path.join(updater_dir, 'PRESUBMIT_test.py'),
                ],
                kwargs={},
                message=message_type,
            )
        )
    return input_api.RunTests(commands)
