# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Presubmit checks for //ui/android/java/res_icons.

See http://dev.chromium.org/developers/how-tos/depottools/presubmit-scripts
for more details on the presubmit API built into depot_tools.
"""

PRESUBMIT_VERSION = '2.0.0'

_UI_ICONS_PREFIX = 'ui/android/java/res_icons/'
_NON_RESOURCE_FILES = frozenset(
  {
    'DIR_METADATA',
    'OWNERS',
    'PRESUBMIT.py',
    'PRESUBMIT_test.py',
    'README.md',
  }
)


def _CheckUiIconsResourcesFrozen(input_api, output_api, is_check_on_upload):
  """Prevents adding new resources to the frozen ui/android/java/res_icons."""
  footers = input_api.change.GitFootersFromDescription()
  if any(v.strip() for v in footers.get('Bypass-Ui-Icons-Freeze', [])):
    return []

  errors = []
  for f in input_api.AffectedFiles(include_deletes=False):
    if f.Action() != 'A':
      continue
    unix_path = f.UnixLocalPath()
    rel_path = (
      unix_path[len(_UI_ICONS_PREFIX) :]
      if unix_path.startswith(_UI_ICONS_PREFIX)
      else unix_path
    )
    if rel_path in _NON_RESOURCE_FILES:
      continue
    errors.append('  %s' % f.LocalPath())

  if errors:
    result_fn = (
      output_api.PresubmitPromptWarning
      if is_check_on_upload
      else output_api.PresubmitError
    )
    return [
      result_fn(
        '//ui/android:ui_icons_resources (ui/android/java/res_icons/) '
        'is frozen to the small set of icons shared with WebView and '
        'content. Add Chrome UI icons to '
        '//components/browser_ui/icons/android:java_resources instead '
        '(see //components/browser_ui/icons/android/README.md). If '
        'this icon is genuinely shared with WebView/content, add a '
        '"Bypass-Ui-Icons-Freeze: <reason>" footer to your CL '
        'description.',
        errors,
      )
    ]
  return []


def CheckUiIconsResourcesFrozenOnUpload(input_api, output_api):
  return _CheckUiIconsResourcesFrozen(
    input_api, output_api, is_check_on_upload=True
  )


def CheckUiIconsResourcesFrozenOnCommit(input_api, output_api):
  return _CheckUiIconsResourcesFrozen(
    input_api, output_api, is_check_on_upload=False
  )


def CheckUnitTests(input_api, output_api):
  if not input_api.HasAffectedFiles(extensions=('.py',)):
    return []
  return input_api.canned_checks.RunUnitTests(
    input_api, output_api, ['./PRESUBMIT_test.py']
  )
