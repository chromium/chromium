#!/usr/bin/env python3
# Copyright 2025 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import argparse
import json
import sys

import gn_helpers


def main():
  parser = argparse.ArgumentParser()
  parser.add_argument('cmd', choices=['desc'])
  parser.add_argument('--root', required=True)
  parser.add_argument('outdir')
  parser.add_argument('gn_target', choices=['//foo', '//*'])
  parser.add_argument('what', choices=['deps', 'metadata'])
  parser.add_argument('--as', dest='output_as', choices=['buildfile'])
  parser.add_argument('--all', action='store_true')
  parser.add_argument('--format', choices=['json'])
  args = parser.parse_args()

  if args.format == 'json':
    if args.gn_target != '//*' or args.output_as or args.all:
      parser.error('JSON mode expects //* without --as/--all')
  elif (
    args.gn_target != '//foo' or args.output_as != 'buildfile' or not args.all
  ):
    parser.error('Default mode expects //foo --as=buildfile --all')

  gn_args = gn_helpers.ReadArgsGN(args.outdir)
  target_cpu = gn_args.get('target_cpu')
  if target_cpu is not None and gn_args.get('chrome_pgo_phase') != 0:
    parser.error('Expected chrome_pgo_phase = 0 when overriding target_cpu')

  print("""\
WARNING at build arg file (use "gn args <out_dir>" to edit):32:24: Build argument has no effect.
some_var = true
         ^---
The variable "some_var" was set as a build argument
but never appeared in a declare_args() block in any buildfile.

To view all possible args, run "gn args --list <out_dir>"

The build continued as if that argument was unspecified.
""")
  if target_cpu == 'arm64':
    if args.format == 'json':
      if args.what == 'deps':
        print(
          json.dumps(
            {
              '//foo:foo': {'deps': ['//third_party/sample6:arm64_only']},
              '//third_party/sample6:arm64_only': {'deps': []},
            }
          )
        )
      else:
        print(json.dumps({}))
    else:
      print(f'{args.root}/third_party/sample6/BUILD.gn')
    return 0

  if args.format == 'json':
    if args.what == 'deps':
      print(
        json.dumps(
          {
            '//foo:foo': {
              'deps': [
                '//third_party/sample3:target',
                '//third_party/sample2:host_tool',
                '//third_party/pruned:target',
                '//some/other/dir:target',
              ]
            },
            '//third_party/sample3:target': {'deps': []},
            '//third_party/sample2:host_tool': {
              'deps': ['//third_party/sample:transitive_host_dep']
            },
            '//third_party/sample:transitive_host_dep': {'deps': []},
            '//third_party/pruned:target': {'deps': []},
            '//some/other/dir:target': {'deps': []},
          }
        )
      )
    else:
      print(
        json.dumps(
          {
            '//foo:foo': {
              'metadata': {
                'build_tool_deps': [
                  '//third_party/sample2:host_tool('
                  '//build/toolchain/linux:clang_x64)'
                ]
              }
            },
          }
        )
      )
  else:
    print(f'{args.root}/third_party/sample3/BUILD.gn')
    print(f'{args.root}/third_party/sample2/BUILD.gn')
    print(f'{args.root}/third_party/pruned/BUILD.gn')
    print(f'{args.root}/some/other/dir/BUILD.gn')
  return 0


if __name__ == '__main__':
  sys.exit(main())
