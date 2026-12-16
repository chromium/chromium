# Copyright 2019 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

from __future__ import annotations

from collections.abc import Mapping, Sequence
import os
import tempfile
from typing import Any
import unittest

import split_variations_cmd

_ENABLE_FEATURES_SWITCH_NAME = 'enable-features'
_DISABLE_FEATURES_SWITCH_NAME = 'disable-features'
_FORCE_FIELD_TRIALS_SWITCH_NAME = 'force-fieldtrials'
_FORCE_FIELD_TRIAL_PARAMS_SWITCH_NAME = 'force-fieldtrial-params'
_VARIATIONS_OVERRIDE_COUNTRY_SWITCH_NAME = 'variations-override-country'


class SplitVariationsCmdUnittest(unittest.TestCase):
  def _CompareCommandLineSwitches(
    self, filename: str, cmd_list: Sequence[str]
  ) -> bool:
    """Compares two sets of command line switches.

    Args:
        filename: Name to a file that contains a set of commandline switches.
        cmd_list: A list of strings in the form of '--switch_name=switch_value'.

    Return True if they contain the same switches and each switch's values
    are the same.
    """
    assert os.path.isfile(filename)
    with open(filename, 'r') as f:
      data = f.read()
    switches = split_variations_cmd.ParseCommandLineSwitchesString(data)
    if len(switches) != len(cmd_list):
      return False
    for switch_name, switch_value in switches.items():
      switch_string = '--%s="%s"' % (switch_name, switch_value)
      if switch_string not in cmd_list:
        return False
    return True

  def _GetUnittestDataDir(self) -> str:
    return os.path.join(os.path.dirname(__file__), 'unittest_data')

  def _VerifySplits(
    self,
    switch_name: str,
    splits: Sequence[Mapping[str, Sequence[Any]]],
    ref_switch_data: Sequence[Any],
  ) -> None:
    """Verifies splitting commandline switches works correctly.

    Compare that when we combine switch data from all |splits| into one,
    it's exactly the same as the |ref_switch_data|. Also check the splits are
    almost evenly distributed, that is, their data size are almost the same.

    Args:
        switch_name: The name of the switch that is verified.
        splits: A list of {switch_name: [items]} dictionaries.
                Each list element represents one of the split switch sets.
                |items| is a list of items representing switch value.
        ref_switch_data: Sequence of items for |switch_name| before splitting.
    """
    data_lists = [
      split[switch_name] for split in splits if switch_name in split
    ]
    if len(data_lists) == 0:
      self.assertFalse(ref_switch_data)
      return
    max_size = max(len(data) for data in data_lists)
    min_size = min(len(data) for data in data_lists)
    if switch_name == _FORCE_FIELD_TRIALS_SWITCH_NAME:
      self.assertTrue(max_size - min_size <= 1)
    joined_switch_data: list[Any] = []
    for data in data_lists:
      joined_switch_data.extend(data)
    self.assertCountEqual(ref_switch_data, joined_switch_data)

  def testLoadFromFileAndSaveToStrings(self) -> None:
    # Verifies we load data from the file and save it to a list of strings,
    # the two data sets contain the same command line switches.
    data_file = os.path.join(self._GetUnittestDataDir(), 'variations_cmd.txt')
    assert os.path.isfile(data_file)
    data = split_variations_cmd.ParseVariationsCmdFromFile(data_file)
    cmd_list = split_variations_cmd.VariationsCmdToStrings(data)
    self.assertTrue(self._CompareCommandLineSwitches(data_file, cmd_list))

  def _testSplitVariationsCmdHelper(
    self, input_data: Mapping[str, Sequence[Any]]
  ) -> None:
    # Verifies we correctly and (almost) evenly split one set of command line
    # switches into two sets.
    splits = split_variations_cmd.SplitVariationsCmd(input_data)
    switches = [
      _ENABLE_FEATURES_SWITCH_NAME,
      _DISABLE_FEATURES_SWITCH_NAME,
      _FORCE_FIELD_TRIALS_SWITCH_NAME,
      _FORCE_FIELD_TRIAL_PARAMS_SWITCH_NAME,
    ]
    for switch in switches:
      self._VerifySplits(switch, splits, input_data.get(switch, []))
    # Verify both split variations are valid.
    for variations_cmd in splits:
      cmd_list = split_variations_cmd.VariationsCmdToStrings(variations_cmd)
      split_variations_cmd.ParseVariationsCmdFromString(' '.join(cmd_list))

  def testSplitVariationsCmd(self) -> None:
    input_file = os.path.join(self._GetUnittestDataDir(), 'variations_cmd.txt')
    assert os.path.isfile(input_file)
    data = split_variations_cmd.ParseVariationsCmdFromFile(input_file)
    self._testSplitVariationsCmdHelper(data)

  def testSplitVariationsCmdWithMissingEnableDisableFeatures(self) -> None:
    input_string = (
      '--force-fieldtrials="Tria1/Disabled/*Trial2/Enabled/" '
      '--force-fieldtrial-params="Trial2.Enabled:age/18/gender/male" '
      '--disable-features="FeatureA<FeatureA"'
    )
    data = split_variations_cmd.ParseVariationsCmdFromString(input_string)
    self._testSplitVariationsCmdHelper(data)

  def testSplitVariationsCmdWithMissingForceFieldTrialParams(self) -> None:
    input_string = (
      '--force-fieldtrials="*Trial2/Enabled/" '
      '--enable-features="FeatureA<FeatureA,FeatureB<FeatureB" '
      '--disable-features="FeatureC<FeatureC,FeatureD<FeatureD"'
    )
    data = split_variations_cmd.ParseVariationsCmdFromString(input_string)
    self._testSplitVariationsCmdHelper(data)

  def testSplitVariationsCmdNoFurtherSplit(self) -> None:
    input_string = (
      '--force-fieldtrials="*Trial2/Enabled/" '
      '--enable-features="FeatureA<FeatureA" '
      '--disable-features="FeatureC<FeatureC" '
      '--disable-field-trial-config'
    )
    splits = split_variations_cmd.SplitVariationsCmdFromString(input_string)
    self.assertEqual(1, len(splits))

  def testFieldTrialsEncodingParams(self) -> None:
    """Check that spaces in force-fieldtrial-params are duly decoded."""
    input_string = (
      '--force-fieldtrials="*ScaleTile MemoryLimit/Scale 120%/" '
      '--force-fieldtrial-params="ScaleTile+MemoryLimit.Scale+120%:x/100/y/Test"'
    )
    splits = split_variations_cmd.SplitVariationsCmdFromString(input_string)
    self.assertEqual(1, len(splits))

  def testSplitFeaturesGroupedByValue(self) -> None:
    """Check that features are grouped by values."""
    input_string = '--enable-features="FeatureA<Trial1,FeatureB<Trial1"'
    splits = split_variations_cmd.SplitVariationsCmdFromString(input_string)
    self.assertEqual(len(splits), 1)

  def testSplitVariationsCmdFeatureByTrials(self) -> None:
    """Check that features are assigned to corresponding trial groups"""
    input_string = (
      '--force-fieldtrials="Trial1/Disabled/*Trial2/Enabled/" '
      '--enable-features="FeatureA<Trial1,FeatureC<Trial1"'
    )
    splits = split_variations_cmd.SplitVariationsCmdFromString(input_string)
    self.assertEqual(len(splits), 2)
    for split_str in splits:
      data = split_variations_cmd.ParseVariationsCmdFromString(split_str)
      trials = [
        t.trial_name for t in data.get(_FORCE_FIELD_TRIALS_SWITCH_NAME, [])
      ]
      features = [f.key for f in data.get(_ENABLE_FEATURES_SWITCH_NAME, [])]
      if 'Trial1' in trials:
        self.assertIn('FeatureA', features)
        self.assertIn('FeatureC', features)

  def testVariationsOverrideCountryRoundTrip(self) -> None:
    input_string = (
      '--force-fieldtrials="Trial1/Enabled/" '
      '--enable-features="FeatureA<Trial1" '
      '--variations-override-country="us"'
    )
    data = split_variations_cmd.ParseVariationsCmdFromString(input_string)
    self.assertEqual(data[_VARIATIONS_OVERRIDE_COUNTRY_SWITCH_NAME], 'us')
    cmd_list = split_variations_cmd.VariationsCmdToStrings(data)
    self.assertIn('--variations-override-country="us"', cmd_list)
    reparsed = split_variations_cmd.ParseVariationsCmdFromString(
      ' '.join(cmd_list)
    )
    self.assertEqual(data, reparsed)

  def testSplitVariationsCmdPreservesVariationCountry(self) -> None:
    input_string = (
      '--force-fieldtrials="Trial1/Disabled/*Trial2/Enabled/" '
      '--enable-features="FeatureA<Trial1" '
      '--variations-override-country="us"'
    )
    splits = split_variations_cmd.SplitVariationsCmdFromString(input_string)
    self.assertEqual(len(splits), 2)
    for split_str in splits:
      data = split_variations_cmd.ParseVariationsCmdFromString(split_str)
      self.assertEqual(data[_VARIATIONS_OVERRIDE_COUNTRY_SWITCH_NAME], 'us')

  def testSplitVariationsCmdSingleTrialWithVariationCountryTerminates(
    self,
  ) -> None:
    input_string = (
      '--force-fieldtrials="*Trial1/Enabled/" '
      '--enable-features="FeatureA<Trial1" '
      '--variations-override-country="us" '
      '--disable-field-trial-config'
    )
    splits = split_variations_cmd.SplitVariationsCmdFromString(input_string)
    self.assertEqual(len(splits), 1)
    data = split_variations_cmd.ParseVariationsCmdFromString(splits[0])
    self.assertEqual(data[_VARIATIONS_OVERRIDE_COUNTRY_SWITCH_NAME], 'us')

  def testSplitVariationsCmdCountryOnlyTerminates(self) -> None:
    input_string = (
      '--variations-override-country="us" --disable-field-trial-config'
    )
    splits = split_variations_cmd.SplitVariationsCmdFromString(input_string)
    self.assertEqual(splits, ['--variations-override-country="us"'])

  def testVariationsCmdToStringsPartialAndUnquoted(self) -> None:
    input_string = '--force-fieldtrials="*Trial1/Group 1/"'
    data = split_variations_cmd.ParseVariationsCmdFromString(input_string)
    self.assertEqual(
      split_variations_cmd.VariationsCmdToStrings(data),
      ['--force-fieldtrials="*Trial1/Group 1/"'],
    )
    self.assertEqual(
      split_variations_cmd.VariationsCmdToStrings(data, quote=False),
      ['--force-fieldtrials=*Trial1/Group 1/'],
    )

  def testMultilineFileBetweenSwitchesAllowed(self) -> None:
    content = (
      '--force-fieldtrials="*Trial1/Enabled/"\n'
      '--enable-features="FeatureA<Trial1"\n'
      '--disable-field-trial-config\n'
    )
    with tempfile.TemporaryDirectory() as tmpdir:
      path = os.path.join(tmpdir, 'variations_cmd.txt')
      with open(path, 'w') as f:
        f.write(content)
      data = split_variations_cmd.ParseVariationsCmdFromFile(path)
    self.assertEqual(
      split_variations_cmd.VariationsCmdToStrings(data, quote=False),
      [
        '--force-fieldtrials=*Trial1/Enabled/',
        '--enable-features=FeatureA<Trial1',
      ],
    )

  def testLegitimateVariationsFormats(self) -> None:
    # Leading space (emitted by VariationsCommandLine::ToString), CRLF between
    # switches, missing trailing '/', empty param values, and literal single
    # quotes in param values (left unescaped by EscapeQueryParamValue).
    input_string = (
      ' --force-fieldtrials="*Trial1/Enabled/Trial2/Group2"\r\n'
      '--force-fieldtrial-params='
      '"Trial1.Enabled:types/Driver\'s+license/empty/,Trial2.Group2:k/"\r\n'
      '--enable-features=FeatureA<Trial1\r\n'
      '--disable-field-trial-config\r\n'
    )
    data = split_variations_cmd.ParseVariationsCmdFromString(input_string)
    self.assertEqual(
      split_variations_cmd.VariationsCmdToStrings(data, quote=False),
      [
        '--force-fieldtrials=*Trial1/Enabled/Trial2/Group2/',
        "--force-fieldtrial-params=Trial1.Enabled:types/Driver's+license"
        '/empty/,Trial2.Group2:k/',
        '--enable-features=FeatureA<Trial1',
      ],
    )
    splits = split_variations_cmd.SplitVariationsCmdFromString(input_string)
    self.assertEqual(len(splits), 2)
    for split_str in splits:
      split_variations_cmd.ParseVariationsCmdFromString(split_str)

    # Unquoted value containing a non-leading single quote is also accepted.
    unquoted = (
      '--force-fieldtrials=Trial1/Enabled/ '
      "--force-fieldtrial-params=Trial1.Enabled:types/Driver's+license"
    )
    self.assertEqual(
      split_variations_cmd.VariationsCmdToStrings(
        split_variations_cmd.ParseVariationsCmdFromString(unquoted),
        quote=False,
      ),
      [
        '--force-fieldtrials=Trial1/Enabled/',
        "--force-fieldtrial-params=Trial1.Enabled:types/Driver's+license",
      ],
    )

  def testEmptyAndDisableFieldTrialConfigOnly(self) -> None:
    for input_string in ['', ' \t\r\n ', '--disable-field-trial-config\n']:
      with self.subTest(input_string=input_string):
        data = split_variations_cmd.ParseVariationsCmdFromString(input_string)
        self.assertEqual(data, {})
        self.assertEqual(
          split_variations_cmd.VariationsCmdToStrings(data, quote=False), []
        )
        self.assertEqual(
          split_variations_cmd.SplitVariationsCmdFromString(input_string), []
        )

  def testRejectsUnexpectedSwitches(self) -> None:
    payloads = [
      '--gpu-launcher="sh -c id" --force-fieldtrials="Trial1/Enabled/"',
      '--renderer-cmd-prefix="evil" --force-fieldtrials="Trial1/Enabled/"',
      '--utility-cmd-prefix="evil"',
      '--browser-subprocess-path="/tmp/evil"',
      '--user-data-dir="/tmp/evil"',
      '--no-sandbox',
      '--disable-field-trial-config=1',
      '--disable-field-trial-config=',
    ]
    for payload in payloads:
      with self.subTest(payload=payload):
        with self.assertRaises(ValueError):
          split_variations_cmd.ParseCommandLineSwitchesString(payload)
        with self.assertRaises(ValueError):
          split_variations_cmd.ParseVariationsCmdFromString(payload)
    with self.assertRaisesRegex(ValueError, 'Unexpected switch'):
      split_variations_cmd.ParseCommandLineSwitchesString('--no-sandbox')

  def testRejectsMalformedTokensAndSmuggling(self) -> None:
    payloads = [
      '--force-fieldtrials="Trial1/Enabled/" -gpu-launcher=/tmp/evil',
      '--force-fieldtrials="Trial1/Enabled/" /gpu-launcher=/tmp/evil',
      '--force-fieldtrials="Trial1/Enabled/"-gpu-launcher=/tmp/evil',
      'http://evil.example --force-fieldtrials="Trial1/Enabled/"',
      '--force-fieldtrials="Trial1/Enabled/" http://evil.example',
      '--force-fieldtrials="Trial1/Enabled/" --force-fieldtrials="T2/G2/"',
      '--force-fieldtrials=',
      '--force-fieldtrials=""',
      "--force-fieldtrials='Trial1/Enabled/'",
      '--force-fieldtrials="unterminated',
      '--force-fieldtrials=Trial1/Enabled"',
      '--force-fieldtrials="Trial1/Enabled//"',
      '--force-fieldtrials="Trial1/Enabled///"',
      '--force-fieldtrials="*/Enabled/"',
      '--force-fieldtrial-params="Trial1.:k/v"',
      '--force-fieldtrial-params="Trial1.Group:/v"',
      '--enable-features="FeatureA,"',
      '--enable-features="FeatureA<"',
      '--force-fieldtrial-params="MissingTrial.Enabled:k/v" '
      '--force-fieldtrials="OtherTrial/Enabled/"',
    ]
    for payload in payloads:
      with self.subTest(payload=payload):
        with self.assertRaises(ValueError):
          split_variations_cmd.ParseVariationsCmdFromString(payload)

  def testRejectsControlCharsBackslashesAndBadWhitespace(self) -> None:
    payloads = [
      '--force-fieldtrials="Trial1/Enabled\x00/"',
      '--force-fieldtrials="Trial1/Enabled\n--gpu-launcher=evil/"',
      '--force-fieldtrials="Trial1/Enabled\r/"',
      '--force-fieldtrials="Trial1/Enabled\t/"',
      '--force-fieldtrials="Trial1/Enabled\x1b/"',
      '--force-fieldtrials="Trial1/Enabled\x7f/"',
      '--force-fieldtrials="Trial1/Enabled\u00a0/"',
      '--force-fieldtrials="Trial1/Enabled\u2028/"',
      '--force-fieldtrials="Trial1/Enabled\\/"',
      '--force-fieldtrial-params="Trial1.Enabled:k/v -evil"',
      '--enable-features="FeatureA -gpu-launcher=evil"',
      '--disable-features="FeatureA\t"',
      '--variations-override-country="us -gpu-launcher=evil"',
    ]
    for payload in payloads:
      with self.subTest(payload=payload):
        with self.assertRaises(ValueError):
          split_variations_cmd.ParseVariationsCmdFromString(payload)

  def testRejectsEmbeddedNewlineInFile(self) -> None:
    content = '--force-fieldtrials="Trial1/Enabled\n--gpu-launcher=evil/"'
    with tempfile.TemporaryDirectory() as tmpdir:
      path = os.path.join(tmpdir, 'variations_cmd.txt')
      with open(path, 'w') as f:
        f.write(content)
      with self.assertRaises(ValueError):
        split_variations_cmd.ParseVariationsCmdFromFile(path)
      with self.assertRaises(ValueError):
        split_variations_cmd.SplitVariationsCmdFromFile(path, tmpdir)


if __name__ == '__main__':
  unittest.main()
