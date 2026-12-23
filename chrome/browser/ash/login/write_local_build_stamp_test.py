#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Tests for write_local_build_stamp.py."""

import json
import os
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import write_local_build_stamp


class WriteLocalBuildStampTest(unittest.TestCase):
  def setUp(self):
    self._temp_dir = tempfile.TemporaryDirectory()
    self.addCleanup(self._temp_dir.cleanup)
    self._source_dir = os.path.join(self._temp_dir.name, 'src')
    os.mkdir(self._source_dir)
    self._header = os.path.join(self._temp_dir.name, 'stamp.h')

    # Keep git from finding a checkout above the temporary directory.
    env = mock.patch.dict(
      os.environ, {'GIT_CEILING_DIRECTORIES': self._temp_dir.name}
    )
    env.start()
    self.addCleanup(env.stop)

    hostname = mock.patch('socket.gethostname', return_value='my-host.corp')
    self._gethostname = hostname.start()
    self.addCleanup(hostname.stop)

  def _Git(self, *args):
    subprocess.check_call(
      [
        'git',
        '-C',
        self._source_dir,
        '-c',
        'user.name=Test',
        '-c',
        'user.email=test@example.com',
        '-c',
        'commit.gpgsign=false',
        *args,
      ],
      stdout=subprocess.DEVNULL,
      stderr=subprocess.DEVNULL,
    )

  def _CreateCheckout(self, branch):
    self._Git('init', '--quiet')
    self._Git('checkout', '--quiet', '-b', branch)
    self._Git('commit', '--quiet', '--allow-empty', '-m', 'A commit')

  def _WriteHeader(self):
    """Runs the script and returns the header it wrote."""
    argv = [
      'write_local_build_stamp.py',
      '--source-dir',
      self._source_dir,
      '--output',
      self._header,
    ]
    with mock.patch.object(sys, 'argv', argv):
      self.assertEqual(0, write_local_build_stamp.main())
    with open(self._header, encoding='utf-8') as f:
      return f.read()

  def _WriteSource(self):
    """Runs the script and returns the value of kLocalBuildStampSource."""
    return self._ParseSource(self._WriteHeader())

  def _ParseSource(self, header):
    """Returns the value of kLocalBuildStampSource in `header`."""
    declaration = 'inline constexpr char kLocalBuildStampSource[] =\n'
    self.assertEqual(1, header.count(declaration))
    literal = header.split(declaration)[1].split('\n')[0].strip()
    self.assertTrue(literal.endswith(';'), literal)
    return json.loads(literal[:-1])

  def testHeader(self):
    self._CreateCheckout('my-branch')
    lines = self._WriteHeader().splitlines()
    guard = 'CHROME_BROWSER_ASH_LOGIN_LOCAL_BUILD_STAMP_GENERATED_H_'
    self.assertIn(f'#ifndef {guard}', lines)
    self.assertIn(f'#define {guard}', lines)
    self.assertIn('namespace ash {', lines)
    self.assertIn('}  // namespace ash', lines)
    self.assertEqual(f'#endif  // {guard}', lines[-1])

  def testCommitAndBranch(self):
    self._CreateCheckout('my-branch')
    self.assertRegex(
      self._WriteSource(), r'^my-host \| [0-9a-f]{12} \(my-branch\)$'
    )

  def testDetachedHead(self):
    self._CreateCheckout('my-branch')
    self._Git('checkout', '--quiet', '--detach')
    self.assertRegex(
      self._WriteSource(), r'^my-host \| [0-9a-f]{12} \(detached\)$'
    )

  def testNoGitCheckout(self):
    self.assertEqual('my-host | unknown commit', self._WriteSource())

  def testNoGitBinary(self):
    self._CreateCheckout('my-branch')
    with mock.patch(
      'subprocess.check_output', side_effect=FileNotFoundError('git')
    ):
      self.assertEqual('my-host | unknown commit', self._WriteSource())

  def testSourceIsAValidStringLiteral(self):
    self._CreateCheckout('my-branch')
    self._gethostname.return_value = 'my"host\\'
    header = self._WriteHeader()
    # The quote and the backslash are escaped in the header.
    self.assertIn(r'"my\"host\\ | ', header)
    self.assertTrue(self._ParseSource(header).startswith('my"host\\ | '))

  def testHeaderIsOnlyWrittenWhenItChanges(self):
    self._CreateCheckout('my-branch')
    self._WriteHeader()
    # Give the header an old modification time to see whether it is rewritten.
    os.utime(self._header, (1000, 1000))

    self._WriteHeader()
    self.assertEqual(1000, os.stat(self._header).st_mtime)

    self._Git('checkout', '--quiet', '-b', 'another-branch')
    self.assertIn('(another-branch)', self._WriteSource())
    self.assertNotEqual(1000, os.stat(self._header).st_mtime)


if __name__ == '__main__':
  unittest.main()
