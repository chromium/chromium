#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import argparse
import unittest
from unittest import mock
import upload


class TestCheckPresubmitResults(unittest.TestCase):
  @mock.patch('sys.stdin.isatty', return_value=True)
  @mock.patch('builtins.input', return_value='y')
  def test_tty_prompt_yes_continues(self, mock_input, mock_isatty):
    results = {'warnings': [{'message': 'warn'}]}
    upload.check_presubmit_results(results, allow_warnings=False)
    mock_input.assert_called_once_with(
      'Are you sure you wish to continue? (y/N): '
    )

  @mock.patch('sys.stdin.isatty', return_value=True)
  @mock.patch('builtins.input', return_value='n')
  def test_tty_prompt_no_aborts(self, mock_input, mock_isatty):
    results = {'warnings': [{'message': 'warn'}]}
    with self.assertRaises(SystemExit):
      upload.check_presubmit_results(results, allow_warnings=False)

  @mock.patch('sys.stdin.isatty', return_value=False)
  def test_non_tty_aborts(self, mock_isatty):
    results = {'warnings': [{'message': 'warn'}]}
    with self.assertRaises(SystemExit):
      upload.check_presubmit_results(results, allow_warnings=False)


class TestHashtags(unittest.TestCase):
  def test_parse_description_hashtags(self):
    # Cases from `test_get_hash_tags()` in depot_tools' `git_cl_test.py`.
    cases = [
      ('', frozenset()),
      ('a', frozenset()),
      ('[a]', frozenset({'a'})),
      ('[aa]', frozenset({'aa'})),
      ('[a ]', frozenset({'a'})),
      ('[a- ]', frozenset({'a'})),
      ('[a- b]', frozenset({'a-b'})),
      ('[a--b]', frozenset({'a-b'})),
      ('[a', frozenset()),
      ('[a]x', frozenset({'a'})),
      ('[aa]x', frozenset({'aa'})),
      ('[a b]', frozenset({'a-b'})),
      ('[a  b]', frozenset({'a-b'})),
      ('[a__b]', frozenset({'a-b'})),
      ('[a] x', frozenset({'a'})),
      ('[a][b]', frozenset({'a', 'b'})),
      ('[a] [b]', frozenset({'a', 'b'})),
      ('[a][b]x', frozenset({'a', 'b'})),
      ('[a][b] x', frozenset({'a', 'b'})),
      ('[a]\n[b]', frozenset({'a'})),
      ('[a\nb]', frozenset()),
      ('[a][', frozenset({'a'})),
      ('Revert "[a] feature"', frozenset({'a'})),
      ('Reland "[a] feature"', frozenset({'a'})),
      ('Revert: [a] feature', frozenset({'a'})),
      ('Reland: [a] feature', frozenset({'a'})),
      ('Revert "Reland: [a] feature"', frozenset({'a'})),
      ('Foo: feature', frozenset({'foo'})),
      ('Foo Bar: feature', frozenset({'foo-bar'})),
      ('Change Foo::Bar', frozenset()),
      ('Foo: Change Foo::Bar', frozenset({'foo'})),
      ('Revert "Foo bar: feature"', frozenset({'foo-bar'})),
      ('Reland "Foo bar: feature"', frozenset({'foo-bar'})),
    ]
    for desc, expected in cases:
      with self.subTest(desc=desc):
        self.assertEqual(upload.parse_description_hashtags(desc), expected)

  def test_get_refspec_opts_adds_sorted_hashtags(self):
    args = argparse.Namespace(
      send_mail=False,
      enable_auto_submit=False,
      enable_owners_override=False,
      use_commit_queue=False,
      cq_dry_run=False,
      title='',
      reviewers=['a@chromium.org'],
    )
    self.assertEqual(
      upload.get_refspec_opts(args, frozenset({'b', 'a'})),
      ['r=a@chromium.org', 'hashtag=a', 'hashtag=b'],
    )


if __name__ == '__main__':
  unittest.main()
