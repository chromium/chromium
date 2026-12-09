#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Unit tests for flag_list.py."""

import contextlib
import io
import os
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

import flag_list

_KEEP_SORTED = "go/keep-sorted"

_SAMPLE_FLAG_LIST = (
  """\
public final class ProductionSupportedFlagList {
    public static final Flag[] sFlagList = {
        Flag.commandLine(
                AwSwitches.ZZZ_UNSORTED_TOP,
                "Unsorted entry kept above the sorted block."),
        /* """
  + _KEEP_SORTED
  + """ start block=yes case=no */
        Flag.baseFeature(
                GpuFeatures.ALPHA_FEATURE,
                "Alpha description."),
        Flag.baseFeature(NetFeatures.BRAVO),
        Flag.baseFeature(BaseFeatures.CHARLIE_FLAG, "Charlie description."),
        Flag.baseFeature("DeltaLiteral"),
        Flag.commandLine(
                AwSwitches.FOXTROT_SWITCH,
                "Foxtrot description."),
        Flag.baseFeature(
                "Hotel_with_underscores",
                "Hotel description."),
        // """
  + _KEEP_SORTED
  + """ end
    };
}
"""
)


class _FlagListTestBase(unittest.TestCase):
  """Shared temp-file and CLI harness for flag_list.py tests."""

  def setUp(self):
    super().setUp()
    self._temp_dir = tempfile.TemporaryDirectory()
    self.addCleanup(self._temp_dir.cleanup)
    self._flag_file = os.path.join(
      self._temp_dir.name, "ProductionSupportedFlagList.java"
    )

  def _write_flag_file(self, content: str):
    with open(self._flag_file, "w", encoding="utf-8", newline="") as f:
      f.write(content)

  def _read_flag_file(self) -> str:
    with open(self._flag_file, "r", encoding="utf-8") as f:
      return f.read()

  def _run_cli(
    self,
    args: list[str],
    initial_content: str = _SAMPLE_FLAG_LIST,
    run_side_effect=None,
  ):
    self._write_flag_file(initial_content)
    stdout = io.StringIO()
    stderr = io.StringIO()
    with contextlib.ExitStack() as stack:
      stack.enter_context(
        mock.patch.object(flag_list, "FLAG_LIST_FILE", self._flag_file)
      )
      stack.enter_context(
        mock.patch.object(sys, "argv", ["flag_list.py"] + args)
      )
      mock_run = stack.enter_context(
        mock.patch.object(
          flag_list.subprocess, "run", side_effect=run_side_effect
        )
      )
      stack.enter_context(contextlib.redirect_stdout(stdout))
      stack.enter_context(contextlib.redirect_stderr(stderr))
      flag_list.ParseArgsAndRun()
    return (
      self._read_flag_file(),
      stdout.getvalue(),
      stderr.getvalue(),
      mock_run,
    )

  def _assert_exits_without_modifying(
    self,
    args: list[str],
    expected_code: int,
    initial_content: str = _SAMPLE_FLAG_LIST,
  ):
    self._write_flag_file(initial_content)
    stdout = io.StringIO()
    stderr = io.StringIO()
    with contextlib.ExitStack() as stack:
      stack.enter_context(
        mock.patch.object(flag_list, "FLAG_LIST_FILE", self._flag_file)
      )
      stack.enter_context(
        mock.patch.object(sys, "argv", ["flag_list.py"] + args)
      )
      mock_run = stack.enter_context(
        mock.patch.object(flag_list.subprocess, "run")
      )
      stack.enter_context(contextlib.redirect_stdout(stdout))
      stack.enter_context(contextlib.redirect_stderr(stderr))
      with self.assertRaises(SystemExit) as cm:
        flag_list.ParseArgsAndRun()
    self.assertEqual(cm.exception.code, expected_code)
    self.assertEqual(self._read_flag_file(), initial_content)
    mock_run.assert_not_called()
    return stdout.getvalue(), stderr.getvalue()


