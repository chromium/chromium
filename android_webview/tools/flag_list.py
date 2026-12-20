#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""CLI for interacting with ProductionSupportedFlagList.java."""

import argparse
import json
import os
import re
import subprocess
import sys

CHROMIUM_ROOT = os.path.abspath(
  os.path.join(os.path.dirname(__file__), os.pardir, os.pardir)
)
FLAG_LIST_FILE = os.path.join(
  CHROMIUM_ROOT,
  "android_webview",
  "java",
  "src",
  "org",
  "chromium",
  "android_webview",
  "common",
  "ProductionSupportedFlagList.java",
)
BASE_FEATURE = "Flag.baseFeature("
COMMAND_LINE = "Flag.commandLine("
KEEP_SORTED_START = "/* go/keep-sorted start"
KEEP_SORTED_END = "// go/keep-sorted end"
INDENT = "        "
CONSTANT_REGEX = r"[A-Z]\w*\.[A-Z0-9_]+"


def CreateFeatureEntry(feature_name: str, description: str = ""):
  return f"{INDENT}{BASE_FEATURE}{MaybeAddQuotesToName(feature_name)}" + (
    f", {json.dumps(description, ensure_ascii=False)}),\n"
    if description != ""
    else "),\n"
  )


def ReadFile():
  with open(FLAG_LIST_FILE, "r", encoding="utf-8") as f:
    lines = f.readlines()
  return lines


def WriteToFile(lines: list[str]):
  with open(FLAG_LIST_FILE, "w", encoding="utf-8") as f:
    f.writelines(lines)


def ExtractString(content, start):
  """
  Parses and returns a quoted ("") string from content starting at start. This
  method can handle escaped strings (\\\\\") and assumes that start points to
  the opening quote mark.
  """
  assert content[start] == "\""
  end = start + 1
  while end < len(content) and content[end] != "\"":
    if content[end] == "\\":
      # Skip over escaped characters.
      end += 2
    else:
      end += 1
  return content[start + 1 : end]


def ExtractNameFromConstant(content, start):
  """
  Returns the feature name from a feature constant. For example, given a feature
  constant of BaseFeatures.MY_FEATURE, this method would return MY_FEATURE. This
  method works identically for switches which share a similar format.
  """
  assert content[start] != "\""
  end = start + 1
  last_dot = -1
  while end < len(content) and content[end] != "," and content[end] != ")":
    if content[end] == ".":
      last_dot = end
    end += 1
  assert last_dot != -1
  return content[last_dot + 1 : end]


def ExtractNameFromEntry(
  stripped_line: str, prefix: str, lines: list[str], line_number: int
):
  """
  Given the first line of a flag list entry, this method extracts its name and
  returns it. The returned name is not sanitized for comparison.
  """
  if len(stripped_line) == len(prefix):
    # Name is on the next line
    next_line = lines[line_number + 1].strip()
    if next_line.startswith("\""):
      name = ExtractString(next_line, 0)
    elif "." in next_line:
      name = ExtractNameFromConstant(next_line, 0)
    else:
      # Name constant spans multiple lines.
      name = ExtractNameFromConstant(
        "".join(
          [lines[line_number + 1].strip(), lines[line_number + 2].strip()]
        ),
        0,
      )
  else:
    # Name is on the same line
    if stripped_line[len(prefix)] == "\"":
      name = ExtractString(stripped_line, len(prefix))
    else:
      name = ExtractNameFromConstant(stripped_line, len(prefix))
  return name


def Compare(
  stripped_line: str,
  prefix: str,
  lines: list[str],
  line_number: int,
  name_to_compare: str,
):
  name = SanitizeNameForComparison(
    ExtractNameFromEntry(stripped_line, prefix, lines, line_number)
  )
  name_to_compare = SanitizeNameForComparison(name_to_compare)
  if name == name_to_compare:
    return 0
  elif name > name_to_compare:
    return 1
  return -1


def ShouldInsertBeforeLine(
  stripped_line: str,
  prefix: str,
  lines: list[str],
  line_number: int,
  name_to_insert: str,
):
  return Compare(stripped_line, prefix, lines, line_number, name_to_insert) == 1


