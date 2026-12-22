# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Presubmit script for chrome/browser/ui/android/dragdrop.

See http://dev.chromium.org/developers/how-tos/depottools/presubmit-scripts
for more details about the presubmit API built into depot_tools.
"""

PRESUBMIT_VERSION = '2.0.0'

# Drag payload classes, e.g. ChromeBookmarkItemDropData.java.
_DROP_DATA_FILES = [
  r'^chrome/browser/ui/android/dragdrop/java/src/.*/Chrome\w+DropData\.java$'
]

# A payload field (private final, non-static, m-prefixed) or a payload
# constructor.
_PAYLOAD_SHAPE_PATTERNS = [
  r'^\s*private\s+final\s+(?!static\b)[\w.<>\[\]@?, ]+\s+m[A-Z]\w*\s*;',
  r'^\s*(?:public|protected|private)?\s*Chrome\w+DropData\s*\(',
]


def CheckDropDataPayloadChanges(input_api, output_api):
  """Reminds authors to update drop handlers when a payload's shape changes.

  Drop handlers receive the whole data object (e.g.
  ChromeBookmarkFolderDropData), so adding a field doesn't break any handler at
  compile time. This check flags added/changed fields or constructors so the
  author confirms every handler that should use the new data does.
  """
  patterns = [input_api.re.compile(p) for p in _PAYLOAD_SHAPE_PATTERNS]

  def file_filter(affected_file):
    return input_api.FilterSourceFile(
      affected_file, files_to_check=_DROP_DATA_FILES
    )

  flagged = []
  for f in input_api.AffectedFiles(
    include_deletes=False, file_filter=file_filter
  ):
    for line_num, line in f.ChangedContents():
      if any(p.search(line) for p in patterns):
        flagged.append(f'{f.UnixLocalPath()}:{line_num}: {line.strip()}')

  if not flagged:
    return []

  return [
    output_api.PresubmitPromptWarning(
      'A drag payload\'s fields or constructor changed. Drop handlers '
      'receive the whole data object, so they still compile even if they '
      'ignore the new data. Please confirm:\n'
      '  1. toClipData() writes the new field and fromClipData() reads and '
      'validates it.\n'
      '  2. Round-trip tests (Chrome*DropDataUnitTest) cover the new field.\n'
      '  3. Every handler registered via ChromeDropHandlers.Builder '
      '(setBookmarkItemHandler / setBookmarkFolderHandler, ...) that '
      'should use the new field does. Find them with Code Search, e.g. '
      '"setBookmarkFolderHandler".\n'
      '  4. If the field must never be ignored (e.g. a profile check), '
      'enforce it in fromClipData() / ChromeClipDataDispatcher so invalid '
      'drops are rejected before any handler runs.',
      flagged,
    )
  ]
