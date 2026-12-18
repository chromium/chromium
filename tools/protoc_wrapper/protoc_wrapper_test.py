#!/usr/bin/env python
# Copyright 2020 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Tests for protoc_wrapper."""

from __future__ import print_function

import logging
import os
import sys
import tempfile
import unittest

if sys.version_info.major == 2:
  from StringIO import StringIO
  import mock
else:
  from io import StringIO
  from unittest import mock

import protoc_wrapper

_PROTOC = os.path.realpath('/foo/protoc')
_PROTOC_GEN_TS = os.path.realpath('/foo/protoc-gen-ts_proto')
_FOO_PROTO = os.path.join('.', 'foo.proto')


class ProtocWrapperTest(unittest.TestCase):
  @mock.patch('subprocess.call', return_value=0)
  def test_minimal_arguments(self, mock_call):
    protoc_wrapper.main(
      ['--proto-in-dir', './', '--protoc', '/foo/protoc', 'foo.proto']
    )
    mock_call.assert_called_once_with(
      [_PROTOC, '--proto_path', '.', _FOO_PROTO],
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
      [_PROTOC, '--proto_path', '.', _FOO_PROTO],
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
        _PROTOC,
        '--cpp_out',
        'annotate_headers,annotation_pragma_name=kythe_metadata,annotation_guard_name=KYTHE_IS_RUNNING:./bar',
        '--proto_path',
        '.',
        _FOO_PROTO,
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
        _PROTOC,
        '--cpp_out',
        'annotate_headers,annotation_pragma_name=kythe_metadata,annotation_guard_name=KYTHE_IS_RUNNING,foo=bar:./bar',
        '--proto_path',
        '.',
        _FOO_PROTO,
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
        _PROTOC,
        '--cpp_out',
        'annotate_headers,annotation_pragma_name=kythe_metadata,annotation_guard_name=KYTHE_IS_RUNNING,foo=bar:./bar',
        '--proto_path',
        '.',
        _FOO_PROTO,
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
        _PROTOC,
        '--cpp_out',
        'foo=bar:./bar',
        '--proto_path',
        '.',
        _FOO_PROTO,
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
        _PROTOC,
        '--ts_proto_out=./bar',
        '--ts_proto_opt=env=browser,esModuleInterop=true,importSuffix=.js',
        '--ts_proto_opt=useOptionals=all',
        f'--plugin=protoc-gen-ts_proto={_PROTOC_GEN_TS}',
        '--proto_path',
        '.',
        _FOO_PROTO,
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

  @mock.patch('sys.stderr', new_callable=StringIO)
  def test_lite_implicit_weak_rejects_negative_shards(self, mock_stderr):
    with self.assertRaises(SystemExit):
      protoc_wrapper.main(
        [
          '--proto-in-dir',
          './',
          '--protoc',
          '/foo/protoc',
          '--lite-implicit-weak-shards=-1',
          'foo.proto',
        ]
      )
    self.assertIn(
      '--lite-implicit-weak-shards must be >= 0', mock_stderr.getvalue()
    )

  @mock.patch('subprocess.call', return_value=0)
  def test_lite_implicit_weak_zero_shards_cleans_stale_out_dir(self, mock_call):
    with tempfile.TemporaryDirectory() as tmp:
      os.makedirs(os.path.join(tmp, 'foo.out'))
      with open(
        os.path.join(tmp, 'foo.out', '99.cc'),
        'w',
        encoding='utf-8',
        newline='',
      ) as f:
        f.write('int stale_body = 0;\n')
      shard_prefix = os.path.join(tmp, 'shards', 'tgt_weak_')
      protoc_wrapper.main(
        [
          '--proto-in-dir',
          './',
          '--protoc',
          '/foo/protoc',
          '--cc-out-dir',
          tmp,
          '--lite-implicit-weak-shards=0',
          f'--lite-implicit-weak-shard-prefix={shard_prefix}',
          'foo.proto',
        ]
      )
      mock_call.assert_called_once_with(
        [
          _PROTOC,
          '--cpp_out',
          f'lite_implicit_weak_fields:{tmp}',
          '--proto_path',
          '.',
          _FOO_PROTO,
        ],
        env=mock.ANY,
      )
      self.assertFalse(os.path.exists(os.path.join(tmp, 'foo.out')))
      self.assertFalse(os.path.exists(f'{shard_prefix}0.pb.cc'))

  @mock.patch('subprocess.call', return_value=0)
  def test_lite_implicit_weak_pads_empty_shard(self, mock_call):
    with tempfile.TemporaryDirectory() as tmp:
      shard_prefix = os.path.join(tmp, 'shards', 'tgt_weak_')
      protoc_wrapper.main(
        [
          '--proto-in-dir',
          './',
          '--protoc',
          '/foo/protoc',
          '--cc-out-dir',
          tmp,
          '--lite-implicit-weak-shards=1',
          f'--lite-implicit-weak-shard-prefix={shard_prefix}',
          'foo.proto',
        ]
      )
      mock_call.assert_called_once_with(
        [
          _PROTOC,
          '--cpp_out',
          f'lite_implicit_weak_fields:{tmp}',
          '--proto_path',
          '.',
          _FOO_PROTO,
        ],
        env=mock.ANY,
      )
      with open(f'{shard_prefix}0.pb.cc', encoding='utf-8') as f:
        self.assertEqual(f.read(), '// Empty implicit-weak shard.\n')

  def test_pack_implicit_weak_shards_numeric_order_and_padding(self):
    with tempfile.TemporaryDirectory() as tmp:
      # Use multi-digit shard indices to verify numeric (not lexical) ordering.
      for stem, indices in (('a', (0, 2, 10)), ('b', (0,))):
        os.makedirs(os.path.join(tmp, f'{stem}.out'))
        for idx in indices:
          with open(
            os.path.join(tmp, f'{stem}.out', f'{idx}.cc'),
            'w',
            encoding='utf-8',
            newline='',
          ) as f:
            f.write(f'int {stem}_msg_{idx} = {idx};\n')

      shard_prefix = os.path.join(tmp, 'out_shards', 'my_proto_weak_')
      protoc_wrapper._PackImplicitWeakShards(
        tmp,
        ['a.proto', 'b.proto'],
        num_shards=5,
        shard_prefix=shard_prefix,
        max_shards=5,
      )

      self.assertFalse(os.path.exists(os.path.join(tmp, 'a.out')))
      self.assertFalse(os.path.exists(os.path.join(tmp, 'b.out')))
      expected = [
        'int a_msg_0 = 0;\n',
        'int a_msg_2 = 2;\n',
        'int a_msg_10 = 10;\n',
        'int b_msg_0 = 0;\n',
        '// Empty implicit-weak shard.\n',
      ]
      for idx, want in enumerate(expected):
        with open(f'{shard_prefix}{idx}.pb.cc', encoding='utf-8') as f:
          self.assertEqual(f.read(), want)

  def test_pack_implicit_weak_shards_overflow_raises_and_cleans_up(self):
    with tempfile.TemporaryDirectory() as tmp:
      shard_prefix = os.path.join(tmp, 'out_shards', 'my_proto_weak_')
      for num_shards, max_shards, expected_limit in ((2, 2, 2), (2, 4, 4)):
        with self.subTest(num_shards=num_shards, max_shards=max_shards):
          os.makedirs(os.path.join(tmp, 'a.out'), exist_ok=True)
          for idx in range(5):
            with open(
              os.path.join(tmp, 'a.out', f'{idx}.cc'),
              'w',
              encoding='utf-8',
              newline='',
            ) as f:
              f.write(f'int a_msg_{idx} = {idx};\n')
          with self.assertRaisesRegex(
            RuntimeError,
            rf'(?s)Generated 5 implicit-weak message shards.*'
            rf'cc_lite_implicit_weak_field_shards={expected_limit}.*'
            rf'cc_lite_implicit_weak_field_shards = 10 \(minimum: 5\)',
          ):
            protoc_wrapper._PackImplicitWeakShards(
              tmp,
              ['a.proto'],
              num_shards=num_shards,
              shard_prefix=shard_prefix,
              max_shards=max_shards,
            )
          self.assertFalse(os.path.exists(os.path.join(tmp, 'a.out')))

  def test_pack_implicit_weak_shards_merges_when_capped(self):
    with tempfile.TemporaryDirectory() as tmp:
      os.makedirs(os.path.join(tmp, 'a.out'))
      entries = [
        'namespace foo {\n'
        'PROTOBUF_CONSTINIT __attribute__((weak)) const void* '
        'Bar_globals_ptr_ =\n'
        '    &::_pbi::implicit_weak_message_globals;\n'
        'static ::std::false_type _static_init2_;\n'
        '}  // namespace foo\n',
        'namespace foo {\n'
        'PROTOBUF_CONSTINIT __attribute__((weak)) const void* '
        'Bar_globals_ptr_ =\n'
        '    &::_pbi::implicit_weak_message_globals;\n'
        'static ::std::false_type _static_init2_;\n'
        '}  // namespace foo\n',
        'namespace foo {\n'
        'PROTOBUF_CONSTINIT __attribute__((weak)) const void* '
        'Baz_globals_ptr_ =\n'
        '    &::_pbi::implicit_weak_message_globals;\n'
        '}  // namespace foo\n',
        'namespace foo {\n'
        'PROTOBUF_CONSTINIT const void* Baz_globals_ptr_ = &Baz_globals_;\n'
        '}  // namespace foo\n',
      ]
      for idx, text in enumerate(entries):
        with open(
          os.path.join(tmp, 'a.out', f'{idx}.cc'),
          'w',
          encoding='utf-8',
          newline='',
        ) as f:
          f.write(text)

      shard_prefix = os.path.join(tmp, 'out_shards', 'my_proto_weak_')
      protoc_wrapper._PackImplicitWeakShards(
        tmp, ['a.proto'], num_shards=2, shard_prefix=shard_prefix, max_shards=5
      )

      with open(f'{shard_prefix}0.pb.cc', encoding='utf-8') as f:
        shard0 = f.read()
      self.assertEqual(shard0.count('__attribute__((weak))'), 1)
      self.assertIn('extern const void* Bar_globals_ptr_;', shard0)
      self.assertIn('#include "google/protobuf/port_undef.inc"', shard0)
      self.assertIn('_static_init2_0_', shard0)
      self.assertIn('_static_init2_1_', shard0)

      with open(f'{shard_prefix}1.pb.cc', encoding='utf-8') as f:
        shard1 = f.read()
      self.assertNotIn('__attribute__((weak))', shard1)
      self.assertIn('extern const void* Baz_globals_ptr_;', shard1)
      self.assertIn(
        'PROTOBUF_CONSTINIT const void* Baz_globals_ptr_ = &Baz_globals_;',
        shard1,
      )

  def test_deduplicate_weak_ptrs_respects_namespaces(self):
    content = (
      'namespace ns1 {\n'
      'PROTOBUF_CONSTINIT const void* Shared_globals_ptr_ = &Shared_globals_;\n'
      '}  // namespace ns1\n'
      'namespace ns1 {\n'
      'PROTOBUF_CONSTINIT __attribute__((weak)) const void* Shared_globals_ptr_'
      ' = &::_pbi::implicit_weak_message_globals;\n'
      '}  // namespace ns1\n'
      'namespace ns2 {\n'
      'PROTOBUF_CONSTINIT __attribute__((weak)) const void* Shared_globals_ptr_'
      ' =\n'
      '    &::_pbi::implicit_weak_message_globals;\n'
      '}  // namespace ns2\n'
    )
    result = protoc_wrapper._DeduplicateWeakPtrs(content)
    self.assertIn('extern const void* Shared_globals_ptr_;', result)
    # ns2's weak fallback must remain intact since ns1's strong def is in ns1.
    self.assertEqual(result.count('__attribute__((weak))'), 1)


if __name__ == '__main__':
  logging.basicConfig(
    level=logging.DEBUG if '-v' in sys.argv else logging.ERROR
  )
  unittest.main()
