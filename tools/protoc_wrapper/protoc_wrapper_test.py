#!/usr/bin/env python
# Copyright 2020 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Tests for protoc_wrapper."""

from __future__ import print_function

import logging
import os
import sys
import unittest

if sys.version_info.major == 2:
  from StringIO import StringIO
  import mock
else:
  from io import StringIO
  from unittest import mock

import protoc_wrapper


class ProtocWrapperTest(unittest.TestCase):
  @mock.patch('subprocess.call', return_value=0)
  def test_minimal_arguments(self, mock_call):
    protoc_wrapper.main(
      ['--proto-in-dir', './', '--protoc', '/foo/protoc', 'foo.proto']
    )
    mock_call.assert_called_once_with(
      ['/foo/protoc', '--proto_path', '.', './foo.proto'],
      env=mock.ANY,
    )

  @mock.patch('subprocess.call', return_value=0)
  def test_kythe_no_out(self, mock_call):
    protoc_wrapper.main(
      [
        '--proto-in-dir',
        './',
        '--enable-kythe-annotation',
        '--protoc',
        '/foo/protoc',
        'foo.proto',
      ]
    )
    mock_call.assert_called_once_with(
      ['/foo/protoc', '--proto_path', '.', './foo.proto'],
      env=mock.ANY,
    )

  @mock.patch('subprocess.call', return_value=0)
  def test_kythe_cpp_out_no_options(self, mock_call):
    protoc_wrapper.main(
      [
        '--proto-in-dir',
        './',
        '--enable-kythe-annotation',
        '--cc-out-dir',
        './bar',
        '--protoc',
        '/foo/protoc',
        'foo.proto',
      ]
    )
    mock_call.assert_called_once_with(
      [
        '/foo/protoc',
        '--cpp_out',
        'annotate_headers,annotation_pragma_name=kythe_metadata,annotation_guard_name=KYTHE_IS_RUNNING:./bar',
        '--proto_path',
        '.',
        './foo.proto',
      ],
      env=mock.ANY,
    )

  @mock.patch('subprocess.call', return_value=0)
  def test_kythe_cpp_out_with_options(self, mock_call):
    protoc_wrapper.main(
      [
        '--proto-in-dir',
        './',
        '--enable-kythe-annotation',
        '--cc-options',
        'foo=bar:',
        '--cc-out-dir',
        './bar',
        '--protoc',
        '/foo/protoc',
        'foo.proto',
      ]
    )
    mock_call.assert_called_once_with(
      [
        '/foo/protoc',
        '--cpp_out',
        'annotate_headers,annotation_pragma_name=kythe_metadata,annotation_guard_name=KYTHE_IS_RUNNING,foo=bar:./bar',
        '--proto_path',
        '.',
        './foo.proto',
      ],
      env=mock.ANY,
    )

  @mock.patch('subprocess.call', return_value=0)
  def test_kythe_cpp_out_with_options_no_colon(self, mock_call):
    protoc_wrapper.main(
      [
        '--proto-in-dir',
        './',
        '--enable-kythe-annotation',
        '--cc-options',
        'foo=bar',
        '--cc-out-dir',
        './bar',
        '--protoc',
        '/foo/protoc',
        'foo.proto',
      ]
    )
    mock_call.assert_called_once_with(
      [
        '/foo/protoc',
        '--cpp_out',
        'annotate_headers,annotation_pragma_name=kythe_metadata,annotation_guard_name=KYTHE_IS_RUNNING,foo=bar:./bar',
        '--proto_path',
        '.',
        './foo.proto',
      ],
      env=mock.ANY,
    )

  @mock.patch('subprocess.call', return_value=0)
  def test_cpp_out_with_options_no_colon(self, mock_call):
    protoc_wrapper.main(
      [
        '--proto-in-dir',
        './',
        '--cc-options',
        'foo=bar:',
        '--cc-out-dir',
        './bar',
        '--protoc',
        '/foo/protoc',
        'foo.proto',
      ]
    )
    mock_call.assert_called_once_with(
      [
        '/foo/protoc',
        '--cpp_out',
        'foo=bar:./bar',
        '--proto_path',
        '.',
        './foo.proto',
      ],
      env=mock.ANY,
    )

  @mock.patch('subprocess.call', return_value=0)
  def test_ts_out_with_options_no_colon(self, mock_call):
    protoc_wrapper.main(
      [
        '--proto-in-dir',
        './',
        '--ts-out-dir',
        './bar',
        '--protoc-gen-ts',
        '/foo/protoc-gen-ts_proto',
        '--protoc',
        '/foo/protoc',
        'foo.proto',
      ]
    )
    mock_call.assert_called_once_with(
      [
        '/foo/protoc',
        '--ts_proto_out=./bar',
        '--ts_proto_opt=env=browser,esModuleInterop=true,importSuffix=.js',
        '--ts_proto_opt=useOptionals=all',
        '--plugin=protoc-gen-ts_proto=/foo/protoc-gen-ts_proto',
        '--proto_path',
        '.',
        './foo.proto',
      ],
      env=mock.ANY,
    )

  @mock.patch('subprocess.call', return_value=0)
  def test_protoc_env_prepends_python_dir_to_path(self, mock_call):
    fake_python = os.path.join('/hermetic', 'bin', 'python3')
    expected_dir = os.path.dirname(os.path.abspath(fake_python))
    with (
      mock.patch.object(sys, 'executable', fake_python),
      mock.patch.dict(os.environ, {'PATH': '/usr/bin'}, clear=True),
    ):
      protoc_wrapper.main(
        ['--proto-in-dir', './', '--protoc', '/foo/protoc', 'foo.proto']
      )
    called_env = mock_call.call_args.kwargs['env']
    self.assertEqual(
      called_env['PATH'], os.pathsep.join([expected_dir, '/usr/bin'])
    )

  def test_build_protoc_env_handles_empty_path(self):
    fake_python = os.path.join('/hermetic', 'bin', 'python3')
    expected_dir = os.path.dirname(os.path.abspath(fake_python))
    with (
      mock.patch.object(sys, 'executable', fake_python),
      mock.patch.dict(os.environ, {}, clear=True),
    ):
      env = protoc_wrapper.BuildProtocEnv()
    self.assertEqual(env['PATH'], expected_dir)

  def test_build_protoc_env_does_not_duplicate_leading_python_dir(self):
    fake_python = os.path.join('/hermetic', 'bin', 'python3')
    expected_dir = os.path.dirname(os.path.abspath(fake_python))
    initial_path = os.pathsep.join([expected_dir, '/usr/bin'])
    with (
      mock.patch.object(sys, 'executable', fake_python),
      mock.patch.dict(os.environ, {'PATH': initial_path}, clear=True),
    ):
      env = protoc_wrapper.BuildProtocEnv()
    self.assertEqual(env['PATH'], initial_path)


if __name__ == '__main__':
  logging.basicConfig(
    level=logging.DEBUG if '-v' in sys.argv else logging.ERROR
  )
  unittest.main()
