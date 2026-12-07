# Copyright 2016 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Creates a BZ2-compressed TAR file for archiving Chrome symbols."""

import bz2
import collections
import concurrent.futures
import os
import subprocess
import sys

# Match bzip2's 900,000-byte BWT block size at level 9 (same as pbzip2's
# default) to avoid partial trailing blocks per chunk while keeping per-worker
# memory usage small.
_CHUNK_SIZE = 900_000


def _ArchiveParallel(output_path, inputs):
  # CPython's bz2.compress releases the GIL, so ThreadPoolExecutor parallelizes
  # compression across cores without process-spawn overhead. Concatenating
  # independent bzip2 streams produces a standard multi-stream .bz2 archive.
  workers = min(max(1, os.cpu_count() or 1), 16)
  max_in_flight = workers * 2
  cmd = ['tar', '-cf', '-'] + inputs
  proc = subprocess.Popen(cmd, stdout=subprocess.PIPE)
  pending = collections.deque()
  wrote_any = False
  try:
    with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as pool:
      with open(output_path, 'wb') as out_f:
        while True:
          chunk = proc.stdout.read(_CHUNK_SIZE)
          if not chunk:
            break
          pending.append(pool.submit(bz2.compress, chunk))
          if len(pending) >= max_in_flight:
            out_f.write(pending.popleft().result())
            wrote_any = True
        while pending:
          out_f.write(pending.popleft().result())
          wrote_any = True
        if not wrote_any:
          out_f.write(bz2.compress(b''))
  except BaseException:
    proc.kill()
    proc.wait()
    raise
  finally:
    proc.stdout.close()

  rc = proc.wait()
  if rc != 0:
    raise subprocess.CalledProcessError(rc, cmd)
  return 0


def Main(args):
  if len(args) < 2:
    print(
        'Usage: python3 archive_symbols.py file.tar.bz2 file...',
        file=sys.stderr,
    )
    return 1

  output_path = args[0]
  _RemoveIfExists(output_path)

  try:
    return _ArchiveParallel(output_path, args[1:])
  except BaseException:
    _RemoveIfExists(output_path)
    raise


def _RemoveIfExists(path):
  if os.path.exists(path):
    os.unlink(path)


if __name__ == '__main__':
  sys.exit(Main(sys.argv[1:]))
