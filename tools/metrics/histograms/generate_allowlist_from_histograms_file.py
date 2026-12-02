#!/usr/bin/env python3
# Copyright 2023 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import argparse
import collections.abc
import pathlib
import re
import xml.etree.ElementTree as ET

import setup_modules  # pylint: disable=unused-import


import chromium_src.tools.metrics.histograms.extract_histograms as extract_histograms


_SCRIPT_NAME = 'generate_allowlist_from_histograms_file.py'
# Restrict characters written into generated C++ string literals to prevent
# string breakout (quotes, backslashes, control characters/newlines).
_VALID_VALUE_RE = re.compile(extract_histograms.VARIANT_NAME_RE)
_FILE = """// Generated from {script_name}. Do not edit!

#ifndef {include_guard}
#define {include_guard}

#include <algorithm>
#include <string_view>

namespace {namespace} {{

inline constexpr std::string_view k{allow_list_name}AllowList[] = {{
{values}
}};

constexpr bool IsValid{allow_list_name}(std::string_view s) {{
  return std::binary_search(
    std::cbegin(k{allow_list_name}AllowList),
    std::cend(k{allow_list_name}AllowList),
    s);
}}

}}  // namespace {namespace}

#endif  // {include_guard}
"""


class Error(Exception):
  pass


def _GenerateStaticFile(
  file_path: str,
  namespace: str,
  values: collections.abc.Iterable[str | int],
  allow_list_name: str,
) -> str:
  """Generates a header file with constexpr facilities to check for the
    existence of a variant or enum in a histograms.xml file.

  Args:
    file_path: A filename of the generated header file.
    namespace: A namespace to contain generated array.
    values: A collection of variant or enum values.
    allow_list_name: A name of the variant list for an allow list.
  Returns:
    String with the generated header file content.
  """
  sorted_values = sorted(values, key=str)
  include_guard = (
    file_path.replace('\\', '_').replace('/', '_').replace('.', '_').upper()
    + '_'
  )

  value_lines = []
  for value in sorted_values:
    value_str = str(value)
    if not _VALID_VALUE_RE.match(value_str):
      raise Error(
        f'Allowlist value {value_str!r} contains characters not allowed in '
        'generated C++ string literals.'
      )
    value_lines.append('  "{name}",'.format(name=value_str))
  values_string = '\n'.join(value_lines)
  return _FILE.format(
    script_name=_SCRIPT_NAME,
    include_guard=include_guard,
    namespace=namespace,
    values=values_string,
    allow_list_name=allow_list_name,
  )


def _GenerateValueList(
  histograms: ET.Element, tag: str, allow_list_name: str
) -> list[str] | list[int]:
  if tag == 'variant':
    variants, had_errors = extract_histograms.ExtractVariantsFromXmlTree(
      histograms
    )
    _CheckExtractedValues(variants, had_errors, allow_list_name)
    return [variant['name'] for variant in variants[allow_list_name]]

  if tag == 'enum':
    enums, had_errors = extract_histograms.ExtractEnumsFromXmlTree(histograms)
    _CheckExtractedValues(enums, had_errors, allow_list_name)
    return [b['key'] for b in enums[allow_list_name]['buckets']]

  raise Error("'tag' must be either 'variant' or 'enum'")


def _CheckExtractedValues(
  values: collections.abc.Container[str],
  had_errors: extract_histograms.ExtractionErrors,
  allow_list_name: str,
) -> None:
  if had_errors:
    raise Error('Error parsing inputs.')

  if allow_list_name not in values:
    raise Error('AllowListName is missing in variants list')


def _GenerateFile(arguments: argparse.Namespace) -> None:
  """Generates C++ header file containing values of a variant or enum from
  a .xml file.

  Args:
    arguments: An object with the following attributes:
      arguments.input: An xml file with histogram descriptions.
      arguments.file: A filename of the generated source file.
      arguments.tag: A XML tag, can be "enum" or "variant".
      arguments.namespace: A namespace to contain generated array.
      arguments.output_dir: A directory to put the generated file.
      arguments.allow_list_name: A name of the variant or enum list.
  """
  histograms = ET.parse(arguments.input).getroot()
  values = _GenerateValueList(
    histograms, arguments.tag, arguments.allow_list_name
  )

  static_check_header_file_content = _GenerateStaticFile(
    arguments.file, arguments.namespace, values, arguments.allow_list_name
  )
  output_path = pathlib.Path(arguments.output_dir) / arguments.file
  with open(output_path, 'w') as generated_file:
    generated_file.write(static_check_header_file_content)


def _ParseArguments() -> argparse.Namespace:
  """Defines and parses arguments from the command line."""
  arg_parser = argparse.ArgumentParser(
    description='Generate an array of allowlist from a histograms.xml file.'
  )
  arg_parser.add_argument(
    '--output_dir', required=True, help='Base directory to for generated files.'
  )
  arg_parser.add_argument(
    '--file', required=True, help='File name of the generated file.'
  )
  arg_parser.add_argument(
    '--allow_list_name',
    required=True,
    help='Name of the variant / enum list in the histograms.xml file.',
  )
  arg_parser.add_argument(
    '--namespace', required=True, help='Namespace of the allow list array.'
  )
  arg_parser.add_argument(
    '--tag', required=True, help="XML tag name of either 'enum' or 'variant'."
  )
  arg_parser.add_argument(
    '--input', help='Path to .xml file with histogram descriptions.'
  )
  return arg_parser.parse_args()


def main() -> None:
  arguments = _ParseArguments()
  _GenerateFile(arguments)


if __name__ == '__main__':
  main()
