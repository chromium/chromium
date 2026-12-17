# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Presubmit script for chrome/browser/hub.

See http://dev.chromium.org/developers/how-tos/depottools/presubmit-scripts
for more details about the presubmit API built into depot_tools.
"""

PRESUBMIT_VERSION = '2.0.0'


def _ImportUserActionPresubmit(input_api):
  repo_root = input_api.change.RepositoryRoot()
  added = repo_root not in input_api.sys.path
  try:
    if added:
      input_api.sys.path.insert(0, repo_root)
    from chrome.browser.hub import user_action_presubmit  # pylint: disable=import-outside-toplevel

    return user_action_presubmit
  finally:
    if added and repo_root in input_api.sys.path:
      input_api.sys.path.remove(repo_root)


def CheckUserActions(input_api, output_api):
  return _ImportUserActionPresubmit(input_api).CheckUserActions(
    input_api, output_api
  )


def CheckUserActionPresubmitTests(input_api, output_api):
  if input_api.no_diffs:
    return []
  os_path = input_api.os_path

  def _Norm(path):
    return os_path.normcase(os_path.normpath(path))

  local_dir = os_path.normpath(input_api.PresubmitLocalPath())
  test_file = os_path.join(local_dir, 'PRESUBMIT_test.py')
  if not os_path.isfile(test_file):
    return []

  local_dir_key = _Norm(local_dir)
  direct_files = {
    _Norm(f.AbsoluteLocalPath())
    for f in input_api.AffectedFiles(include_deletes=False)
    if _Norm(os_path.dirname(os_path.normpath(f.AbsoluteLocalPath())))
    == local_dir_key
  }
  helper_key = _Norm(os_path.join(local_dir, 'user_action_presubmit.py'))
  presubmit_key = _Norm(os_path.join(local_dir, 'PRESUBMIT.py'))
  test_key = _Norm(test_file)
  # Root PRESUBMIT.py runs PRESUBMIT_test.py when PRESUBMIT.py or
  # PRESUBMIT_test.py changes. Cover edits to user_action_presubmit.py alone so
  # its tests still run on CQ without double-running when PRESUBMIT.py changes.
  if helper_key not in direct_files or (
    direct_files & {presubmit_key, test_key}
  ):
    return []
  return input_api.RunTests(
    input_api.canned_checks.GetUnitTestsInDirectory(
      input_api,
      output_api,
      local_dir,
      files_to_check=[r'^PRESUBMIT_test\.py$'],
    )
  )
