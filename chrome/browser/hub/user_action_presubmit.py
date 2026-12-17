# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Shared non-blocking Java User Action and button click metric checks.

Unregistered Java RecordUserAction literals return PresubmitPromptOrNotify
(prompts on upload, notifies on commit). Missing button click metrics and
UserActionTester coverage return PresubmitNotifyResult.
"""

from __future__ import annotations

from collections import Counter, defaultdict
from collections.abc import Sequence
import re
import subprocess

ACTIONS_XML_PATH = 'tools/metrics/actions/actions.xml'
HISTOGRAMS_DIR_PREFIX = 'tools/metrics/histograms/'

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
_IGNORED_ENUM_ENTRIES = frozenset(
  {
    'ALL',
    'COUNT',
    'FOR_TESTING',
    'MAX_VALUE',
    'MIN_VALUE',
    'NONE',
    'NUM_ENTRIES',
  }
)
_WRAPPER_PRESUBMITS = (
  ('chrome', 'android', 'features', 'tab_ui', 'PRESUBMIT.py'),
  ('chrome', 'browser', 'tab_ui', 'PRESUBMIT.py'),
)
_NON_BUTTON_ID_SUFFIXES = (
  '_background',
  '_bar',
  '_barrier',
  '_container',
  '_container_shadow',
  '_divider',
  '_group',
  '_holder',
  '_icon',
  '_label',
  '_layout',
  '_shadow',
  '_spacer',
  '_stub',
  '_text',
  '_wrapper',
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
_CLICK_METRIC_CALL_RE = re.compile(
  r'\b(?:'
  r'RecordUserAction\.record|'
  r'RecordHistogram\.record[A-Za-z0-9_]*|'
  r'[A-Za-z0-9_]*Metrics(?:Helper|Recorder|Utils)?\.record[A-Za-z0-9_]*|'
  r'BrowserUiUtils\.record[A-Za-z0-9_]*'
  r')\('
)

# XML layout button detection.
_XML_COMMENT_RE = re.compile(r'<!--.*?-->', re.DOTALL)
_XML_OPEN_TAG_RE = re.compile(
  r'<([A-Za-z0-9_.$]+)\b((?:[^>"\']|"[^"]*"|\'[^\']*\')*?)/?>',
  re.DOTALL,
)
_XML_ID_RE = re.compile(r'\bandroid:id\s*=\s*["\']@\+?id/([^"\']+)["\']')
_BUTTON_TAG_SIMPLE_NAME_RE = re.compile(
  r'^[A-Za-z0-9_]*Button(?:Compat|View)?$'
)
_BUTTON_ID_TOKEN_RE = re.compile(r'(?:^|_)button(?:$|_)', re.IGNORECASE)

# Java click wiring detection (ignores null teardowns).
_CLICK_PROP_KEY_NAME = (
  r'(?:ON_PRESS_CALLBACK|ON_CLICK_LISTENER|CLICK_LISTENER|CLICK_HANDLER|'
  r'CLICK_WITH_META_CALLBACK|ON_[A-Z0-9_]*_CLICK|'
  r'[A-Z0-9_]*_CLICK_(?:LISTENER|HANDLER|RUNNABLE)|'
  r'[A-Z0-9_]*_BUTTON_CALLBACK)'
)
# Unrolled-loop pattern: each nested repetition is delimited by '<' and '>',
# keeping runtime O(N) on long non-matching generic property keys.
_TYPE_ARG_L0 = r'[^<>]*'
_TYPE_ARG_L1 = rf'[^<>]*(?:<{_TYPE_ARG_L0}>[^<>]*)*'
_TYPE_ARG_L2 = rf'[^<>]*(?:<{_TYPE_ARG_L1}>[^<>]*)*'
_NESTED_TYPE_ARGS = rf'<(?!>){_TYPE_ARG_L2}>'
_JAVA_CLICK_KEY_DECL_RE = re.compile(
  rf'\b(?:Writable|Readable)ObjectPropertyKey{_NESTED_TYPE_ARGS}\s+'
  rf'({_CLICK_PROP_KEY_NAME})\b'
)
_JAVA_CLICK_BINDING_RE = re.compile(
  r'(?:'
  r'\.setOnClickListener\((?!\s*null\s*\))|'
  r'\.setClickCallback\((?!\s*null\s*\))|'
  r'\.setOnPress\((?!\s*null\s*\))|'
  r'\bnew\s+TabActionButtonData\(\s*(?:[^,()]|\([^()]*\))*,(?!\s*null\s*\))|'
  rf'\.(?:set|with)\(\s*(?:[A-Za-z0-9_.]+\.)?{_CLICK_PROP_KEY_NAME}'
  r'\s*,(?!\s*null\s*\))'
  r')'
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


def _IsLayoutXml(unix_path: str) -> bool:
  return unix_path.endswith('.xml') and '/res/layout' in unix_path


def _IsHistogramXml(unix_path: str) -> bool:
  return unix_path.startswith(HISTOGRAMS_DIR_PREFIX) and unix_path.endswith(
    '.xml'
  )


def _StripCodeComments(text: str) -> str:
  def _Replace(match: re.Match[str]) -> str:
    token = match.group(0)
    if token[0] in ('"', "'"):
      return token
    newlines = token.count('\n')
    return '\n' * newlines if newlines else ' '

  return _JAVA_STRING_OR_COMMENT_RE.sub(_Replace, text)


def _ExtractXmlButtons(text: str) -> Counter:
  """Returns a Counter of button identifiers or widget tags in a layout XML."""
  cleaned = _XML_COMMENT_RE.sub('', text)
  buttons: Counter = Counter()
  for tag_name, attrs in _XML_OPEN_TAG_RE.findall(cleaned):
    simple_name = tag_name.rsplit('.', 1)[-1]
    id_match = _XML_ID_RE.search(attrs)
    view_id = id_match.group(1) if id_match else None

    if _BUTTON_TAG_SIMPLE_NAME_RE.match(simple_name):
      if view_id:
        buttons[f'@+id/{view_id}'] += 1
      else:
        buttons[f'<{simple_name}>'] += 1
    elif view_id and _BUTTON_ID_TOKEN_RE.search(view_id):
      if not view_id.lower().endswith(_NON_BUTTON_ID_SUFFIXES):
        buttons[f'@+id/{view_id}'] += 1
  return buttons


class _JavaSignalTotals:
  """CL-wide totals for Java User Action, click, and metric signals."""

  def __init__(self) -> None:
    self.literals: set[str] = set()
    self.click_keys: Counter = Counter()
    self.click_bindings = 0
    self.metric_calls = 0

  def Add(
    self,
    literals: set[str],
    click_keys: Counter,
    click_bindings: int,
    metric_calls: int,
  ) -> None:
    self.literals.update(literals)
    self.click_keys.update(click_keys)
    self.click_bindings += click_bindings
    self.metric_calls += metric_calls


def _ScanJavaSignals(
  cleaned_text: str,
) -> tuple[set[str], Counter, int, int]:
  """Extracts (action_literals, click_keys, click_bindings, metric_calls)."""
  if not cleaned_text:
    return set(), Counter(), 0, 0
  return (
    set(_JAVA_ACTION_LITERAL_RE.findall(cleaned_text)),
    Counter(_JAVA_CLICK_KEY_DECL_RE.findall(cleaned_text)),
    len(_JAVA_CLICK_BINDING_RE.findall(cleaned_text)),
    len(_CLICK_METRIC_CALL_RE.findall(cleaned_text)),
  )


def _StripStringAndCharLiterals(cleaned_text: str) -> str:
  def _Blank(match: re.Match[str]) -> str:
    token = match.group(0)
    newlines = token.count('\n')
    return '\n' * newlines if newlines else ' '

  return _JAVA_STRING_OR_COMMENT_RE.sub(_Blank, cleaned_text)


def _ExtractEnumEntries(cleaned_text: str, enum_name: str) -> set[str]:
  """Extracts Java @IntDef or enum constant names at top-level brace depth."""
  sanitized = _StripStringAndCharLiterals(cleaned_text)
  header = re.search(
    rf'(@interface|\benum)\s+{re.escape(enum_name)}\b[^{{]*\{{',
    sanitized,
  )
  if not header:
    return set()
  is_java_enum = header.group(1) == 'enum'
  depth = 1
  paren_depth = 0
  pos = header.end()
  top_level_chars: list[str] = []
  while pos < len(sanitized) and depth > 0:
    ch = sanitized[pos]
    if ch == '{':
      depth += 1
    elif ch == '}':
      depth -= 1
    elif depth == 1:
      if is_java_enum:
        if ch == '(':
          paren_depth += 1
        elif ch == ')':
          paren_depth = max(0, paren_depth - 1)
        elif paren_depth == 0:
          if ch == ';':
            break
          top_level_chars.append(ch)
      else:
        top_level_chars.append(ch)
    pos += 1
  body = ''.join(top_level_chars)
  entries: set[str] = set()
  if is_java_enum:
    for item in body.split(','):
      stripped = re.sub(
        r'^(?:@[A-Za-z0-9_.]+(?:\([^)]*\))?\s*)+', '', item.strip()
      )
      match = re.match(r'^([A-Z][A-Z0-9_]*)\b', stripped)
      if match:
        name = match.group(1)
        if name not in _IGNORED_ENUM_ENTRIES and not name.startswith(
          'DEPRECATED_'
        ):
          entries.add(name)
    return entries

  for line in body.splitlines():
    stripped = line.strip()
    if stripped.startswith('@'):
      stripped = re.sub(r'^(?:@[A-Za-z0-9_.]+(?:\([^)]*\))?\s*)+', '', stripped)
    match = re.match(
      r'^(?:(?:public|static|final)\s+)*int\s+([A-Z][A-Z0-9_]*)\s*=',
      stripped,
    )
    if not match:
      continue
    name = match.group(1)
    if name in _IGNORED_ENUM_ENTRIES or name.startswith('DEPRECATED_'):
      continue
    entries.add(name)
  return entries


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


def CheckPresubmitTests(input_api, output_api) -> list:
  """Runs chrome/browser/hub/PRESUBMIT_test.py when shared checks change.

  Root PRESUBMIT.py runs PRESUBMIT_test.py only when hub/PRESUBMIT.py or
  hub/PRESUBMIT_test.py changes. This covers edits to user_action_presubmit.py
  or wrapper PRESUBMIT.py files without double-running.
  """
  if input_api.no_diffs:
    return []
  os_path = input_api.os_path

  def _Norm(path: str) -> str:
    return os_path.normcase(os_path.normpath(path))

  repo_root = input_api.change.RepositoryRoot()
  hub_dir = os_path.normpath(
    os_path.join(repo_root, 'chrome', 'browser', 'hub')
  )
  hub_test = os_path.join(hub_dir, 'PRESUBMIT_test.py')
  if not os_path.isfile(hub_test):
    return []

  local_dir = os_path.normpath(input_api.PresubmitLocalPath())
  local_dir_key = _Norm(local_dir)
  hub_dir_key = _Norm(hub_dir)

  changed_paths = {
    _Norm(f.AbsoluteLocalPath())
    for f in _AllAffectedFiles(input_api)
    if f.Action() != 'D'
  }
  hub_presubmit_key = _Norm(os_path.join(hub_dir, 'PRESUBMIT.py'))
  hub_test_key = _Norm(hub_test)
  hub_helper_key = _Norm(os_path.join(hub_dir, 'user_action_presubmit.py'))
  if changed_paths & {hub_presubmit_key, hub_test_key}:
    return []

  if local_dir_key == hub_dir_key:
    if hub_helper_key not in changed_paths:
      return []
  else:
    local_presubmit_key = _Norm(os_path.join(local_dir, 'PRESUBMIT.py'))
    if (
      local_presubmit_key not in changed_paths
      or hub_helper_key in changed_paths
    ):
      return []
    changed_wrappers = sorted(
      _Norm(os_path.join(repo_root, *parts))
      for parts in _WRAPPER_PRESUBMITS
      if _Norm(os_path.join(repo_root, *parts)) in changed_paths
    )
    if changed_wrappers and local_presubmit_key != changed_wrappers[0]:
      return []

  return input_api.RunTests(
    input_api.canned_checks.GetUnitTestsInDirectory(
      input_api,
      output_api,
      hub_dir,
      files_to_check=[r'^PRESUBMIT_test\.py$'],
    )
  )


def CheckUserActions(
  input_api,
  output_api,
  target_enums: Sequence[tuple[str, str]] = (),
) -> list:
  """Runs non-blocking Java User Action and button click metric checks.

  Args:
    input_api: Depot tools presubmit InputApi.
    output_api: Depot tools presubmit OutputApi.
    target_enums: Optional sequence of (repo_relative_path, enum_name) pairs
      for surface enums whose new entries should include a click metric.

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
  normalized_enums: dict[str, list[str]] = defaultdict(list)
  for path, enum_name in target_enums:
    normalized_enums[_NormalizeUnixPath(path)].append(enum_name)

  actions_xml_file = None
  cl_edited_histogram_xml = False

  # CL-wide totals prevent false positives on file moves and modularization.
  cl_old_java = _JavaSignalTotals()
  cl_new_java = _JavaSignalTotals()
  cl_old_xml_buttons: Counter = Counter()
  cl_new_xml_buttons: Counter = Counter()

  # Directory-scoped signals to report if CL-wide net additions are positive.
  local_added_literals: dict[str, set[str]] = {}
  local_added_xml_buttons: dict[str, Counter] = {}
  local_added_click_keys: dict[str, Counter] = {}
  local_click_binding_deltas: dict[str, int] = {}
  local_added_enum_entries: list[tuple[str, str, str]] = []
  missing_target_enums: list[str] = []

  unread_old_xml_files = []
  unread_new_xml_files = []
  unread_old_java_files = []
  unread_new_java_files = []
  phase1_old_java_cleaned: list[str] = []
  candidate_test_files = []

  def _MissingTargetEnumResults() -> list:
    if not missing_target_enums:
      return []
    presubmit_path = (
      f'{local_prefix}PRESUBMIT.py' if local_prefix else 'PRESUBMIT.py'
    )
    return [
      output_api.PresubmitNotifyResult(
        'Watched surface enums were moved, renamed, or deleted. Update'
        f' _TARGET_ENUMS in {presubmit_path}:',
        items=sorted(set(missing_target_enums)),
      )
    ]

  def _ReadErrorNotice(path: str, error: Exception) -> list:
    return _MissingTargetEnumResults() + [
      output_api.PresubmitNotifyResult(
        'Skipped User Action checks: failed to read old contents of'
        f' {path}: {error}'
      )
    ]

  # Phase 1: inspect local non-deleted files first so changes with no local
  # User Action or button additions avoid reading unrelated files across the CL.
  for f in _AllAffectedFiles(input_api):
    unix_path = _NormalizeUnixPath(f.LocalPath())
    action = f.Action()
    is_deleted = action == 'D'
    is_local = unix_path.startswith(local_prefix)

    if unix_path == ACTIONS_XML_PATH:
      if not is_deleted:
        actions_xml_file = f
      continue

    if _IsHistogramXml(unix_path):
      if not is_deleted:
        cl_edited_histogram_xml = True
      continue

    if _IsLayoutXml(unix_path):
      if is_local and not is_deleted:
        new_buttons = _ExtractXmlButtons('\n'.join(f.NewContents()))
        cl_new_xml_buttons.update(new_buttons)
        if not new_buttons:
          if action != 'A':
            unread_old_xml_files.append((f, unix_path))
          continue
        old_text, read_error = _ReadOldText(f)
        if read_error is not None:
          return _ReadErrorNotice(unix_path, read_error)
        old_buttons = _ExtractXmlButtons(old_text) if old_text else Counter()
        cl_old_xml_buttons.update(old_buttons)
        file_added_buttons = new_buttons - old_buttons
        if file_added_buttons:
          local_added_xml_buttons[unix_path] = file_added_buttons
      else:
        if action != 'A':
          unread_old_xml_files.append((f, unix_path))
        if not is_deleted:
          unread_new_xml_files.append(f)
      continue

    if not unix_path.endswith(_JAVA_EXTENSION):
      continue

    if _IsTestFile(unix_path):
      if not is_deleted:
        candidate_test_files.append(f)
      continue

    if is_local and not is_deleted:
      new_cleaned = _StripCodeComments('\n'.join(f.NewContents()))
      new_signals = _ScanJavaSignals(new_cleaned)
      new_literals, new_keys, new_bindings, _ = new_signals
      cl_new_java.Add(*new_signals)
      watched_enums = normalized_enums.get(unix_path, ())
      new_enum_map = {
        enum_name: _ExtractEnumEntries(new_cleaned, enum_name)
        for enum_name in watched_enums
      }
      for enum_name, new_entries in new_enum_map.items():
        if not new_entries:
          missing_target_enums.append(f'{unix_path}: {enum_name}')
      has_new_enum_entries = any(new_enum_map.values())
      if not (new_literals or new_keys or new_bindings or has_new_enum_entries):
        if action != 'A':
          unread_old_java_files.append((f, unix_path))
        continue
      old_text, read_error = _ReadOldText(f)
      if read_error is not None:
        return _ReadErrorNotice(unix_path, read_error)
      old_cleaned = _StripCodeComments(old_text) if old_text else ''
      if old_cleaned:
        phase1_old_java_cleaned.append(old_cleaned)
      old_signals = _ScanJavaSignals(old_cleaned)
      old_literals, old_keys, old_bindings, _ = old_signals
      cl_old_java.Add(*old_signals)
      file_added_literals = new_literals - old_literals
      if file_added_literals:
        local_added_literals[unix_path] = file_added_literals
      added_keys = new_keys - old_keys
      if added_keys:
        local_added_click_keys[unix_path] = added_keys
      binding_delta = new_bindings - old_bindings
      if binding_delta > 0:
        local_click_binding_deltas[unix_path] = binding_delta
      for enum_name, new_entries in new_enum_map.items():
        old_entries = (
          _ExtractEnumEntries(old_cleaned, enum_name) if old_cleaned else set()
        )
        for entry in sorted(new_entries - old_entries):
          local_added_enum_entries.append((unix_path, enum_name, entry))
    else:
      if is_local and is_deleted and unix_path in normalized_enums:
        for enum_name in normalized_enums[unix_path]:
          missing_target_enums.append(f'{unix_path}: {enum_name}')
      if action != 'A':
        unread_old_java_files.append((f, unix_path))
      if not is_deleted:
        unread_new_java_files.append(f)

  results = _MissingTargetEnumResults()
  if not (
    local_added_literals
    or local_added_xml_buttons
    or local_added_click_keys
    or local_click_binding_deltas
    or local_added_enum_entries
  ):
    return results

  # Phase 2: finish CL-wide net-delta and metric accounting for moves/refactors.
  if local_added_xml_buttons:
    for f, unix_path in unread_old_xml_files:
      old_text, read_error = _ReadOldText(f)
      if read_error is not None:
        return _ReadErrorNotice(unix_path, read_error)
      if old_text:
        cl_old_xml_buttons.update(_ExtractXmlButtons(old_text))
    for f in unread_new_xml_files:
      cl_new_xml_buttons.update(_ExtractXmlButtons('\n'.join(f.NewContents())))

  watched_added_enum_names = {
    enum_name for _, enum_name, _ in local_added_enum_entries
  }
  cl_old_enum_entries: dict[str, set[str]] = defaultdict(set)
  for old_cleaned in phase1_old_java_cleaned:
    for enum_name in watched_added_enum_names:
      cl_old_enum_entries[enum_name].update(
        _ExtractEnumEntries(old_cleaned, enum_name)
      )

  for f, unix_path in unread_old_java_files:
    old_text, read_error = _ReadOldText(f)
    if read_error is not None:
      return _ReadErrorNotice(unix_path, read_error)
    if old_text:
      old_cleaned = _StripCodeComments(old_text)
      cl_old_java.Add(*_ScanJavaSignals(old_cleaned))
      for enum_name in watched_added_enum_names:
        cl_old_enum_entries[enum_name].update(
          _ExtractEnumEntries(old_cleaned, enum_name)
        )

  for f in unread_new_java_files:
    cl_new_java.Add(
      *_ScanJavaSignals(_StripCodeComments('\n'.join(f.NewContents())))
    )

  added_enum_entries = [
    f'{path}: {enum_name}.{entry}'
    for path, enum_name, entry in local_added_enum_entries
    if entry not in cl_old_enum_entries[enum_name]
  ]

  net_cl_added_literals = cl_new_java.literals - cl_old_java.literals
  filtered_local_literals: dict[str, set[str]] = {}
  for path, literals in local_added_literals.items():
    added = literals & net_cl_added_literals
    if added:
      filtered_local_literals[path] = added

  new_button_signals = _CollectNewButtonSignals(
    cl_new_xml_buttons - cl_old_xml_buttons,
    local_added_xml_buttons,
    cl_new_java.click_keys - cl_old_java.click_keys,
    local_added_click_keys,
    cl_new_java.click_bindings - cl_old_java.click_bindings,
    local_click_binding_deltas,
    added_enum_entries,
  )
  has_non_xml_metric = bool(
    net_cl_added_literals
    or cl_edited_histogram_xml
    or cl_new_java.metric_calls > cl_old_java.metric_calls
  )
  need_xml_for_buttons = bool(
    new_button_signals
    and not has_non_xml_metric
    and actions_xml_file is not None
  )

  expanded_actions = None
  if filtered_local_literals or need_xml_for_buttons:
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

  # 1. New Java User Action literals missing from actions.xml.
  matched_local_literals: set[str] = set()
  if filtered_local_literals and expanded_actions is not None:
    missing_items = []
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

  added_expanded_actions: list[str] = []
  old_xml_error = None
  if (
    actions_xml_file is not None
    and expanded_actions is not None
    and (need_xml_for_buttons or matched_local_literals)
  ):
    added_expanded_actions, old_xml_error = _LoadAddedExpandedActions(
      input_api, actions_xml_file, expanded_actions
    )

  # 2. New button or surface enum entry added without a click metric.
  if new_button_signals and not (
    has_non_xml_metric or added_expanded_actions or old_xml_error is not None
  ):
    results.append(
      output_api.PresubmitNotifyResult(
        'New button or surface entry added without a click metric.'
        ' Consider adding a User Action (for ordered funnels: entry,'
        ' success, dismiss/opt-out) or an enum histogram (for raw counts):',
        items=new_button_signals,
      )
    )

  if old_xml_error is not None:
    results.append(
      output_api.PresubmitNotifyResult(
        'Skipped User Action and button metric checks: failed to read old'
        f' {ACTIONS_XML_PATH}: {old_xml_error}'
      )
    )
    return results

  # 3. Added actions.xml entries (including variants) matching a local added
  #    literal without a new UserActionTester assertion.
  if added_expanded_actions and matched_local_literals:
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


def _CollectNewButtonSignals(
  net_xml_buttons: Counter,
  local_added_xml_buttons: dict[str, Counter],
  net_click_keys: Counter,
  local_added_click_keys: dict[str, Counter],
  net_click_binding_delta: int,
  local_click_binding_deltas: dict[str, int],
  added_enum_entries: Sequence[str],
) -> list[str]:
  signals: list[str] = []
  for path in sorted(local_added_xml_buttons):
    for button_id in sorted(local_added_xml_buttons[path]):
      if net_xml_buttons[button_id] > 0:
        signals.append(f'{path}: layout button {button_id}')

  for path in sorted(local_added_click_keys):
    for key_name in sorted(local_added_click_keys[path]):
      if net_click_keys[key_name] > 0:
        signals.append(f'{path}: click property {key_name}')

  if net_click_binding_delta > 0:
    for path in sorted(local_click_binding_deltas):
      delta = local_click_binding_deltas[path]
      signals.append(f'{path}: click binding (+{delta})')

  signals.extend(sorted(added_enum_entries))
  return signals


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
