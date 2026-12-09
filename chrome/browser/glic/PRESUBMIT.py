# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Presubmit script for chrome/browser/glic.

See http://dev.chromium.org/developers/how-tos/depottools/presubmit-scripts
for more details about the presubmit API built into depot_tools.
"""

PRESUBMIT_VERSION = '2.0.0'


def _CheckHeaderOrdering(input_api, output_api):
  include_pattern = input_api.re.compile(r'^\s*#\s*(?:include|import)\b')

  def file_filter(affected_file):
    if not input_api.FilterSourceFile(
      affected_file,
      files_to_check=[r'^chrome/browser/glic/.*\.(cc|h|mm)$'],
    ):
      return False
    return any(
      include_pattern.match(line) for _, line in affected_file.ChangedContents()
    )

  affected_files = list(
    input_api.AffectedFiles(include_deletes=False, file_filter=file_filter)
  )
  file_paths = [f.UnixLocalPath() for f in affected_files]
  if not file_paths:
    return []

  sort_headers_script = input_api.os_path.join(
    input_api.PresubmitLocalPath(),
    'tools',
    'sort_headers.py',
  )

  cmd = [
    input_api.python3_executable,
    sort_headers_script,
    '--check-only',
  ] + file_paths
  proc = input_api.subprocess.Popen(
    cmd,
    cwd=input_api.change.RepositoryRoot(),
    stdout=input_api.subprocess.PIPE,
    stderr=input_api.subprocess.PIPE,
    text=True,
  )
  stdout, _ = proc.communicate()

  if proc.returncode != 0:
    unsorted_files = [
      line.strip() for line in stdout.splitlines() if line.strip()
    ]
    target_files = unsorted_files or file_paths
    cmd_str = 'python3 chrome/browser/glic/tools/sort_headers.py ' + ' '.join(
      target_files
    )
    message = (
      'The C++ header includes in the following file(s) '
      + 'are not properly sorted. Please run:\n  '
      + cmd_str
    )
    return [
      output_api.PresubmitError(
        message,
        items=target_files,
      )
    ]
  return []


def _CheckGlicApiTestRegistration(input_api, output_api):
  old_path = input_api.sys.path[:]
  try:
    tools_path = input_api.os_path.join(
      input_api.change.RepositoryRoot(), 'chrome', 'browser', 'glic', 'tools'
    )
    input_api.sys.path.insert(0, tools_path)
    import check_glic_api_test_registration

    return check_glic_api_test_registration.CheckGlicApiTestRegistration(
      input_api, output_api
    )
  finally:
    input_api.sys.path = old_path


def _GlicCommonChecks(input_api, output_api):
  old_path = input_api.sys.path[:]
  try:
    input_api.sys.path.insert(0, input_api.change.RepositoryRoot())
    from chrome.browser.resources.glic.common_checks import GlicCommonChecks

    return GlicCommonChecks(input_api, output_api)
  finally:
    input_api.sys.path = old_path


def CheckChange(input_api, output_api):
  return (
    _CheckHeaderOrdering(input_api, output_api)
    + _CheckGlicApiTestRegistration(input_api, output_api)
    + _GlicCommonChecks(input_api, output_api)
  )


def CheckChangeOnUpload(input_api, output_api):
  return (
    _CheckHeaderOrdering(input_api, output_api)
    + _CheckGlicApiTestRegistration(input_api, output_api)
    + _GlicCommonChecks(input_api, output_api)
  )


def CheckChangeOnCommit(input_api, output_api):
  return (
    _CheckHeaderOrdering(input_api, output_api)
    + _CheckGlicApiTestRegistration(input_api, output_api)
    + _GlicCommonChecks(input_api, output_api)
  )


def CheckGlicMetrics(input_api, output_api):
  """Runs tools/check_glic_metrics.py on the C++ files in this change.

  Only collects raw affected-file info; the script owns file filtering,
  trigger detection and reading histograms.xml.
  """
  old_path = input_api.sys.path[:]
  try:
    tools_path = input_api.os_path.join(
      input_api.change.RepositoryRoot(), 'chrome', 'browser', 'glic', 'tools'
    )
    input_api.sys.path.insert(0, tools_path)
    import glic_metrics_presubmit_runner

    return glic_metrics_presubmit_runner.RunGlicMetricsCheck(
      input_api, output_api, ['cpp']
    )
  finally:
    input_api.sys.path = old_path


def CheckRawJsStrings(input_api, output_api):
  """Checks that multi-line JS strings in C++ files use R"js(...)js"."""
  old_path = input_api.sys.path[:]
  try:
    tools_path = input_api.os_path.join(
      input_api.change.RepositoryRoot(), 'chrome', 'browser', 'glic', 'tools'
    )
    input_api.sys.path.insert(0, tools_path)
    import check_raw_js_strings

    return check_raw_js_strings.CheckRawJsStrings(input_api, output_api)
  finally:
    input_api.sys.path = old_path
