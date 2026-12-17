# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Presubmit script for chrome/android/features/tab_ui.

Reuses the shared non-blocking User Action and button click metric checks in
chrome/browser/hub/user_action_presubmit.py.

See http://dev.chromium.org/developers/how-tos/depottools/presubmit-scripts
for more details about the presubmit API built into depot_tools.
"""

PRESUBMIT_VERSION = '2.0.0'

_TARGET_ENUMS = (
  (
    'chrome/android/features/tab_ui/java/src/org/chromium/chrome/browser/'
    'tasks/tab_management/TabActionButtonData.java',
    'TabActionButtonType',
  ),
  (
    'chrome/android/features/tab_ui/java/src/org/chromium/chrome/browser/'
    'tasks/tab_management/TabComponentId.java',
    'TabComponentId',
  ),
  (
    'chrome/android/features/tab_ui/java/src/org/chromium/chrome/browser/'
    'tasks/tab_management/TabSwitcherMessageManager.java',
    'MessageType',
  ),
)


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
    input_api, output_api, target_enums=_TARGET_ENUMS
  )


def CheckUserActionPresubmitTests(input_api, output_api):
  return _ImportUserActionPresubmit(input_api).CheckPresubmitTests(
    input_api, output_api
  )
