#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import json
import os
import shutil
import tempfile
import unittest
from unittest import mock

import optimize_js


class OptimizeJsTest(unittest.TestCase):
  def setUp(self):
    self._temp_dir = tempfile.mkdtemp()
    self.addCleanup(shutil.rmtree, self._temp_dir)
    patcher = mock.patch.object(optimize_js, '_SRC_PATH', self._temp_dir)
    patcher.start()
    self.addCleanup(patcher.stop)

  def _write_tsconfig(self, rel_path, contents):
    full_path = os.path.normpath(os.path.join(self._temp_dir, rel_path))
    os.makedirs(os.path.dirname(full_path), exist_ok=True)
    with open(full_path, 'w', encoding='utf-8') as f:
      json.dump(contents, f)
    return full_path

  def _expected_path(self, rel_path):
    return os.path.normpath(os.path.join(self._temp_dir, rel_path))

  def test_legacy_compile_ts_layout(self):
    # Legacy compile_ts uses the repository root as rootDir and writes outputs
    # under outDir/src_rel_path.
    tsconfig = self._write_tsconfig(
      'out/gen/ios/foo/tsconfig.json',
      {
        'compilerOptions': {
          'rootDir': '../../../..',
          'outDir': 'tsc',
        },
        'files': ['../../../../ios/foo/bar.ts'],
      },
    )

    mappings = optimize_js.path_mappings_from_tsconfig(tsconfig)
    self.assertEqual(
      mappings,
      {
        'ios/foo/bar.js': self._expected_path(
          'out/gen/ios/foo/tsc/ios/foo/bar.js'
        ),
      },
    )

  def test_standard_ts_library_root_dir_layout(self):
    # Standard ts_library uses root_dir = "." so compiled outputs live under
    # outDir/<rel_from_rootDir>, even without self entries in `paths`.
    tsconfig = self._write_tsconfig(
      'out/gen/components/pkg/tsconfig.json',
      {
        'compilerOptions': {
          'rootDir': '../../../../components/pkg',
          'outDir': 'tsc',
        },
        'files': ['../../../../components/pkg/resources/mod.ts'],
      },
    )

    mappings = optimize_js.path_mappings_from_tsconfig(tsconfig)
    self.assertEqual(
      mappings,
      {
        'components/pkg/resources/mod.js': self._expected_path(
          'out/gen/components/pkg/tsc/resources/mod.js'
        ),
      },
    )

  def test_skips_declaration_files(self):
    tsconfig = self._write_tsconfig(
      'out/gen/pkg/tsconfig.json',
      {
        'compilerOptions': {
          'rootDir': '../../../pkg',
          'outDir': 'tsc',
        },
        'files': [
          '../../../pkg/main.ts',
          '../../../pkg/main.d.ts',
          '../../../tools/typescript/definitions/shared.d.ts',
        ],
      },
    )

    mappings = optimize_js.path_mappings_from_tsconfig(tsconfig)
    self.assertEqual(
      mappings,
      {
        'pkg/main.js': self._expected_path('out/gen/pkg/tsc/main.js'),
      },
    )

  def test_references_precedence_diamond_and_cycle_handling(self):
    self._write_tsconfig(
      'out/gen/leaf/tsconfig.json',
      {
        'compilerOptions': {
          'rootDir': '../../..',
          'outDir': 'tsc',
        },
        'files': [
          '../../../leaf/a.ts',
          '../../../shared/x.ts',
        ],
      },
    )
    self._write_tsconfig(
      'out/gen/branch/tsconfig.json',
      {
        'compilerOptions': {
          'rootDir': '../../../branch',
          'outDir': 'tsc',
        },
        'files': ['../../../branch/b.ts'],
        'references': [{'path': '../leaf/tsconfig.json'}],
      },
    )
    root = self._write_tsconfig(
      'out/gen/root/tsconfig.json',
      {
        'compilerOptions': {
          'rootDir': '../../../shared',
          'outDir': 'tsc',
        },
        'files': ['../../../shared/x.ts'],
        'references': [
          {'path': '../branch/tsconfig.json'},
          {'path': '../leaf/tsconfig.json'},
          # Self/cycle reference should terminate safely.
          {'path': 'tsconfig.json'},
        ],
      },
    )

    with mock.patch(
      'optimize_js.path_mappings_from_tsconfig',
      wraps=optimize_js.path_mappings_from_tsconfig,
    ) as spy:
      mappings = optimize_js.path_mappings_from_tsconfig(root)

    # root, branch, leaf, repeated leaf (diamond), repeated root (cycle) = 5
    # calls, with each unique tsconfig parsed once.
    self.assertEqual(spy.call_count, 5)
    self.assertEqual(
      mappings,
      {
        'leaf/a.js': self._expected_path('out/gen/leaf/tsc/leaf/a.js'),
        'branch/b.js': self._expected_path('out/gen/branch/tsc/b.js'),
        'shared/x.js': self._expected_path('out/gen/root/tsc/x.js'),
      },
    )

  def test_optimize_js_shares_visited_across_dep_tsconfigs(self):
    dep_a = self._write_tsconfig(
      'out/gen/dep_a/tsconfig.json',
      {
        'compilerOptions': {'rootDir': '../../../dep_a', 'outDir': 'tsc'},
        'files': ['../../../dep_a/a.ts'],
      },
    )
    dep_b = self._write_tsconfig(
      'out/gen/dep_b/tsconfig.json',
      {
        'compilerOptions': {'rootDir': '../../../dep_b', 'outDir': 'tsc'},
        'files': ['../../../dep_b/b.ts'],
        'references': [{'path': '../dep_a/tsconfig.json'}],
      },
    )

    def fake_run_node(cmd):
      if '--file' in cmd:
        out_path = cmd[cmd.index('--file') + 1]
        with open(out_path, 'w', encoding='utf-8') as f:
          f.write('// bundled\n')

    with (
      mock.patch.object(optimize_js.node, 'RunNode', side_effect=fake_run_node),
      mock.patch.object(
        optimize_js,
        'create_rollup_config',
        wraps=optimize_js.create_rollup_config,
      ) as mock_rollup_config,
      mock.patch.object(
        optimize_js.json, 'load', wraps=json.load
      ) as mock_json_load,
    ):
      optimize_js.optimize_js(
        self._expected_path('out/gen/entry.js'),
        self._expected_path('out/gen/entry.out.js'),
        [dep_b, dep_a],
        skip_minification=True,
        output_name=None,
      )

    # dep_a is referenced by dep_b and also listed directly; shared visited
    # prevents re-reading dep_a's tsconfig JSON.
    self.assertEqual(mock_json_load.call_count, 2)
    _, _, path_mappings = mock_rollup_config.call_args[0]
    self.assertEqual(
      path_mappings,
      {
        'dep_a/a.js': self._expected_path('out/gen/dep_a/tsc/a.js'),
        'dep_b/b.js': self._expected_path('out/gen/dep_b/tsc/b.js'),
      },
    )


if __name__ == '__main__':
  unittest.main()