class FlagListAddTest(_FlagListTestBase):
  """Tests for the `add` subcommand in flag_list.py."""

  # --- Valid arguments ---

  def test_add_feature_constant_before_command_line_entry(self):
    content, _, _, mock_run = self._run_cli(
      ["add", "AwFeatures.ECHO_FEATURE", "Echo description."]
    )

    self.assertIn(
      """\
        Flag.baseFeature("DeltaLiteral"),
        Flag.baseFeature(AwFeatures.ECHO_FEATURE, "Echo description."),
        Flag.commandLine(""",
      content,
    )
    mock_run.assert_called_once_with(
      ["git", "cl", "format", self._flag_file],
      cwd=flag_list.CHROMIUM_ROOT,
      check=True,
    )

  def test_add_feature_constant_after_command_line_entry(self):
    content, _, _, mock_run = self._run_cli(
      ["add", "AwFeatures.GOLF_FEATURE", "Golf description."]
    )

    self.assertIn(
      """\
                "Foxtrot description."),
        Flag.baseFeature(AwFeatures.GOLF_FEATURE, "Golf description."),
        Flag.baseFeature(
                "Hotel_with_underscores",""",
      content,
    )
    mock_run.assert_called_once_with(
      ["git", "cl", "format", self._flag_file],
      cwd=flag_list.CHROMIUM_ROOT,
      check=True,
    )

  def test_add_feature_string_literal_auto_quoted(self):
    content, _, _, _ = self._run_cli(["add", "EchoFeature", "Echo literal."])

    self.assertIn(
      """\
        Flag.baseFeature("DeltaLiteral"),
        Flag.baseFeature("EchoFeature", "Echo literal."),
        Flag.commandLine(""",
      content,
    )

  def test_add_feature_string_literal_with_underscores(self):
    content, _, _, _ = self._run_cli(
      ["add", "V8Flag_new_opt", "Auto-generated V8 flag."]
    )

    self.assertIn(
      f"""\
        Flag.baseFeature("V8Flag_new_opt", "Auto-generated V8 flag."),
        // {_KEEP_SORTED} end""",
      content,
    )

  def test_add_feature_pre_quoted_literal_not_double_quoted(self):
    content, _, _, _ = self._run_cli(["add", '"EchoFeature"', "Echo literal."])

    self.assertIn(
      '        Flag.baseFeature("EchoFeature", "Echo literal."),\n',
      content,
    )
    self.assertNotIn('""EchoFeature""', content)

  def test_add_feature_empty_description_uses_single_arg_overload(self):
    content, _, _, _ = self._run_cli(["add", "AwFeatures.ECHO_FLAG", ""])

    self.assertIn(
      """\
        Flag.baseFeature("DeltaLiteral"),
        Flag.baseFeature(AwFeatures.ECHO_FLAG),
        Flag.commandLine(""",
      content,
    )

  def test_add_escapes_special_chars_and_preserves_unicode_in_description(self):
    content, _, _, _ = self._run_cli(
      ["add", "AwFeatures.ECHO_FLAG", 'Quote "x", slash \\, line\n— end.']
    )

    self.assertIn(
      "        Flag.baseFeature(AwFeatures.ECHO_FLAG,"
      ' "Quote \\"x\\", slash \\\\, line\\n— end."),\n',
      content,
    )

  # --- Invalid arguments ---

  def test_missing_subcommand_exits(self):
    self._assert_exits_without_modifying([], expected_code=2)

  def test_add_missing_name_and_description_exits(self):
    self._assert_exits_without_modifying(["add"], expected_code=2)

  def test_add_missing_description_exits(self):
    self._assert_exits_without_modifying(
      ["add", "AwFeatures.ECHO_FLAG"], expected_code=2
    )

  def test_add_extra_positional_argument_exits(self):
    self._assert_exits_without_modifying(
      ["add", "AwFeatures.ECHO", "desc", "extra"], expected_code=2
    )

  def test_add_unknown_flag_exits(self):
    self._assert_exits_without_modifying(
      ["add", "AwFeatures.ECHO", "desc", "--bogus"], expected_code=2
    )

  # --- Edge cases ---

  def test_add_inserts_at_start_of_sorted_block_not_above_marker(self):
    content, _, _, _ = self._run_cli(
      ["add", "AwFeatures.AAA_FIRST", "First entry."]
    )

    self.assertIn(
      f"""\
        /* {_KEEP_SORTED} start block=yes case=no */
        Flag.baseFeature(AwFeatures.AAA_FIRST, "First entry."),
        Flag.baseFeature(
                GpuFeatures.ALPHA_FEATURE,""",
      content,
    )

  def test_add_inserts_at_end_of_sorted_block(self):
    content, _, _, _ = self._run_cli(
      ["add", "AwFeatures.ZZZ_LAST", "Last entry."]
    )

    self.assertIn(
      f"""\
                "Hotel description."),
        Flag.baseFeature(AwFeatures.ZZZ_LAST, "Last entry."),
        // {_KEEP_SORTED} end""",
      content,
    )

  def test_add_inserts_into_empty_sorted_block(self):
    empty_block = f"""\
public final class ProductionSupportedFlagList {{
    public static final Flag[] sFlagList = {{
        /* {_KEEP_SORTED} start block=yes case=no */
        // {_KEEP_SORTED} end
    }};
}}
"""
    content, _, _, _ = self._run_cli(
      ["add", "AwFeatures.ONLY_FLAG", "Only entry."],
      initial_content=empty_block,
    )

    self.assertEqual(
      content,
      f"""\
public final class ProductionSupportedFlagList {{
    public static final Flag[] sFlagList = {{
        /* {_KEEP_SORTED} start block=yes case=no */
        Flag.baseFeature(AwFeatures.ONLY_FLAG, "Only entry."),
        // {_KEEP_SORTED} end
    }};
}}
""",
    )

  def test_add_ignores_class_prefix_when_sorting(self):
    content, _, _, _ = self._run_cli(
      ["add", "ZebraFeatures.ALPHA_ZZZ", "After alpha, before bravo."]
    )

    self.assertIn(
      """\
                "Alpha description."),
        Flag.baseFeature(ZebraFeatures.ALPHA_ZZZ, "After alpha, before bravo."),
        Flag.baseFeature(NetFeatures.BRAVO),""",
      content,
    )

  def test_add_ignores_hyphens_underscores_and_case_when_sorting(self):
    # "alpha-z" normalizes to "alphaz", which sorts after "alphafeature"
    # (whereas ASCII '-' < 'f' would wrongly place it before ALPHA_FEATURE).
    content, _, _, _ = self._run_cli(["add", "alpha-z", "Hyphenated feature."])

    self.assertIn(
      """\
                "Alpha description."),
        Flag.baseFeature("alpha-z", "Hyphenated feature."),
        Flag.baseFeature(NetFeatures.BRAVO),""",
      content,
    )

  def test_add_ignores_underscores_when_sorting(self):
    # "HotelA" normalizes to "hotela", which sorts before "hotelwithunderscores"
    # (whereas ASCII '_' < 'a' would wrongly place it after
    # "Hotel_with_underscores").
    content, _, _, _ = self._run_cli(["add", "HotelA", "Before hotel_with."])

    self.assertIn(
      """\
                "Foxtrot description."),
        Flag.baseFeature("HotelA", "Before hotel_with."),
        Flag.baseFeature(
                "Hotel_with_underscores",""",
      content,
    )

  def test_add_sorts_against_single_arg_constant(self):
    # If trailing ')' in Flag.baseFeature(NetFeatures.BRAVO) were not stripped,
    # "bravo)" > "bravo" would wrongly insert AwFeatures.BRAVO before it.
    content, _, _, _ = self._run_cli(
      ["add", "AwFeatures.BRAVO", "Same identifier, different class."]
    )

    self.assertIn(
      """\
        Flag.baseFeature(NetFeatures.BRAVO),
        Flag.baseFeature(AwFeatures.BRAVO, "Same identifier, different class."),
        Flag.baseFeature(BaseFeatures.CHARLIE_FLAG, "Charlie description."),""",
      content,
    )

  def test_add_sorts_against_quoted_strings_with_escapes(self):
    escaped_list = f"""\
public final class ProductionSupportedFlagList {{
    public static final Flag[] sFlagList = {{
        /* {_KEEP_SORTED} start */
        Flag.baseFeature("Alpha\\"Quote", "desc"),
        Flag.baseFeature("Bravo\\\\", "desc"),
        // {_KEEP_SORTED} end
    }};
}}
"""
    content, _, _, _ = self._run_cli(
      ["add", "AlphaZebra", "Between escaped entries."],
      initial_content=escaped_list,
    )

    self.assertIn(
      """\
        Flag.baseFeature("Alpha\\"Quote", "desc"),
        Flag.baseFeature("AlphaZebra", "Between escaped entries."),
        Flag.baseFeature("Bravo\\\\", "desc"),""",
      content,
    )

  def test_add_duplicate_entry_exits_without_modifying(self):
    stdout, _ = self._assert_exits_without_modifying(
      ["add", "GpuFeatures.ALPHA_FEATURE", "Duplicate."],
      expected_code=2,
    )
    self.assertIn("already found", stdout)

  def test_add_empty_name_exits_without_modifying(self):
    self._assert_exits_without_modifying(
      ["add", "", "Empty name."], expected_code=2
    )

  def test_add_missing_keep_sorted_start_marker_exits(self):
    no_start = _SAMPLE_FLAG_LIST.replace(
      f"        /* {_KEEP_SORTED} start block=yes case=no */\n", ""
    )
    stdout, _ = self._assert_exits_without_modifying(
      ["add", "AwFeatures.ECHO_FLAG", "Echo."],
      expected_code=1,
      initial_content=no_start,
    )
    self.assertIn("Found keep sorted end block but no start block.", stdout)

  def test_add_missing_keep_sorted_end_marker_exits(self):
    no_end = _SAMPLE_FLAG_LIST.replace(f"        // {_KEEP_SORTED} end\n", "")
    stdout, _ = self._assert_exits_without_modifying(
      ["add", "AwFeatures.ECHO_FLAG", "Echo."],
      expected_code=1,
      initial_content=no_end,
    )
    self.assertIn("Unable to find keep sorted blocks", stdout)

  def test_add_missing_both_keep_sorted_markers_exits(self):
    no_markers = _SAMPLE_FLAG_LIST.replace(
      f"        /* {_KEEP_SORTED} start block=yes case=no */\n", ""
    ).replace(f"        // {_KEEP_SORTED} end\n", "")
    stdout, _ = self._assert_exits_without_modifying(
      ["add", "AwFeatures.ECHO_FLAG", "Echo."],
      expected_code=1,
      initial_content=no_markers,
    )
    self.assertIn("Unable to find keep sorted blocks", stdout)

  def test_add_reversed_keep_sorted_markers_exits(self):
    reversed_markers = f"""\
public final class ProductionSupportedFlagList {{
    public static final Flag[] sFlagList = {{
        // {_KEEP_SORTED} end
        /* {_KEEP_SORTED} start block=yes case=no */
    }};
}}
"""
    stdout, _ = self._assert_exits_without_modifying(
      ["add", "AwFeatures.ECHO_FLAG", "Echo."],
      expected_code=1,
      initial_content=reversed_markers,
    )
    self.assertIn("Found keep sorted end block but no start block.", stdout)

  def test_add_trailing_unclosed_keep_sorted_start_exits(self):
    trailing_start = _SAMPLE_FLAG_LIST.replace(
      f"        // {_KEEP_SORTED} end\n",
      f"""\
        // {_KEEP_SORTED} end
        /* {_KEEP_SORTED} start block=yes case=no */\n""",
    )
    stdout, _ = self._assert_exits_without_modifying(
      ["add", "AwFeatures.ECHO_FLAG", "Echo."],
      expected_code=1,
      initial_content=trailing_start,
    )
    self.assertIn("Unable to find keep sorted blocks", stdout)

  def test_add_propagates_format_command_failure(self):
    with self.assertRaises(subprocess.CalledProcessError):
      self._run_cli(
        ["add", "AwFeatures.ECHO_FLAG", "Echo."],
        run_side_effect=subprocess.CalledProcessError(1, ["git", "cl"]),
      )


class FlagListFindTest(_FlagListTestBase):
  """Tests for the `find` subcommand in flag_list.py."""

  def test_find_existing_entry(self):
    _, stdout, _, mock_run = self._run_cli(
      ["find", "GpuFeatures.ALPHA_FEATURE"]
    )
    self.assertIn("Found GpuFeatures.ALPHA_FEATURE", stdout)
    mock_run.assert_not_called()

  def test_find_missing_entry_exits(self):
    stdout, _ = self._assert_exits_without_modifying(
      ["find", "AwFeatures.NON_EXISTENT"], expected_code=2
    )
    self.assertIn("Could not find AwFeatures.NON_EXISTENT", stdout)


if __name__ == "__main__":
  unittest.main()
