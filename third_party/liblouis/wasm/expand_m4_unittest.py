#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Tests for expand_m4.py.

The expected outputs were produced with GNU m4 1.4.19: `m4 -G`.
"""

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import expand_m4  # pylint: disable=wrong-import-position

_CASES = {
    'plain_text': (
        'lowercase a 1\ninclude spaces.uti\nindex len eval\n',
        'lowercase a 1\ninclude spaces.uti\nindex len eval\n',
    ),
    'comment_not_expanded': (
        "define(`x',`X')dnl\n# x is not expanded here\nx\n",
        '# x is not expanded here\nX\n',
    ),
    'dnl': (
        'a dnl this is dropped\nb\n',
        'a b\n',
    ),
    'macro_args': (
        "define(`_pair',`\nlowercase $2 $3\nuppercase $1 $3f')dnl\n"
        '_pair(A,a,1)\n_pair( B , b,12)\n',
        '\nlowercase a 1\nuppercase A 1f\n\nlowercase b 12\nuppercase B  12f\n',
    ),
    'nested_macro': (
        "define(`_super',`math $1 346-$2$3')dnl\n"
        "define(`_num',`_super($1, 3456-$2, 9a)')dnl\n"
        '_num(\\x00B9,1)\n',
        'math \\x00B9 346-3456-19a\n',
    ),
    'single_digit_parameter': (
        "define(`f',`[$19|$3]')dnl\nf(a,b)\n",
        '[a9|]\n',
    ),
    'changequote': (
        "changequote(`{{{', `}}}')dnl\ndefine({{{q}}},{{{Q}}})dnl\n"
        "q `quoted' {{{q}}} q\n",
        "Q `quoted' q Q\n",
    ),
    'parens_in_args': (
        "define(`f',`<$1>')dnl\nf((a,b))\n",
        '<(a,b)>\n',
    ),
    'macro_without_args': (
        "define(`f',`<$1>')dnl\nf f()\n",
        '<> <>\n',
    ),
}

# Input that m4 rejects, or expands with features that expand_m4 does not
# implement. Either way, expand_m4 must not produce output for it.
_UNSUPPORTED = {
    'builtin_without_args': 'divnum\n',
    'builtin_with_args': 'ifelse(a,b,c,d)\n',
    'unterminated_comment': '# no newline',
    'unterminated_string': '`open\n',
    'unterminated_args': "define(`f',`$1')f(a\n",
    'argument_count': "define(`f',`$#')f(a)\n",
    'changequote_without_args': 'changequote\n',
    'redefined_builtin': "define(`dnl',`x')\n",
}


class ExpandM4Test(unittest.TestCase):

  def test_matches_m4(self):
    for name, (text, expected) in _CASES.items():
      with self.subTest(name):
        self.assertEqual(expand_m4.expand(text), expected)

  def test_unsupported(self):
    for name, text in _UNSUPPORTED.items():
      with self.subTest(name):
        with self.assertRaises(expand_m4.M4Error):
          expand_m4.expand(text)

  def test_bytes_round_trip(self):
    # Non-ASCII table content passes through unchanged.
    data = "define(`_l',`lowercase $1 $2')dnl\n_l(é,123)\n".encode()
    self.assertEqual(expand_m4.expand_bytes(data),
                     'lowercase é 123\n'.encode())


if __name__ == '__main__':
  unittest.main()
