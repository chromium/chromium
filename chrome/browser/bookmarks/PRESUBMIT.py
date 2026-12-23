# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Presubmit script for chrome/browser/bookmarks.

See http://dev.chromium.org/developers/how-tos/depottools/presubmit-scripts
for more details about the presubmit API built into depot_tools.
"""

import re

PRESUBMIT_VERSION = '2.0.0'

_BOOKMARKS_BUILD_GN_RE = re.compile(
  r'^chrome/browser/bookmarks/(?:.*/)?BUILD\.gn$'
)

_CHROME_ANDROID_DEP_RE = re.compile(r'//chrome/android(?:[:/]|(?="))')


def CheckNoNewChromeAndroidDeps(input_api, output_api):
  """Rejects newly added //chrome/android deps in bookmarks BUILD.gn files."""
  violations = []
  for f in input_api.AffectedFiles(include_deletes=False):
    unix_path = f.LocalPath().replace('\\', '/')
    if not _BOOKMARKS_BUILD_GN_RE.match(unix_path):
      continue
    for line_num, raw_line in f.ChangedContents():
      if '# nocheck' in raw_line:
        continue
      code = raw_line.split('#', 1)[0]
      if _CHROME_ANDROID_DEP_RE.search(code):
        violations.append(f'  {f.LocalPath()}:{line_num}: {raw_line.strip()}')

  if not violations:
    return []
  return [
    output_api.PresubmitError(
      'Newly added upward dependency on //chrome/android in '
      'chrome/browser/bookmarks/**/BUILD.gn.\n'
      'Fix: depend on modular //chrome/browser/* or //components/* targets '
      'instead of //chrome/android:* or //chrome/android/* subpackages '
      '(e.g. //chrome/android:chrome_java, '
      '//chrome/android:chrome_app_java_resources, '
      '//chrome/android:chrome_jni_headers, '
      '//chrome/android/junit:chrome_junit_tests_helper, '
      '//chrome/android/javatests:chrome_test_java_helper) so bookmarks '
      'modularization cannot slip backwards (add # nocheck to suppress).',
      violations,
    )
  ]
