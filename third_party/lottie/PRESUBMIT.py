# Copyright 2023 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

PRESUBMIT_VERSION = '2.0.0'


def _IsOutsideSrc(input_api, f):
  # src/ holds unmodified upstream files, which ESLint skips.
  src_dir = input_api.os_path.join(input_api.PresubmitLocalPath(), 'src', '')
  return not f.AbsoluteLocalPath().startswith(src_dir)


def CheckChange(input_api, output_api):
  results = []
  try:
    import sys
    old_sys_path = sys.path[:]
    cwd = input_api.PresubmitLocalPath()
    sys.path += [input_api.os_path.join(cwd, '..', '..', 'tools')]
    import web_dev_style.js_checker
    files_to_check = input_api.AffectedFiles(
        file_filter=lambda f: f.LocalPath().endswith(('.js', '.ts')) and
        _IsOutsideSrc(input_api, f),
        include_deletes=False)
    if files_to_check:
      results += web_dev_style.js_checker.JSChecker(
          input_api, output_api).RunEsLintChecks(files_to_check)
  finally:
    sys.path = old_sys_path
  results += input_api.canned_checks.CheckPatchFormatted(input_api, output_api,
                                                         check_js=True)
  return results
