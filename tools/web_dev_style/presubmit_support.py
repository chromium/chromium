# Copyright 2017 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.


from . import html_checker
from . import js_checker
from . import resource_checker
from . import added_js_files_check
from . import added_polymer_imports_check


def IsResource(f):
  return f.LocalPath().endswith(('.html', '.css', '.js', '.ts'))


def CheckStyle(input_api, output_api, file_filter=lambda f: True):
  apis = input_api, output_api
  wrapped_filter = lambda f: file_filter(f) and IsResource(f)
  checkers = [
    html_checker.HtmlChecker(*apis, file_filter=wrapped_filter),
    js_checker.JSChecker(*apis, file_filter=wrapped_filter),
    resource_checker.ResourceChecker(*apis, file_filter=wrapped_filter),
  ]
  results = []
  for checker in checkers:
    results.extend(checker.RunChecks())
  return results


def CheckStyleESLint(input_api, output_api):
  should_check = lambda f: f.LocalPath().endswith(('.js', '.ts'))
  files_to_check = input_api.AffectedFiles(
    file_filter=should_check, include_deletes=False
  )
  if not files_to_check:
    return []
  return js_checker.JSChecker(input_api, output_api).RunEsLintChecks(
    files_to_check
  )


def DisallowIncludes(input_api, output_api, msg):
  return resource_checker.ResourceChecker(
    input_api, output_api, file_filter=IsResource
  ).DisallowIncludes(msg)


def DisallowNewJsFiles(input_api, output_api, file_filter=lambda f: True):
  return added_js_files_check.AddedJsFilesCheck(
    input_api, output_api, file_filter=file_filter
  )


def DisallowNewPolymerElements(
  input_api, output_api, file_filter=lambda f: True
):
  return added_polymer_imports_check.AddedPolymerImportsCheck(
    input_api, output_api, file_filter=file_filter
  )


def CheckWebUI(
  input_api,
  output_api,
  *,
  js_excluded_paths=(),
  polymer_excluded_paths=(),
  check_svgs=True,
  check_style=True,
):
  """Runs the standard suite of Chromium WebUI presubmit checks."""
  import os
  import sys

  results = []
  tools_dir = os.path.normpath(os.path.join(os.path.dirname(__file__), '..'))

  results += input_api.canned_checks.CheckLongLines(
    input_api, output_api, 80, lambda x: x.LocalPath().endswith('.html')
  )

  old_sys_path = sys.path[:]
  try:
    sys.path.append(os.path.join(tools_dir, 'resources', 'icon_checker'))
    import icon_checker

    affected_icons = icon_checker.ExtractIconsFromHtml(input_api)
    results += icon_checker.CheckIcons(input_api, output_api, affected_icons)
  finally:
    sys.path = old_sys_path

  if check_svgs:
    old_sys_path = sys.path[:]
    try:
      sys.path.append(tools_dir)
      from resources import svgo_presubmit

      results += svgo_presubmit.CheckOptimized(input_api, output_api)
    finally:
      sys.path = old_sys_path

  if check_style:
    results += CheckStyle(input_api, output_api)

  def js_excluded(f):
    path = f.UnixLocalPath()
    return any(path.startswith(p) for p in js_excluded_paths)

  results += DisallowNewJsFiles(
    input_api, output_api, lambda f: not js_excluded(f)
  )

  def polymer_excluded(f):
    path = f.UnixLocalPath()
    return any(path.startswith(p) for p in polymer_excluded_paths)

  results += DisallowNewPolymerElements(
    input_api, output_api, lambda f: not polymer_excluded(f)
  )

  return results
