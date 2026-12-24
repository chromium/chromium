# Copyright 2016 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Script that helps run the fuzzer locally and in ClusterFuzz.

To prepare to run the fuzzer locally, this script copies the necessary
resources.

To prepare to run the fuzzer in ClusterFuzz, this script generates a flat
web_bluetooth_fuzzer.zip archive (with fuzz_main_run.py at the archive root)
that can be directly uploaded to ClusterFuzz.
"""

import argparse
import glob
import os
import shutil
import sys
import zipfile

# src path from this file's path.
SRC_PATH = os.path.join(
    os.pardir, os.pardir, os.pardir, os.pardir, os.pardir, os.pardir, os.pardir
)
WEB_TESTS_RESOURCES_PATH = os.path.join(
    SRC_PATH, 'third_party', 'blink', 'web_tests', 'resources'
)
# Canonical WPT resource scripts, see WPT_RESOURCE_SCRIPTS in
# //third_party/blink/tools/blinkpy/common/path_finder.py.
WPT_RESOURCES_PATH = os.path.join(
    SRC_PATH,
    'third_party',
    'blink',
    'web_tests',
    'external',
    'wpt',
    'resources',
)
WPT_TOOLS_RESOURCES_PATH = os.path.join(
    SRC_PATH, 'third_party', 'wpt_tools', 'src', 'resources'
)
WEB_PLATFORM_TESTS_RESOURCES_PATH = os.path.join(
    SRC_PATH,
    'third_party',
    'blink',
    'web_tests',
    'external',
    'wpt',
    'bluetooth',
    'resources',
)
WPT_COMMON_RESOURCES_PATH = os.path.join(
    SRC_PATH, 'third_party', 'blink', 'web_tests', 'external', 'wpt', 'common'
)
WPT_INTERNAL_BLUETOOTH_RESOURCES_PATH = os.path.join(
    SRC_PATH,
    'third_party',
    'blink',
    'web_tests',
    'wpt_internal',
    'bluetooth',
    'resources',
)
COMMON_FUZZER_RESOURCES_PATH = os.path.join(
    SRC_PATH, 'testing', 'clusterfuzz', 'common'
)
RESOURCES = [
    os.path.join(WPT_RESOURCES_PATH, 'testharness.js'),
    os.path.join(WEB_TESTS_RESOURCES_PATH, 'testharnessreport.js'),
    os.path.join(WPT_TOOLS_RESOURCES_PATH, 'testdriver.js'),
    os.path.join(WEB_TESTS_RESOURCES_PATH, 'testdriver-vendor.js'),
    os.path.join(WPT_COMMON_RESOURCES_PATH, 'gc.js'),
    os.path.join(WEB_PLATFORM_TESTS_RESOURCES_PATH, 'bluetooth-test.js'),
    os.path.join(
        WEB_PLATFORM_TESTS_RESOURCES_PATH, 'bluetooth-fake-devices.js'
    ),
    os.path.join(
        WPT_INTERNAL_BLUETOOTH_RESOURCES_PATH, 'bluetooth-fake-adapter.js'
    ),
    os.path.join(COMMON_FUZZER_RESOURCES_PATH, 'fuzzy_types.py'),
    os.path.join(COMMON_FUZZER_RESOURCES_PATH, 'utils.py'),
    os.path.join(COMMON_FUZZER_RESOURCES_PATH, '__init__.py'),
]
ARCHIVE_NAME = 'web_bluetooth_fuzzer.zip'
SKIPPED_DIRS = frozenset(['__pycache__'])
SKIPPED_FILES = frozenset(
    [
        '.gitignore',
        'PRESUBMIT.py',
        'fuzz_integration_test.py',
        'setup.py',
        ARCHIVE_NAME,
    ]
)


def _GetCurrentPath():
    """Returns this file's directory path"""
    return os.path.dirname(os.path.realpath(__file__))


def RetrieveResources():
    # Create resources directory if it doesn't exist. Clear it otherwise.
    current_path = _GetCurrentPath()
    resources_path = os.path.join(current_path, 'resources')
    if not os.path.exists(resources_path):
        print('\'resources\' folder doesn\'t exist. Creating one...')
        os.makedirs(resources_path)
    else:
        print('\'resources\' folder already exists. Clearing it...')
        filelist = glob.glob(os.path.join(resources_path, '*'))
        for f in filelist:
            if os.path.isdir(f):
                shutil.rmtree(f)
            else:
                os.remove(f)

    # Copy necessary files.
    for r in RESOURCES:
        print('Copying: ' + os.path.abspath(os.path.join(current_path, r)))
        shutil.copy(os.path.join(current_path, r), resources_path)

    return resources_path


def _CreateArchive(current_path):
    """Creates a flat zip archive containing the fuzzer and resources."""
    archive_path = os.path.join(current_path, ARCHIVE_NAME)
    with zipfile.ZipFile(archive_path, 'w', zipfile.ZIP_DEFLATED) as archive:
        for root, dirs, files in os.walk(current_path):
            dirs[:] = sorted(d for d in dirs if d not in SKIPPED_DIRS)
            for file_name in sorted(files):
                abs_path = os.path.join(root, file_name)
                rel_path = os.path.relpath(abs_path, current_path)
                if rel_path in SKIPPED_FILES or file_name.endswith('.pyc'):
                    continue
                archive.write(abs_path, arcname=rel_path)
    return archive_path


def main():

    # Get arguments.
    parser = argparse.ArgumentParser()

    parser.add_argument(
        '-c',
        '--cluster_fuzz',
        action='store_true',
        help='If present, this script generates a flat zip archive '
        'containing the fuzzer (with fuzz_main_run.py at the root). '
        'This archive can be uploaded and run on ClusterFuzz.',
    )
    parser.add_argument(
        '-l',
        '--local',
        action='store_true',
        help='If present, this script retrieves the files '
        'necessary to run the fuzzer locally.',
    )

    args = parser.parse_args()

    if not (args.cluster_fuzz or args.local):
        print('No action requested.')
        return

    RetrieveResources()

    # To run locally we only need to copy the files.
    if args.local:
        print('Ready to run locally!')

    # To run on ClusterFuzz we create a flat zip archive.
    if args.cluster_fuzz:
        archive_path = _CreateArchive(_GetCurrentPath())
        print('File written to: ' + archive_path)


if __name__ == '__main__':
    sys.exit(main())
