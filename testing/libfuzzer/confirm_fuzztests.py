#!/usr/bin/env python3
#
# Copyright 2024 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""List the fuzzers within a fuzztest and confirm they match what we expect.

Invoked by GN from fuzzer_test.gni.
"""

import argparse
import os
import re
import subprocess
import sys

# //build imports.
sys.path.append(
  os.path.join(
    os.path.dirname(os.path.abspath(__file__)),
    os.pardir,
    os.pardir,
    'build',
  )
)
import action_helpers

# On Windows, `CreateProcess` has a `MAX_PATH` (260) character limit on
# executable paths. Because fuzz targets executables are named
# (`<target>_<Suite>_<Test>_fuzzer.exe`), long names can push past the limit and
# cause the fuzzer to not be launched, like on ClusterFuzz.
_MAX_FUZZTEST_WRAPPER_NAME_LENGTH = 100

# Existing fuzzers that are already over the limit.
# TODO(crbug.com/584792954): Shorten these fuzzer names and remove this list.
_GRANDFATHERED_LONG_FUZZTEST_WRAPPER_NAMES = {
  'components_unittests_LocalDomainsStorageMigrationFuzzTest_'
  'MigrationAndMutationsMatchLegacyAdapter_fuzzer',
  'language_detection_util_fuzztest_LanguageDetectionUtilFuzzTest_'
  'DeterminePageLanguageDoesNotCrash_fuzzer',
  'net_unittests_QuicInlinedStringViewFuzzTest_'
  'NonEmptyStringHasDifferentDataPointerWhenInlined16_fuzzer',
  'net_unittests_QuicInlinedStringViewFuzzTest_'
  'NonEmptyStringHasDifferentDataPointerWhenInlined24_fuzzer',
  'net_unittests_QuicInlinedStringViewFuzzTest_'
  'NonEmptyStringHasDifferentDataPointerWhenInlined254_fuzzer',
  'webnn_ort_epcontext_model_validator_fuzzer_EpcontextModelValidatorFuzzTest_'
  'ValidateNeverCrashes_fuzzer',
}


def _WrapperName(target_name, fuzztest):
  """Returns the wrapper name generated for `fuzztest` by //testing/test.gni."""
  # LINT.IfChange(FuzzTestWrapperName)
  return f'{target_name}_{fuzztest.replace(".", "_")}_fuzzer'
  # LINT.ThenChange(//testing/test.gni:FuzzTestWrapperName)


def _CheckWrapperNameLengths(target_name, fuzztests):
  """Exits with an error if any generated wrapper name is too long."""
  too_long = []
  for fuzztest in fuzztests:
    name = _WrapperName(target_name, fuzztest)
    if len(name) <= _MAX_FUZZTEST_WRAPPER_NAME_LENGTH:
      continue
    if name in _GRANDFATHERED_LONG_FUZZTEST_WRAPPER_NAMES:
      continue
    too_long.append(name)
  too_long.sort()
  if too_long:
    print(
      'FuzzTest fuzzer names must be at most '
      f'{_MAX_FUZZTEST_WRAPPER_NAME_LENGTH} characters due to limits on '
      'Windows. Shorten the test target, test suite or test name for:\n'
      + '\n'.join(f'  {name} ({len(name)})' for name in too_long)
    )
    sys.exit(1)


def CreateArgumentParser():
  """Creates an argparse.ArgumentParser instance."""
  parser = argparse.ArgumentParser(description='Generate fuzztest fuzzers.')
  parser.add_argument(
    '--executable', help='Executable to interrogate for present fuzztests.'
  )
  parser.add_argument(
    '--output',
    help='Path to the output file (which will be intentionally blank).',
  )
  parser.add_argument(
    '--target_name',
    help='GN target name of the test, which prefixes the generated wrapper '
    'names.',
  )
  parser.add_argument(
    '--fuzztests', nargs='+', help='List of fuzztests we expect to find.'
  )
  return parser


def main():
  parser = CreateArgumentParser()
  args = parser.parse_args()

  expected_tests = set(args.fuzztests)
  _CheckWrapperNameLengths(args.target_name, args.fuzztests)

  env = os.environ
  env['ASAN_OPTIONS'] = 'detect_odr_violation=0'
  try:
    process_result = subprocess.run(
      [args.executable, '--list_fuzz_tests=1'],
      env=env,
      stdout=subprocess.PIPE,
      check=False,
    )
  except OSError:
    process_result = None

  if process_result and process_result.returncode == 0:
    test_list = process_result.stdout.decode('utf-8')

    actual_tests = re.findall('Fuzz test: (.*)', test_list)
    # Gardeners may disable fuzztests by changing the names of the fuzztest
    # in code to start with DISABLED_. We don't want gardeners to need to
    # change gn files correspondingly, so strip such prefixes when checking
    # that the test lists match.
    actual_tests = {
      test.strip().replace('DISABLED_', '').replace('FLAKY_', '')
      for test in actual_tests
    }

    if expected_tests != actual_tests:
      print(
        'Unexpected fuzztests found in this binary.\nFuzztest binary: '
        + args.executable
        + '\n'
        + 'Expected fuzztests (as declared by the gn "fuzztests" variable on'
        ' this target): '
        + str(expected_tests)
        + '\nActual tests (as found in the binary): '
        + str(actual_tests)
        + '\nYou probably need to update the gn variable to match the tests'
        ' actually in the binary.'
      )
      sys.exit(-1)

  # If we couldn't run the fuzztest binary itself, we'll
  # regard that as fine. This is a best-efforts check that the
  # gn 'fuzztests' variable is correct, and sometimes fuzzers don't
  # run on LUCI e.g. due to lack of dependencies.

  with action_helpers.atomic_output(args.output) as output:
    output.write(''.encode('utf-8'))


if __name__ == '__main__':
  main()
