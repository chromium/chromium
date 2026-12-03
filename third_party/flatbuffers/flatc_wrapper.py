#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Wrapper around flatc for compiling .fbs and .proto schemas to C++ headers."""

import argparse
import contextlib
import os
import re
import subprocess
import sys
import tempfile

_NAMESPACE_RE = re.compile(r'^[A-Za-z_]\w*(?:\.[A-Za-z_]\w*)*$')
_PACKAGE_RE = re.compile(
    r'^(\s*package\s+)[A-Za-z_]\w*(?:\.[A-Za-z_]\w*)*(\s*;\s*(?://.*)?)$',
    re.MULTILINE,
)
_SYNTAX_RE = re.compile(
    r'^(\s*syntax\s*=\s*"[^"]*"\s*;\s*(?://.*)?)$',
    re.MULTILINE,
)


def _rewrite_package(content: str, namespace: str) -> str:
  """Replaces or inserts a protobuf package declaration."""
  updated, count = _PACKAGE_RE.subn(
      lambda m: f'{m.group(1)}{namespace}{m.group(2)}',
      content,
      count=1,
  )
  if count:
    return updated
  package_line = f'package {namespace};'
  updated, count = _SYNTAX_RE.subn(
      lambda m: f'{m.group(1)}\n{package_line}',
      content,
      count=1,
  )
  if count:
    return updated
  return f'{package_line}\n{content}'


def _run_flatc(cmd: list[str], quiet_on_success: bool = False) -> None:
  """Runs flatc, propagating its output and exit code on failure."""
  if quiet_on_success:
    result = subprocess.run(cmd,
                            stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT,
                            text=True,
                            check=False)
    if result.returncode != 0:
      if result.stdout:
        sys.stderr.write(result.stdout)
      sys.exit(result.returncode)
    return

  result = subprocess.run(cmd, check=False)
  if result.returncode != 0:
    sys.exit(result.returncode)


def main() -> None:
  parser = argparse.ArgumentParser(description=__doc__)
  parser.add_argument('--flatc', required=True, help='Path to flatc binary.')
  parser.add_argument('--input', required=True, help='Input .fbs/.proto file.')
  parser.add_argument('--out-dir',
                      required=True,
                      help='Output directory for generated header.')
  parser.add_argument(
      '--include-dir',
      action='append',
      default=[],
      help='Include directory passed to flatc via -I (repeatable).',
  )
  parser.add_argument(
      '--proto',
      action='store_true',
      help='Input is a .proto file; translate to .fbs before generating C++.',
  )
  parser.add_argument(
      '--fbs-namespace-override',
      help='Override the FlatBuffers namespace by replacing the .proto package.',
  )
  parser.add_argument(
      'flatc_args',
      nargs='*',
      help='Extra flags forwarded to flatc -c (pass after --).',
  )
  args = parser.parse_args()

  if args.fbs_namespace_override is not None:
    if not args.proto:
      parser.error('--fbs-namespace-override requires --proto')
    if not _NAMESPACE_RE.match(args.fbs_namespace_override):
      parser.error(
          f'Invalid --fbs-namespace-override: {args.fbs_namespace_override!r}')

  flatc_path = args.flatc
  if not os.path.isabs(flatc_path):
    flatc_path = './' + flatc_path

  include_dirs = list(args.include_dir)
  include_flags = [arg for d in include_dirs for arg in ('-I', d)]
  os.makedirs(args.out_dir, exist_ok=True)

  with contextlib.ExitStack() as stack:
    fbs_path = args.input
    if args.proto:
      tmp_dir = stack.enter_context(tempfile.TemporaryDirectory())
      proto_path = args.input
      if args.fbs_namespace_override is not None:
        with open(args.input, 'r', encoding='utf-8') as f:
          content = f.read()
        content = _rewrite_package(content, args.fbs_namespace_override)
        proto_path = os.path.join(tmp_dir, os.path.basename(args.input))
        with open(proto_path, 'w', encoding='utf-8') as f:
          f.write(content)
        input_dir = os.path.dirname(os.path.abspath(args.input))
        if input_dir not in include_dirs:
          include_flags.extend(['-I', input_dir])

      # flatc --proto unconditionally prints an informational conformity
      # warning, so suppress output unless it fails.
      _run_flatc(
          [flatc_path, '--proto', '-o', tmp_dir, *include_flags, proto_path],
          quiet_on_success=True,
      )
      stem = os.path.splitext(os.path.basename(args.input))[0]
      fbs_path = os.path.join(tmp_dir, f'{stem}.fbs')

    _run_flatc([
        flatc_path,
        '-c',
        '--keep-prefix',
        '-o',
        args.out_dir,
        *include_flags,
        *args.flatc_args,
        fbs_path,
    ])


if __name__ == '__main__':
  main()