def InsertInSortedPlace(name_to_insert: str, description: str):
  """
  Iterates through the ProductionSupportedFlagList and adds the new entry in
  sorted alphabetical order to maintain the keep sorted block. This method also
  runs `git cl format` to ensure the new entry is formatted properly.
  """
  lines = ReadFile()
  output = []
  sorted_start_line = -1
  sorted_end_line = -1
  line_number = 0
  inserted = False
  new_entry = CreateFeatureEntry(name_to_insert, description)
  while line_number < len(lines):
    stripped_line = lines[line_number].strip()
    if stripped_line.startswith(KEEP_SORTED_START):
      sorted_start_line = line_number
    elif stripped_line == KEEP_SORTED_END:
      if sorted_start_line == -1:
        print("Found keep sorted end block but no start block.")
        sys.exit(1)
      sorted_end_line = line_number
      if not inserted:
        output.append(new_entry)
        inserted = True
    elif not inserted and sorted_start_line != -1 and sorted_end_line == -1:
      if (
        stripped_line.startswith(BASE_FEATURE)
        and ShouldInsertBeforeLine(
          stripped_line, BASE_FEATURE, lines, line_number, name_to_insert
        )
      ) or (
        stripped_line.startswith(COMMAND_LINE)
        and ShouldInsertBeforeLine(
          stripped_line, COMMAND_LINE, lines, line_number, name_to_insert
        )
      ):
        output.append(new_entry)
        inserted = True
    output.append(lines[line_number])
    line_number += 1
  if (
    sorted_start_line == -1
    or sorted_end_line == -1
    or sorted_start_line > sorted_end_line
  ):
    print(
      "Unable to find keep sorted blocks in ProductionSupportedFlagList.java."
    )
    sys.exit(1)
  WriteToFile(output)
  FormatAndSort()


def RunCommand(arguments: list[str]):
  subprocess.run(arguments, cwd=CHROMIUM_ROOT, check=True)


def SanitizeNameForComparison(name: str):
  if re.fullmatch(CONSTANT_REGEX, name):
    name = ExtractNameFromConstant(name, 0)
  return name.lower().replace("_", "").replace("-", "")


def MaybeAddQuotesToName(name: str):
  if not re.fullmatch(CONSTANT_REGEX, name):
    return json.dumps(name, ensure_ascii=False)
  return name


def FormatAndSort():
  # TODO(crbug.com/396014320): Run keep-sorted once it's available.
  RunCommand(["git", "cl", "format", FLAG_LIST_FILE])


def Find(name: str):
  """
  Iterates through all entries of the list (including those outside the keep
  sorted block) and compares 'name' with the name of the feature. Produces some
  false positives in the event that two feature classes have constants with the
  same name eg. ContentFeatures.FOO and AwFeatures.FOO but as a result, this
  method supports looking up by:
  - Full constant name including class (eg. AwFeatures.FOO_BAR)
  - Constant name without class (eg. FOO_BAR)
  - String value of constant provided it follows standard rules (eg. "FooBar")
  and these lookups are bi-directional so support looking up entries defined by
  constant and searched by string literal and vice versa.
  """
  matches = []
  lines = ReadFile()
  line_number = 0
  while line_number < len(lines):
    stripped_line = lines[line_number].strip()
    if (
      stripped_line.startswith(BASE_FEATURE)
      and Compare(stripped_line, BASE_FEATURE, lines, line_number, name) == 0
    ) or (
      stripped_line.startswith(COMMAND_LINE)
      and Compare(stripped_line, COMMAND_LINE, lines, line_number, name) == 0
    ):
      matches.append((name, line_number + 1))
    line_number += 1
  return matches


def ParseArgsAndRun():
  parser = argparse.ArgumentParser(
    prog="ProductionSupportedFlagList Util",
    description="CLI for interacting with the WebView flag list",
  )
  subparsers = parser.add_subparsers(dest="command", required=True)
  add_parser = subparsers.add_parser("add", help="add an item to the list")
  add_parser.add_argument(
    "name", help="name of the feature to add to the list."
  )
  add_parser.add_argument(
    "description", help="short description of what the feature does."
  )
  find_parser = subparsers.add_parser("find", help="find an item in the list")
  find_parser.add_argument(
    "name", help="name of the feature or switch to search for in the list."
  )
  args = parser.parse_args()
  # Remove any leading/trailing quotes if present.
  args.name = args.name.removeprefix("\"").removesuffix("\"")
  if not args.name:
    print("'name' argument must not be empty.")
    sys.exit(1)
  if args.command == "add":
    if len(Find(args.name)) > 0:
      print(f"Entry already found for {args.name}. Exiting.")
      sys.exit(2)
    InsertInSortedPlace(args.name, args.description)
  elif args.command == "find":
    matches = Find(args.name)
    if len(matches) == 0:
      print(f"Could not find {args.name} in the flags list.")
      sys.exit(2)
    for name, line_number in matches:
      print(f"Found {name} in the flags list at line {line_number}.")


if __name__ == '__main__':
  ParseArgsAndRun()
