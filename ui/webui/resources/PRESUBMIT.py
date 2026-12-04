# Copyright 2016 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

PRESUBMIT_VERSION = '2.0.0'


def CheckForTranslations(input_api, output_api):
  shared_keywords = ['i18n(']
  html_keywords = shared_keywords + ['$118n{']
  js_keywords = shared_keywords + ['I18nBehavior', 'loadTimeData.get']

  errors = []

  for f in input_api.AffectedFiles():
    local_path = f.LocalPath()
    # Allow translation in i18n_behavior.js.
    if local_path.endswith('i18n_behavior.js'):
      continue
    # Allow translation in the cr_components directory.
    if 'cr_components' in local_path:
      continue
    keywords = None
    if local_path.endswith('.js'):
      keywords = js_keywords
    elif local_path.endswith('.html'):
      keywords = html_keywords

    if not keywords:
      continue

    for lnum, line in f.ChangedContents():
      if any(line for keyword in keywords if keyword in line):
        errors.append('%s:%d\n%s' % (f.LocalPath(), lnum, line))

  if not errors:
    return []

  return [
    output_api.PresubmitError(
      '\n'.join(errors)
      + """

Don't embed translations directly in shared UI code. Instead, inject your
translation from the place using the shared code. For an example: see
<cr-dialog>#closeText (http://bit.ly/2eLEsqh)."""
    )
  ]


def CheckWebUI(input_api, output_api):
  import sys

  old_sys_path = sys.path[:]
  try:
    cwd = input_api.PresubmitLocalPath()
    sys.path.append(input_api.os_path.join(cwd, '..', '..', '..', 'tools'))
    from web_dev_style import presubmit_support

    return presubmit_support.CheckWebUI(
      input_api,
      output_api,
      # Ignore legacy files from the js/ subfolder along with tools/.
      js_excluded_paths=[
        'ui/webui/resources/js/ios/',
        'ui/webui/resources/js/load_time_data_deprecated.js',
        'ui/webui/resources/tools/',
      ],
      # These files are needed for testing Polymer specific ESLint rules in
      # ui/webui/resources/tools/eslint/webui_eslint_plugin.ts.
      polymer_excluded_paths=[
        (
          'ui/webui/resources/tools/tests/eslint_ts/'
          'with_webui_plugin_polymer_property_class_member_violations.ts'
        ),
        (
          'ui/webui/resources/tools/tests/eslint_ts/'
          'with_webui_plugin_polymer_violations.ts'
        ),
      ],
    )
  finally:
    sys.path = old_sys_path
