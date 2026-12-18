#!/usr/bin/env python3
# Copyright 2024 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
r"""Tests ADM/ADMX/ADML template file generation with reference `gold` files.

  Args:
    test_gold_adm_file: path to the reference `gold` adm file.
    test_gold_admx_file: path to the reference `gold` admx file.
    test_gold_adml_file: path to the reference `gold` adml file.
    output_path: optional output path for generated files.
    --update: regenerate the gold files in place instead of comparing.

For example:
```
vpython3 \
chrome/updater/enterprise/win/google/build_group_policy_template_unittest.py

vpython3 \
chrome/updater/enterprise/win/google/build_group_policy_template_unittest.py \
  --update
```
"""

import argparse
import filecmp
import os
import sys
import tempfile

import generate_group_policy_template_adm
import generate_group_policy_template_admx

_SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
_DEFAULT_GOLD_DIR = os.path.normpath(
    os.path.join(
        _SCRIPT_DIR,
        '..',
        '..',
        '..',
        'test',
        'data',
        'enterprise',
        'win',
        'google',
    )
)
_UPDATE_COMMAND = (
    'vpython3 chrome/updater/enterprise/win/google/'
    'build_group_policy_template_unittest.py --update'
)


def _CompareTemplateFile(label, gold_path, generated_path):
    if not os.path.isfile(gold_path):
        print(f'FAIL: {label} gold file does not exist: {gold_path}')
        return False
    if not filecmp.cmp(gold_path, generated_path, shallow=False):
        print(f'FAIL: {label} files are not equal.')
        return False
    return True


def UpdateGroupPolicyTemplateGoldFiles(
    test_gold_adm_file,
    test_gold_admx_file,
    test_gold_adml_file,
    apps,
):
    for path in (
        test_gold_adm_file,
        test_gold_admx_file,
        test_gold_adml_file,
    ):
        parent = os.path.dirname(path)
        if parent:
            os.makedirs(parent, exist_ok=True)
    generate_group_policy_template_adm.WriteGroupPolicyTemplate(
        test_gold_adm_file, apps
    )
    generate_group_policy_template_admx.WriteGroupPolicyTemplateAdmx(
        test_gold_admx_file, apps
    )
    generate_group_policy_template_admx.WriteGroupPolicyTemplateAdml(
        test_gold_adml_file, apps
    )
    print('Updated gold files.')


def BuildGroupPolicyTemplateAdmxTest(
    test_gold_adm_file,
    test_gold_admx_file,
    test_gold_adml_file,
    output_path,
    apps,
):
    if not os.path.exists(output_path):
        os.makedirs(output_path)
    target_adm = os.path.join(output_path, 'test_out.adm')
    target_admx = os.path.join(output_path, 'test_out.admx')
    target_adml = os.path.join(output_path, 'test_out.adml')

    generate_group_policy_template_adm.WriteGroupPolicyTemplate(
        target_adm, apps
    )
    adm_files_equal = _CompareTemplateFile(
        'ADM', test_gold_adm_file, target_adm
    )

    generate_group_policy_template_admx.WriteGroupPolicyTemplateAdmx(
        target_admx, apps
    )
    admx_files_equal = _CompareTemplateFile(
        'ADMX', test_gold_admx_file, target_admx
    )

    generate_group_policy_template_admx.WriteGroupPolicyTemplateAdml(
        target_adml, apps
    )
    adml_files_equal = _CompareTemplateFile(
        'ADML', test_gold_adml_file, target_adml
    )

    if adm_files_equal and admx_files_equal and adml_files_equal:
        print('SUCCESS. contents are equal')
        sys.exit(0)
    else:
        print(
            'If the new output is intended, regenerate the gold files by '
            'running from the Chromium src directory:\n'
            f'  {_UPDATE_COMMAND}'
        )
        sys.exit(1)


def main():
    parser = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument(
        '--test_gold_adm_file',
        default=os.path.join(_DEFAULT_GOLD_DIR, 'test_gold.adm'),
        help='path to the reference `gold` adm file',
    )
    parser.add_argument(
        '--test_gold_admx_file',
        default=os.path.join(_DEFAULT_GOLD_DIR, 'test_gold.admx'),
        help='path to the reference `gold` admx file',
    )
    parser.add_argument(
        '--test_gold_adml_file',
        default=os.path.join(_DEFAULT_GOLD_DIR, 'test_gold.adml'),
        help='path to the reference `gold` adml file',
    )
    parser.add_argument(
        '--output_path',
        default=None,
        help='output path for generated files; uses a temp dir if omitted',
    )
    parser.add_argument(
        '--update',
        action='store_true',
        help='regenerate the gold files in place instead of comparing',
    )
    args = parser.parse_args()

    if args.update and args.output_path is not None:
        parser.error('--output_path cannot be used with --update')

    TEST_APPS = [
        (
            'Google Test Foo',
            '{D6B08267-B440-4c85-9F79-E195E80D9937}',
            ' Check http://www.google.com/test_foo/.',
            'Disclaimer',
            True,
            True,
        ),
        (
            'Google User Test Foo\u00a9\u00ae\u2122',
            '{104844D6-7DDA-460b-89F0-FBF8AFDD0A67}',
            ' Check http://www.google.com/user_test_foo/.',
            '',
            False,
            True,
        ),
    ]
    if args.update:
        UpdateGroupPolicyTemplateGoldFiles(
            args.test_gold_adm_file,
            args.test_gold_admx_file,
            args.test_gold_adml_file,
            TEST_APPS,
        )
        return

    if args.output_path is not None:
        BuildGroupPolicyTemplateAdmxTest(
            args.test_gold_adm_file,
            args.test_gold_admx_file,
            args.test_gold_adml_file,
            args.output_path,
            TEST_APPS,
        )
    else:
        with tempfile.TemporaryDirectory() as output_path:
            BuildGroupPolicyTemplateAdmxTest(
                args.test_gold_adm_file,
                args.test_gold_admx_file,
                args.test_gold_adml_file,
                output_path,
                TEST_APPS,
            )


if __name__ == '__main__':
    main()
