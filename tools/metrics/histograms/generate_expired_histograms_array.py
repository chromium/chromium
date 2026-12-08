#!/usr/bin/env python3
# Copyright 2017 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import argparse
import collections.abc
import datetime
import hashlib
import os
import pathlib
import re
import xml.dom.minidom
import xml.etree.ElementTree as ET

import setup_modules  # pylint: disable=unused-import


import chromium_src.tools.metrics.histograms.extract_histograms as extract_histograms
import chromium_src.tools.metrics.histograms.histogram_paths as histogram_paths
import chromium_src.tools.metrics.histograms.merge_xml as merge_xml

# The number of weeks per milestone, used for calculating expiry dates.
_WEEKS_PER_MSTONE = 4

# Some extra "grace" time is given to expired histograms during which they
# will contintue to be collected and reported. The dashboard should ignore
# data from this period making the expiry noticeable and giving time for
# owners to re-enable them without any discontinuity of data. Releases are
# generally 4 weeks apart but sometimes longer so +2 weeks to be safe.

# _EXPIRE_GRACE_MSTONES is used for expiry dates in the milestone format.
_EXPIRE_GRACE_MSTONES = 3

# _EXPIRE_GRACE_WEEKS is used for expiry dates in the date format.
_EXPIRE_GRACE_WEEKS = _EXPIRE_GRACE_MSTONES * _WEEKS_PER_MSTONE + 2

_DATE_FILE_RE = re.compile(r'.*MAJOR_BRANCH_DATE=(.+).*')
_CURRENT_MILESTONE_RE = re.compile(r'MAJOR=([0-9]{2,3})\n')
_MILESTONE_EXPIRY_RE = re.compile(r'\AM([0-9]{2,3})')
# Restrict characters written into generated C++ // comments to prevent comment
# breakout (control characters/newlines), line splicing (backslashes/trigraphs),
# and C++ token injection. Expanded histogram names omit {...} placeholders and
# may contain spaces from variants (empty names are rejected separately below).
_VALID_HISTOGRAM_NAME_RE = re.compile(extract_histograms.VARIANT_NAME_RE)

_SCRIPT_NAME = 'generate_expired_histograms_array.py'
_HASH_DATATYPE = 'uint32_t'
_HEADER = """// Generated from {script_name}. Do not edit!

#ifndef {include_guard}
#define {include_guard}

#include <stdint.h>

namespace {namespace} {{

// Contains hashes of expired histograms.
const {hash_datatype} kExpiredHistogramsHashes[] = {{
{hashes}
}};

}}  // namespace {namespace}

#endif  // {include_guard}
"""

_DATE_FORMAT_ERROR = 'Unable to parse expiry {date} in histogram {name}.'


class Error(Exception):
  pass


def _GetExpiredHistograms(
  histograms: collections.abc.Mapping[str, extract_histograms.HistogramDict],
  base_date: datetime.date,
  current_milestone: int,
) -> list[str]:
  """Filters histograms to find expired ones if date format is used.

  Args:
    histograms: Histogram descriptions in the form {name: content}.
    base_date: A date to check expiry dates against.
    current_milestone: Milestone threshold below which histograms are expired.

  Returns:
    List of strings with names of expired histograms.

  Raises:
    Error if there is an expiry date that doesn't match expected format.
  """
  expired_histograms_names: list[str] = []
  for name, content in histograms.items():
    if 'expires_after' not in content:
      continue
    expiry_str = content['expires_after']
    if expiry_str == 'never':
      continue

    match = _MILESTONE_EXPIRY_RE.search(expiry_str)
    if match:
      # if there is match then expiry is in Chrome milsetone format.
      if int(match.group(1)) < current_milestone:
        expired_histograms_names.append(name)
    else:
      # if no match then we try the date format.
      try:
        expiry_date = datetime.datetime.strptime(
          expiry_str, extract_histograms.EXPIRY_DATE_PATTERN
        ).date()
      except ValueError:
        raise Error(_DATE_FORMAT_ERROR.format(date=expiry_str, name=name))
      if expiry_date < base_date:
        expired_histograms_names.append(name)
  return expired_histograms_names


