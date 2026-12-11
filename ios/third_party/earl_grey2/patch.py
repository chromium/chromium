# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import argparse
import subprocess
import sys


def Main():
  parser = argparse.ArgumentParser()
  parser.add_argument('patch', help='path to the patch file to apply')
  parser.add_argument('input', help='path to the input file to patch')
  parser.add_argument('output', help='path to write the patched file')
  parsed = parser.parse_args()

  process = subprocess.run(
      [
          'patch',
          '-N',
          '-t',
          '-p1',
          '-i',
          parsed.patch,
          '-o',
          parsed.output,
          parsed.input,
      ],
      stdin=subprocess.DEVNULL,
      stdout=subprocess.PIPE,
      stderr=subprocess.PIPE,
  )

  if process.returncode:
    sys.stderr.write(process.stdout.decode('utf-8', errors='replace'))
    sys.stderr.write(process.stderr.decode('utf-8', errors='replace'))
    sys.exit(process.returncode)


if __name__ == '__main__':
  sys.exit(Main())
