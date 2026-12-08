# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Presubmit script for //chrome/test.

See https://www.chromium.org/developers/how-tos/depottools/presubmit-scripts/
for more details about the presubmit API built into depot_tools.
"""

PRESUBMIT_VERSION = '2.0.0'

# BUILD.gn files that are edited by many concurrent CLs. The global
# CheckPatchFormatted() in the root PRESUBMIT.py only emits a warning, which is
# easy to miss; when unformatted edits to these large, high-traffic files land
# close together they cause `gn format` churn and needless merge conflicts.
# Enforce `git cl format` as an error on these specific files only, to keep the
# blast radius small.
_FORMAT_REQUIRED_FILES = ('chrome/test/BUILD.gn',)


def CheckHighTrafficBuildGnFormatted(input_api, output_api):
  return input_api.canned_checks.CheckPatchFormatted(
    input_api,
    output_api,
    result_factory=output_api.PresubmitError,
    file_filter=lambda f: f.LocalPath() in _FORMAT_REQUIRED_FILES,
  )


_TEST_BUILD_GN = 'chrome/test/BUILD.gn'
_TEST_DIR = 'chrome/test'

# Matches a quoted test source file, e.g. "../browser/foo/foo_unittest.cc" or
# "//chrome/browser/foo/foo_browsertest.cc". Paths built from GN variables
# (e.g. "$root_gen_dir/...") are ignored.
_TEST_SOURCE_RE = r'"([^"$]*test\.(?:cc|mm))"'


def _StripComment(line):
  """Returns `line` without its GN comment, if any.

  A "#" starts a comment unless it is inside a string, so both
  `# "foo_unittest.cc"` and `"foo.cc",  # Was "foo_unittest.cc".` keep only the
  code before the comment.
  """
  in_string = False
  escaped = False
  for i, c in enumerate(line):
    if escaped:
      escaped = False
    elif c == '\\':
      escaped = True
    elif c == '"':
      in_string = not in_string
    elif c == '#' and not in_string:
      return line[:i]
  return line


def _GetTestSources(input_api, lines):
  """Returns the set of test source files listed in `lines`.

  Paths are normalized to be relative to the source root, e.g.
  "../browser/foo/foo_unittest.cc" and "//chrome/browser/foo/foo_unittest.cc"
  both become "chrome/browser/foo/foo_unittest.cc".
  """
  # GN paths always use forward slashes, regardless of the host OS.
  import posixpath

  sources = set()
  for line in lines:
    line = _StripComment(line)
    for path in input_api.re.findall(_TEST_SOURCE_RE, line):
      if path.startswith('//'):
        path = path[2:]
      else:
        path = posixpath.join(_TEST_DIR, path)
      sources.add(posixpath.normpath(path))
  return sources


def CheckNoNewTestSources(input_api, output_api):
  """Warns when test files outside //chrome/test are added to its BUILD.gn.

  New tests should go in a test target in the BUILD.gn of the directory that
  contains them (for example a "unit_tests" or "browser_tests" source_set),
  which chrome/test/BUILD.gn then depends on. See https://crbug.com/521960574.
  """
  new_sources = set()
  for f in input_api.AffectedFiles(include_deletes=False):
    if f.LocalPath().replace('\\', '/') != _TEST_BUILD_GN:
      continue
    old = _GetTestSources(input_api, f.OldContents())
    new = _GetTestSources(input_api, f.NewContents())
    new_sources |= new - old

  new_sources = sorted(
    s for s in new_sources if not s.startswith(_TEST_DIR + '/')
  )
  if not new_sources:
    return []
  return [
    output_api.PresubmitPromptWarning(
      f'Please don\'t add new test files to {_TEST_BUILD_GN}. Instead, add '
      'them to a test target (e.g. a "unit_tests" or "browser_tests" '
      'source_set) in the BUILD.gn file of the directory containing the '
      f'test, and depend on that target from {_TEST_BUILD_GN}. See '
      'https://crbug.com/521960574.',
      items=new_sources,
    )
  ]


_TEST_DATA_DIR = 'chrome/test/data'
_TEST_DATA_JSON = 'chrome/test/data/test_data_without_webui.json'
_TEST_DATA_IGNORED_ENTRIES = frozenset(
  {
    'BUILD.gn',
    'DIR_METADATA',
    'OWNERS',
    'firefox3_searchplugins/',
    'pdf_private/',
    'test_data_without_webui.json',
    'webui/',
  }
)


def CheckChromeTestDataJsonInSync(input_api, output_api):
  """Checks chrome/test/data/ top-level entries against test_data_without_webui.json."""
  added_entries = set()
  deleted_entries = set()
  json_content = None
  json_modified = False

  for f in input_api.AffectedFiles(include_deletes=True):
    local_path = f.LocalPath().replace('\\', '/')
    if local_path == _TEST_DATA_JSON and f.Action() != 'D':
      json_content = '\n'.join(f.NewContents())
      json_modified = True
      continue
    if not local_path.startswith(_TEST_DATA_DIR + '/'):
      continue
    rel = local_path[len(_TEST_DATA_DIR) + 1 :]
    entry = rel.split('/', 1)[0] + '/' if '/' in rel else rel
    if entry in _TEST_DATA_IGNORED_ENTRIES:
      continue
    if f.Action() == 'A':
      added_entries.add(entry)
    elif f.Action() == 'D':
      deleted_entries.add(entry)

  if not added_entries and not deleted_entries and not json_modified:
    return []

  if json_content is None:
    json_path = input_api.os_path.join(
      input_api.PresubmitLocalPath(), 'data', 'test_data_without_webui.json'
    )
    json_content = input_api.ReadFile(json_path)

  try:
    parsed = input_api.json.loads(json_content)
  except ValueError as e:
    return [
      output_api.PresubmitError(f'Invalid JSON in {_TEST_DATA_JSON}: {e}')
    ]

  directories = parsed.get('directories', [])
  files = parsed.get('files', [])
  excluded = parsed.get('excluded', [])
  included_entries = set(directories) | set(files)
  accounted_entries = included_entries | set(excluded)
  results = []

  disallowed = sorted(included_entries & {'webui/', 'webui'})
  if disallowed:
    results.append(
      output_api.PresubmitError(
        f'Do not add "webui/" to "directories" or "files" in '
        f'{_TEST_DATA_JSON}. Doing so causes `gn analyze` to run unrelated '
        'tests when chrome/test/data/webui/ files change.',
        items=disallowed,
      )
    )

  missing = sorted(added_entries - accounted_entries)
  if missing:
    results.append(
      output_api.PresubmitError(
        f'New top-level entries under {_TEST_DATA_DIR}/ are not listed in '
        f'{_TEST_DATA_JSON}. Please add them to "directories"/"files" in '
        f'{_TEST_DATA_JSON} so that desktop/ChromeOS tests can access them at '
        'runtime on the bots, or to "excluded" if they are only listed in a '
        'specific test target\'s `data` list.',
        items=missing,
      )
    )

  stale = []
  for entry in sorted(deleted_entries & accounted_entries):
    if entry.endswith('/'):
      dir_path = input_api.os_path.join(
        input_api.PresubmitLocalPath(), 'data', entry.rstrip('/')
      )
      if not input_api.os_path.exists(dir_path):
        stale.append(entry)
    else:
      stale.append(entry)
  if stale:
    results.append(
      output_api.PresubmitError(
        f'Deleted top-level entries under {_TEST_DATA_DIR}/ are still listed '
        f'in {_TEST_DATA_JSON}. Please remove them to avoid broken test runs '
        'on the bots.',
        items=stale,
      )
    )

  return results
