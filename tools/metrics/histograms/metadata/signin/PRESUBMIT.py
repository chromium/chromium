# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Presubmit script for tools/metrics/histograms/metadata/signin."""

import re
import typing

PRESUBMIT_VERSION = '2.0.0'

_INVALID_TEAM_OWNER_RE = re.compile(
  r'<owner>\s*'
  r'(chrome-signin-(?:mobile-|desktop-)?team)'
  r'(?:@google\.com|(?:\+metrics)?@chromium\.org)'
  r'\s*</owner>',
  re.IGNORECASE,
)


def CheckSigninTeamOwnerMetricsSuffix(
  input_api: typing.Any, output_api: typing.Any
) -> list[typing.Any]:
  """Requires +metrics@google.com on sign-in team histogram <owner> entries."""
  errors: list[str] = []
  xml_files = input_api.AffectedFiles(
    include_deletes=False,
    file_filter=lambda f: f.LocalPath().endswith('.xml'),
  )
  for affected_file in xml_files:
    for line_num, line in enumerate(affected_file.NewContents(), start=1):
      for match in _INVALID_TEAM_OWNER_RE.finditer(line):
        team = match.group(1).lower()
        errors.append(
          f'{affected_file.LocalPath()}:{line_num}: '
          f'{match.group(0)} -> <owner>{team}+metrics@google.com</owner>'
        )

  if not errors:
    return []

  return [
    output_api.PresubmitError(
      'Sign-in team histogram <owner> entries must use the @google.com address '
      'with the +metrics suffix (chrome-signin-team+metrics@google.com, '
      'chrome-signin-mobile-team+metrics@google.com, or '
      'chrome-signin-desktop-team+metrics@google.com) so metrics notifications '
      'can be filtered separately from general team mail.',
      items=errors,
    )
  ]