def _FindMatch(content: str, regex: re.Pattern[str], group_num: int) -> str:
  match_result = regex.search(content)
  if not match_result:
    raise Error(
      'Unable to match {pattern} with provided content: {content}'.format(
        pattern=regex.pattern, content=content
      )
    )
  return match_result.group(group_num)


def _GetBaseDate(content: str, regex: re.Pattern[str]) -> datetime.date:
  """Fetches base date from |content| to compare expiry dates with.

  Args:
   content: A string with the base date.
   regex: A regular expression object that matches the base date.

  Returns:
   A base date as datetime.date object.

  Raises:
    Error if |content| doesn't match |regex| or the matched date has invalid
    format.
  """
  base_date_str = _FindMatch(content, regex, 1)
  try:
    base_date = datetime.datetime.strptime(
      base_date_str, extract_histograms.EXPIRY_DATE_PATTERN
    ).date()
    return base_date
  except ValueError:
    raise Error(
      'Unable to parse base date {date} from {content}.'.format(
        date=base_date_str, content=content
      )
    )


def _GetCurrentMilestone(content: str, regex: re.Pattern[str]) -> int:
  """Extracts current milestone from |content|.

  Args:
   content: A string with the version information.
   regex: A regular expression object that matches milestone.

  Returns:
   A milestone  as int.

  Raises:
    Error if |content| doesn't match |regex|.
  """
  return int(_FindMatch(content, regex, 1))


def _HashName(name: str) -> str:
  """Returns hash for the given histogram |name|."""
  # This corresponds to HashMetricNameAs32Bits() in C++
  return '0x' + hashlib.md5(name.encode()).hexdigest()[:8]


def _GetHashToNameMap(
  histograms_names: collections.abc.Iterable[str],
) -> dict[str, str]:
  """Returns dictionary {hash: histogram_name}."""
  hash_to_name_map: dict[str, str] = {}
  for name in histograms_names:
    hash_to_name_map[_HashName(name)] = name
  return hash_to_name_map


def _GenerateHeaderFileContent(
  header_filename: str,
  namespace: str,
  histograms_map: collections.abc.Mapping[str, str],
) -> str:
  """Generates header file content.

  Args:
    header_filename: A filename of the generated header file.
    namespace: A namespace to contain generated array.
    histograms_map: A mapping {hash: histogram_name}.

  Returns:
    String with the generated content.
  """
  include_guard = re.sub('[^A-Z]', '_', header_filename.upper()) + '_'
  # Some platforms don't allow creating empty arrays.
  entries = histograms_map or {'0x00000000': 'Dummy.Histogram'}
  hash_lines: list[str] = []
  for value in sorted(entries.keys()):
    name = entries[value]
    if not name or not _VALID_HISTOGRAM_NAME_RE.match(name):
      raise Error(
        f'Histogram name {name!r} contains characters not allowed in '
        'generated C++ comments.'
      )
    hash_lines.append('  {hash},  // {name}'.format(hash=value, name=name))
  hashes = '\n'.join(hash_lines)
  return _HEADER.format(
    script_name=_SCRIPT_NAME,
    include_guard=include_guard,
    namespace=namespace,
    hash_datatype=_HASH_DATATYPE,
    hashes=hashes,
  )


def _GenerateFileContent(
  descriptions: xml.dom.minidom.Node | ET.Element,
  branch_file_content: str,
  mstone_file_content: str,
  header_filename: str,
  namespace: str,
) -> str:
  """Generates header file containing array with hashes of expired histograms.

  Args:
    descriptions: Combined histogram descriptions.
    branch_file_content: Content of file with base date.
    mstone_file_content: Content of file with milestone information.
    header_filename: A filename of the generated header file.
    namespace: A namespace to contain generated array.

  Raises:
    Error if there is an error in input xml files.
  """
  histograms, had_errors = extract_histograms.ExtractHistogramsFromXmlET(
    descriptions
  )
  if had_errors:
    raise Error('Error parsing inputs.')
  base_date = _GetBaseDate(branch_file_content, _DATE_FILE_RE)
  base_date -= datetime.timedelta(weeks=_EXPIRE_GRACE_WEEKS)
  current_milestone = _GetCurrentMilestone(
    mstone_file_content, _CURRENT_MILESTONE_RE
  )
  current_milestone -= _EXPIRE_GRACE_MSTONES

  expired_histograms_names = _GetExpiredHistograms(
    histograms, base_date, current_milestone
  )
  expired_histograms_map = _GetHashToNameMap(expired_histograms_names)
  header_file_content = _GenerateHeaderFileContent(
    header_filename, namespace, expired_histograms_map
  )
  return header_file_content


