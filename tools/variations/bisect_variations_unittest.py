# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

from __future__ import annotations

import os
import tempfile
import unittest
from unittest import mock

import bisect_variations


def _TokenizeAndroidCommandLine(buf: str) -> list[str]:
  """Port of Android CommandLine.tokenizeQuotedArguments."""
  args: list[str] = []
  arg: list[str] | None = None
  current_quote = '\0'
  for ch in buf:
    if (current_quote == '\0' and ch in ("'", '"')) or ch == current_quote:
      if arg is not None and len(arg) > 0 and arg[-1] == '\\':
        arg[-1] = ch
      else:
        current_quote = ch if current_quote == '\0' else '\0'
    elif current_quote == '\0' and ch.isspace():
      if arg is not None:
        args.append(''.join(arg))
        arg = None
    else:
      if arg is None:
        arg = []
      arg.append(ch)
  if current_quote != '\0':
    raise AssertionError(
      'Unterminated quoted string: %r' % (''.join(arg) if arg else '')
    )
  if arg is not None:
    args.append(''.join(arg))
  return args


class BisectVariationsUnittest(unittest.TestCase):
  def _WriteVariationsFile(self, content: str) -> str:
    tmpdir = tempfile.TemporaryDirectory()
    self.addCleanup(tmpdir.cleanup)
    path = os.path.join(tmpdir.name, 'variations_cmd.txt')
    with open(path, 'w') as f:
      f.write(content)
    return path

  def testLoadVariationsValidFile(self) -> None:
    content = (
      '--force-fieldtrials="*ScaleTile MemoryLimit/Scale 120%/" '
      '--force-fieldtrial-params="ScaleTile+MemoryLimit.Scale+120%:x/100" '
      '--enable-features="*FeatureA<ScaleTile MemoryLimit" '
      '--disable-features="FeatureB" '
      '--disable-field-trial-config\n'
    )
    path = self._WriteVariationsFile(content)
    switches = bisect_variations._LoadVariations(path)
    self.assertEqual(
      switches,
      [
        '--force-fieldtrials=*ScaleTile MemoryLimit/Scale 120%/',
        '--force-fieldtrial-params=ScaleTile+MemoryLimit.Scale+120%:x/100',
        '--enable-features=*FeatureA<ScaleTile MemoryLimit',
        '--disable-features=FeatureB',
      ],
    )

  def testLoadVariationsRejectsArbitrarySwitches(self) -> None:
    payloads = [
      '--gpu-launcher="sh -c id" --force-fieldtrials="Trial1/Enabled/"',
      '--force-fieldtrials="Trial1/Enabled\n--gpu-launcher=evil/"',
      '--force-fieldtrial-params="MissingTrial.Enabled:k/v" '
      '--force-fieldtrials="OtherTrial/Enabled/"',
    ]
    for payload in payloads:
      with self.subTest(payload=payload):
        path = self._WriteVariationsFile(payload)
        with self.assertRaises(ValueError):
          bisect_variations._LoadVariations(path)

  def testBuildBrowserArgsDesktop(self) -> None:
    args = bisect_variations._BuildBrowserArgs(
      user_data_dir='/tmp/user data',
      extra_browser_args=['--v=1'],
      variations_args=[
        '--force-fieldtrials=*ScaleTile MemoryLimit/Scale 120%/'
      ],
      is_apk=False,
    )
    self.assertEqual(
      args,
      [
        '--no-first-run',
        '--no-default-browser-check',
        '--user-data-dir=/tmp/user data',
        '--disable-field-trial-config',
        '--v=1',
        '--force-fieldtrials=*ScaleTile MemoryLimit/Scale 120%/',
      ],
    )

  def testBuildBrowserArgsAndroidQuotesSpacesAndSpecialChars(self) -> None:
    variations_args = [
      '--force-fieldtrials=*ScaleTile MemoryLimit/Scale 120%/',
      "--force-fieldtrials=Trial1/Group1' -gpu-launcher=evil/",
      "--force-fieldtrial-params=Trial1.Group1:types/Driver's+license/end/a'",
      '--enable-features=*FeatureA<ScaleTile MemoryLimit',
    ]
    extra_browser_args = [
      '--v=1',
      '--custom-flag="quoted value"',
      r'--custom-path=a\b',
    ]
    apk_args = bisect_variations._BuildBrowserArgs(
      user_data_dir='/tmp/bisect dir/profile',
      extra_browser_args=extra_browser_args,
      variations_args=variations_args,
      is_apk=True,
    )
    self.assertEqual(len(apk_args), 1)
    self.assertTrue(apk_args[0].startswith('--args='))
    # apk_operations.py writes '_ ' + args to /data/local/tmp/<flags_file>.
    flags_file_content = '_ ' + apk_args[0][len('--args=') :]
    parsed = _TokenizeAndroidCommandLine(flags_file_content)[1:]
    self.assertEqual(
      parsed,
      [
        '--no-first-run',
        '--no-default-browser-check',
        '--user-data-dir=/tmp/bisect dir/profile',
        '--disable-field-trial-config',
        '--v=1',
        '--custom-flag="quoted value"',
        r'--custom-path=a\b',
        '--force-fieldtrials=*ScaleTile MemoryLimit/Scale 120%/',
        "--force-fieldtrials=Trial1/Group1' -gpu-launcher=evil/",
        "--force-fieldtrial-params=Trial1.Group1:types/Driver's+license/end/a'",
        '--enable-features=*FeatureA<ScaleTile MemoryLimit',
      ],
    )

  def testBuildBrowserArgsAndroidRejectsUnsupportedArgs(self) -> None:
    for bad_arg in ['', '--foo=bar\n--evil', '--foo=bar\\', "--foo=bar\\'baz"]:
      with self.subTest(bad_arg=bad_arg):
        with self.assertRaises(ValueError):
          bisect_variations._BuildBrowserArgs(
            user_data_dir='/tmp/profile',
            extra_browser_args=[bad_arg],
            variations_args=[],
            is_apk=True,
          )

  @mock.patch.object(
    bisect_variations, '_RunVariations', return_value=(0, '', '')
  )
  def testBisectRejectsMaliciousFileBeforeLaunchingBrowser(
    self, mock_run: mock.MagicMock
  ) -> None:
    path = self._WriteVariationsFile(
      '--gpu-launcher="sh -c id" --force-fieldtrials="Trial1/Enabled/"'
    )
    with self.assertRaises(ValueError):
      bisect_variations.Bisect(
        browser_type='stable',
        url=None,
        browser_path='/usr/bin/google-chrome',
        extra_browser_args=[],
        variations_file=path,
        output_dir=os.path.dirname(path),
      )
    mock_run.assert_not_called()

  @mock.patch.object(
    bisect_variations, '_AskCanReproduce', side_effect=['n', 'y', 'n', 'y']
  )
  @mock.patch.object(
    bisect_variations, '_RunVariations', return_value=(0, '', '')
  )
  def testBisectMultiRoundLifecycle(
    self, mock_run: mock.MagicMock, unused_mock_ask: mock.MagicMock
  ) -> None:
    content = (
      ' --force-fieldtrials="*ScaleTile MemoryLimit/Scale 120%/'
      'Trial2/Enabled/" '
      '--force-fieldtrial-params='
      '"ScaleTile+MemoryLimit.Scale+120%:types/Driver\'s+license" '
      '--enable-features="*FeatureA<ScaleTile MemoryLimit" '
      '--disable-field-trial-config\n'
    )
    path = self._WriteVariationsFile(content)
    bisect_variations.Bisect(
      browser_type='stable',
      url=None,
      browser_path='/usr/bin/google-chrome',
      extra_browser_args=[],
      variations_file=path,
      output_dir=os.path.dirname(path),
    )
    # Baseline ([]), full file, split 1, split 2 (converged on Trial2).
    self.assertEqual(mock_run.call_count, 4)
    self.assertEqual(mock_run.call_args_list[0].kwargs['variations_args'], [])
    self.assertEqual(
      mock_run.call_args_list[2].kwargs['variations_args'],
      [
        '--force-fieldtrials=*ScaleTile MemoryLimit/Scale 120%/',
        '--force-fieldtrial-params='
        "ScaleTile+MemoryLimit.Scale+120%:types/Driver's+license",
        '--enable-features=*FeatureA<ScaleTile MemoryLimit',
      ],
    )
    self.assertEqual(
      mock_run.call_args_list[3].kwargs['variations_args'],
      ['--force-fieldtrials=Trial2/Enabled/'],
    )

  def testEnsureCommandLineLengthSplitsAndValidates(self) -> None:
    content = '--force-fieldtrials="Trial1/Enabled/Trial2/Enabled/"'
    path = self._WriteVariationsFile(content)
    output_dir = os.path.dirname(path)
    with mock.patch.object(bisect_variations, '_MAX_ARGS_LENGTH_WIN', 45):
      runs = bisect_variations._EnsureCommandLineLength(path, output_dir)
    self.assertEqual(len(runs), 2)
    self.assertEqual(
      [bisect_variations._LoadVariations(r) for r in runs],
      [
        ['--force-fieldtrials=Trial1/Enabled/'],
        ['--force-fieldtrials=Trial2/Enabled/'],
      ],
    )

    bad_path = self._WriteVariationsFile('--gpu-launcher="sh -c id"')
    with self.assertRaises(ValueError):
      bisect_variations._EnsureCommandLineLength(bad_path, output_dir)


if __name__ == '__main__':
  unittest.main()
