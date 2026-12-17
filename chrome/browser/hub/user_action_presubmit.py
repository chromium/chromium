# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Shared non-blocking Java User Action presubmit checks.

Unregistered Java RecordUserAction literals return PresubmitPromptOrNotify
(prompts on upload, notifies on commit). Missing UserActionTester coverage
returns PresubmitNotifyResult.
"""

from __future__ import annotations

from collections.abc import Sequence
import re
import subprocess

ACTIONS_XML_PATH = 'tools/metrics/actions/actions.xml'

_JAVA_EXTENSION = '.java'
_TEST_PATH_SEGMENTS = ('/javatests/', '/junit/')
_TEST_SUFFIXES = (
  'Test.java',
  'Tests.java',
  'TestBase.java',
  'TestHelper.java',
  'TestRule.java',
  'TestUtils.java',
)

# Tokenizes Java text blocks, string/char literals, and line/block comments in
# one pass so comment tokens inside strings (such as "image/*") are preserved
# and trailing inline comments are stripped.
_JAVA_STRING_OR_COMMENT_RE = re.compile(
  r'"""(?:\\.|"(?!"")|[^"\\])*"""|'
  r'"(?:\\[^\n]|[^"\\\n])*"|'
  r"'(?:\\[^\n]|[^'\\\n])*'|"
  r'//[^\n]*|'
  r'/\*.*?(?:\*/|\Z)',
  re.DOTALL,
)

# Full string literals only (closing ")" right after the quote) so dynamic
# concatenation like RecordUserAction.record("Prefix." + suffix) is not
# misread as the literal "Prefix.".
_JAVA_ACTION_LITERAL_RE = re.compile(
  r'\bRecordUserAction\.record\(\s*"([^"]+)"\s*\)'
)


def _NormalizeUnixPath(path: str) -> str:
  normalized = path.replace('\\', '/')
  while normalized.startswith('./'):
    normalized = normalized[2:]
  return normalized


def _IsTestFile(unix_path: str) -> bool:
  return unix_path.endswith(_TEST_SUFFIXES) or any(
    segment in unix_path for segment in _TEST_PATH_SEGMENTS
  )


def _StripCodeComments(text: str) -> str:
  def _Replace(match: re.Match[str]) -> str:
    token = match.group(0)
    if token[0] in ('"', "'"):
      return token
    newlines = token.count('\n')
    return '\n' * newlines if newlines else ' '

  return _JAVA_STRING_OR_COMMENT_RE.sub(_Replace, text)


def _ExtractActionLiterals(cleaned_text: str) -> set[str]:
  return set(_JAVA_ACTION_LITERAL_RE.findall(cleaned_text))


def _AllAffectedFiles(input_api):
  change_files = input_api.change.AffectedFiles(include_deletes=True)
  if change_files:
    return change_files
  return input_api.AffectedFiles(include_deletes=True)


def _ReadOldText(affected_file) -> tuple[str | None, Exception | None]:
  """Reads pre-change file contents, returning (None, error) on SCM failure."""
  if affected_file.Action() == 'A':
    return '', None
  try:
    return '\n'.join(affected_file.OldContents() or []), None
  except (RuntimeError, OSError, subprocess.CalledProcessError) as e:
    return None, e


def _LoadActionUtils(input_api):
  actions_dir = input_api.os_path.join(
    input_api.change.RepositoryRoot(), 'tools', 'metrics', 'actions'
  )
  added = actions_dir not in input_api.sys.path
  try:
    if added:
      input_api.sys.path.append(actions_dir)
    import setup_modules  # pylint: disable=unused-import,import-outside-toplevel  # noqa: F401
    from chromium_src.tools.metrics.actions import action_utils  # pylint: disable=import-outside-toplevel

    return action_utils
  finally:
    if added and actions_dir in input_api.sys.path:
      input_api.sys.path.remove(actions_dir)


def _LoadExpandedActions(
  input_api,
  actions_xml_file,
) -> tuple[dict | None, Exception | None]:
  """Parses actions.xml and returns (expanded_actions, parse_error)."""
  try:
    action_utils = _LoadActionUtils(input_api)
    if actions_xml_file is not None:
      new_xml = '\n'.join(actions_xml_file.NewContents())
    else:
      abs_actions_path = input_api.os_path.join(
        input_api.change.RepositoryRoot(), ACTIONS_XML_PATH
      )
      new_xml = input_api.ReadFile(abs_actions_path)
    new_actions_dict, _, _ = action_utils.ParseActionFile(new_xml)
    return action_utils.CreateActionsFromVariants(new_actions_dict), None
  except Exception as e:  # pylint: disable=broad-exception-caught
    return None, e


def _LoadAddedExpandedActions(
  input_api,
  actions_xml_file,
  expanded_actions: dict,
) -> tuple[list[str], Exception | None]:
  """Parses pre-change actions.xml and returns (added_actions, error)."""
  old_text, read_error = _ReadOldText(actions_xml_file)
  if read_error is not None:
    return [], read_error

  old_expanded_actions: dict = {}
  have_old_baseline = actions_xml_file.Action() == 'A'
  if not have_old_baseline and old_text:
    try:
      action_utils = _LoadActionUtils(input_api)
      old_actions_dict, _, _ = action_utils.ParseActionFile(old_text)
      old_expanded_actions = action_utils.CreateActionsFromVariants(
        old_actions_dict
      )
      have_old_baseline = True
    except Exception as e:  # pylint: disable=broad-exception-caught
      return [], e

  if not have_old_baseline:
    return [], None
  return sorted(expanded_actions.keys() - old_expanded_actions.keys()), None


def CheckUserActions(input_api, output_api) -> list:
  """Runs non-blocking Java User Action registration and test checks.

  Args:
    input_api: Depot tools presubmit InputApi.
    output_api: Depot tools presubmit OutputApi.

  Returns:
    List of PresubmitPromptOrNotify and PresubmitNotifyResult items (never
    PresubmitError).
  """
  if input_api.no_diffs:
    return []

  os_path = input_api.os_path
  repo_root = input_api.change.RepositoryRoot()
  local_dir = _NormalizeUnixPath(
    os_path.relpath(input_api.PresubmitLocalPath(), repo_root)
  )
  local_prefix = '' if local_dir == '.' else local_dir + '/'

  actions_xml_file = None
  cl_old_literals: set[str] = set()
  local_added_literals: dict[str, set[str]] = {}
  unread_old_java_files = []
  candidate_test_files = []

  # Phase 1: inspect local non-deleted Java files first so changes with no
  # local User Action additions avoid reading unrelated files across the CL.
  for f in _AllAffectedFiles(input_api):
    unix_path = _NormalizeUnixPath(f.LocalPath())
    action = f.Action()
    is_deleted = action == 'D'

    if unix_path == ACTIONS_XML_PATH:
      if not is_deleted:
        actions_xml_file = f
      continue

    if not unix_path.endswith(_JAVA_EXTENSION):
      continue

    if _IsTestFile(unix_path):
      if not is_deleted:
        candidate_test_files.append(f)
      continue

    if not is_deleted and unix_path.startswith(local_prefix):
      new_cleaned = _StripCodeComments('\n'.join(f.NewContents()))
      new_literals = _ExtractActionLiterals(new_cleaned)
      if not new_literals:
        if action != 'A':
          unread_old_java_files.append((f, unix_path))
        continue
      old_text, read_error = _ReadOldText(f)
      if read_error is not None:
        return [
          output_api.PresubmitNotifyResult(
            f'Skipped User Action checks: failed to read old contents of'
            f' {unix_path}: {read_error}'
          )
        ]
      old_literals = (
        _ExtractActionLiterals(_StripCodeComments(old_text))
        if old_text
        else set()
      )
      cl_old_literals.update(old_literals)
      file_added_literals = new_literals - old_literals
      if file_added_literals:
        local_added_literals[unix_path] = file_added_literals
    elif action != 'A':
      unread_old_java_files.append((f, unix_path))

  if not local_added_literals:
    return []

  # Phase 2: check pre-change contents of remaining Java files to ignore
  # literals moved from another file in the same CL.
  for f, unix_path in unread_old_java_files:
    old_text, read_error = _ReadOldText(f)
    if read_error is not None:
      return [
        output_api.PresubmitNotifyResult(
          f'Skipped User Action checks: failed to read old contents of'
          f' {unix_path}: {read_error}'
        )
      ]
    if old_text:
      cl_old_literals.update(
        _ExtractActionLiterals(_StripCodeComments(old_text))
      )

  filtered_local_literals: dict[str, set[str]] = {}
  for path, literals in local_added_literals.items():
    added = literals - cl_old_literals
    if added:
      filtered_local_literals[path] = added

  if not filtered_local_literals:
    return []

  results = []
  expanded_actions, parse_error = _LoadExpandedActions(
    input_api, actions_xml_file
  )
  if parse_error is not None:
    results.append(
      output_api.PresubmitNotifyResult(
        f'Skipped User Action checks: failed to parse {ACTIONS_XML_PATH}:'
        f' {parse_error}'
      )
    )
    return results

  # 1. New Java User Action literals missing from actions.xml.
  missing_items = []
  matched_local_literals: set[str] = set()
  for path in sorted(filtered_local_literals):
    for name in sorted(filtered_local_literals[path]):
      if name not in expanded_actions:
        missing_items.append(f'{path}: "{name}"')
      else:
        matched_local_literals.add(name)
  if missing_items:
    results.append(
      output_api.PresubmitPromptOrNotify(
        f'New User Action literals are missing from {ACTIONS_XML_PATH}.'
        ' Run tools/metrics/actions/extract_actions.py or add them with'
        ' owners and a description:',
        items=missing_items,
      )
    )

  # 2. Added actions.xml entries (including variants) matching a local added
  #    literal without a new UserActionTester assertion.
  if actions_xml_file is not None and matched_local_literals:
    added_expanded_actions, old_xml_error = _LoadAddedExpandedActions(
      input_api, actions_xml_file, expanded_actions
    )
    if old_xml_error is not None:
      results.append(
        output_api.PresubmitNotifyResult(
          f'Skipped User Action test check: failed to read old'
          f' {ACTIONS_XML_PATH}: {old_xml_error}'
        )
      )
      return results
    scoped_added = [
      name for name in added_expanded_actions if name in matched_local_literals
    ]
    if scoped_added:
      test_files_with_tester, test_read_error = _CollectUserActionTests(
        candidate_test_files
      )
      if test_read_error is not None:
        results.append(
          output_api.PresubmitNotifyResult(
            'Skipped User Action test check: failed to read old test'
            f' contents: {test_read_error}'
          )
        )
        return results
      untested = [
        name
        for name in scoped_added
        if not _HasAddedUserActionTest(name, test_files_with_tester)
      ]
      if untested:
        results.append(
          output_api.PresubmitNotifyResult(
            f'New {ACTIONS_XML_PATH} entries have no matching'
            ' UserActionTester assertion in modified test files:',
            items=untested,
          )
        )

  return results


def _CollectUserActionTests(
  candidate_test_files: Sequence,
) -> tuple[list[tuple[str, str]], Exception | None]:
  test_files_with_tester: list[tuple[str, str]] = []
  for f in candidate_test_files:
    new_text = '\n'.join(f.NewContents())
    if 'UserActionTester' not in new_text:
      continue
    old_text, read_error = _ReadOldText(f)
    if read_error is not None:
      return [], read_error
    test_files_with_tester.append((old_text or '', new_text))
  return test_files_with_tester, None


def _HasAddedUserActionTest(
  action_name: str,
  test_files_with_tester: Sequence[tuple[str, str]],
) -> bool:
  quoted = f'"{action_name}"'
  for old_text, new_text in test_files_with_tester:
    if new_text.count(quoted) > old_text.count(quoted):
      return True
  return False