def CheckUnsyncedHistograms(
  inputs: collections.abc.Iterable[str],
) -> tuple[set[str], set[str]]:
  """Checks whether --inputs matches |histogram_paths.HISTOGRAMS_XMLS|."""
  expected_set = set(
    histogram_paths.HISTOGRAMS_XMLS + histogram_paths.VARIANTS_XMLS
  )
  inputs_set = set(os.path.abspath(input) for input in inputs)
  for platform_xmls in histogram_paths.PLATFORM_HISTOGRAMS_XMLS:
    platform_set = set(platform_xmls)
    if not (inputs_set & platform_set):
      expected_set -= platform_set
  to_add = expected_set - inputs_set
  to_remove = inputs_set - expected_set
  return to_add, to_remove


def _GenerateFile(arguments: argparse.Namespace) -> None:
  """Generates header file containing array with hashes of expired histograms.

  Args:
    arguments: An object with the following attributes:
      arguments.inputs: A list of xml files with histogram descriptions.
      arguments.header_filename: A filename of the generated header file.
      arguments.namespace: A namespace to contain generated array.
      arguments.output_dir: A directory to put the generated file.
      arguments.major_branch_date_filepath: File path for base date.
      arguments.milestone_filepath: File path for milestone information.
      arguments.subset: If True, skip checking that inputs match the full set of
        histogram XML files.
  """
  if not arguments.subset:
    # Assert that |--inputs| is in sync with |histogram_paths.HISTOGRAMS_XMLS|
    # to ensure we have the most updated list of histogram descriptions.
    # Otherwise, inform the CL owner to update the --inputs.
    to_add, to_remove = CheckUnsyncedHistograms(arguments.inputs)
    assert len(to_add) == 0 and len(to_remove) == 0, (
      'The --inputs is not in sync with the most updated list of xmls. Please '
      'update the inputs in '
      'components/metrics/generate_expired_histograms_array.gni.\n'
      '  add: %s\n  remove: %s' % (', '.join(to_add), ', '.join(to_remove))
    )

  descriptions = merge_xml.MergeFiles(arguments.inputs)
  with open(arguments.major_branch_date_filepath, 'r') as date_file:
    branch_file_content = date_file.read()
  with open(arguments.milestone_filepath, 'r') as milestone_file:
    mstone_file_content = milestone_file.read()

  header_file_content = _GenerateFileContent(
    descriptions,
    branch_file_content,
    mstone_file_content,
    arguments.header_filename,
    arguments.namespace,
  )

  output_path = pathlib.Path(arguments.output_dir) / arguments.header_filename
  with open(output_path, 'w') as generated_file:
    generated_file.write(header_file_content)


def _ParseArguments() -> argparse.Namespace:
  """Defines and parses arguments from the command line."""
  arg_parser = argparse.ArgumentParser(
    description="Generate array of expired histograms' hashes."
  )
  arg_parser.add_argument(
    '--output_dir',
    '-o',
    required=True,
    help='Base directory to for generated files.',
  )
  arg_parser.add_argument(
    '--header_filename',
    '-H',
    required=True,
    help='File name of the generated header file.',
  )
  arg_parser.add_argument(
    '--namespace',
    '-n',
    default='',
    help='Namespace of the generated factory function (code will be in '
    'the global namespace if this is omitted).',
  )
  arg_parser.add_argument(
    '--major_branch_date_filepath',
    '-d',
    required=True,
    help='A path to the file with the base date.',
  )
  arg_parser.add_argument(
    '--milestone_filepath',
    '-m',
    required=True,
    help='A path to the file with the milestone information.',
  )
  arg_parser.add_argument(
    '--subset',
    action='store_true',
    help='Allow inputs to be a subset of all histogram and variant XML files.',
  )
  arg_parser.add_argument(
    'inputs', nargs='+', help='Paths to .xml files with histogram descriptions.'
  )
  return arg_parser.parse_args()


def main() -> None:
  arguments = _ParseArguments()
  _GenerateFile(arguments)


if __name__ == '__main__':
  main()
