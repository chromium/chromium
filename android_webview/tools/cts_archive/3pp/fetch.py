#!/usr/bin/env python3
# Copyright 2023 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Downloads and repacks Android CTS archives for WebView."""

import argparse
import http.client
import os
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.request
import zipfile

# Update to the current date for any change affecting packaged output
# (patch_version does not invalidate 3pp_sources or re-run checkout).
_VERSION = '2026.12.02'
_URL_PREFIX = 'https://dl.google.com/dl/android/cts/'
_DOWNLOAD_TIMEOUT_SECONDS = 60
_DOWNLOAD_ATTEMPTS = 3

# (upstream arch token, output directory, testcase arch subdir)
_ARCHES = (('arm', 'arm64', 'arm64'), ('x86', 'x86', 'x86_64'))

_HOSTSIDE_DIRS = (
  'android-cts/testcases/CtsHostsideWebViewTests/*',
  'android-cts/tools/*',
  'android-cts/jdk/*',
)

# Maps API dessert letter to (upstream CTS release, apks, dirs).
# apks are full in-ZIP paths (using {arch} for 'arm64' or 'x86_64') extracted
# flat into android-cts/testcases/. dirs are unzip globs extracted intact.
_CTS = {
  'Q': (
    '10_r16',
    [
      'android-cts/testcases/CtsWebkitTestCases.apk',
      'android-cts/testcases/CtsWebViewStartupApp.apk',
      'android-cts/testcases/CtsWidgetTestCases.apk',
      'android-cts/testcases/CtsAssistTestCases.apk',
      'android-cts/testcases/CtsAssistApp.apk',
      'android-cts/testcases/CtsAssistService.apk',
      'android-cts/testcases/CtsTextTestCases.apk',
    ],
    [],
  ),
  'R': (
    '11_r16',
    [
      'android-cts/testcases/CtsWebkitTestCases.apk',
      'android-cts/testcases/CtsWebViewStartupApp.apk',
      'android-cts/testcases/CtsWidgetTestCases.apk',
      'android-cts/testcases/CtsAssistTestCases.apk',
      'android-cts/testcases/CtsAssistApp.apk',
      'android-cts/testcases/CtsAssistService.apk',
      'android-cts/testcases/CtsTextTestCases.apk',
      'android-cts/testcases/CtsMockInputMethod.apk',
      'android-cts/testcases/CtsAutoFillServiceTestCases.apk',
      'android-cts/testcases/CtsInputMethodTestCases.apk',
    ],
    [],
  ),
  'S': (
    '12_r16',
    [
      'android-cts/testcases/CtsWebkitTestCases.apk',
      'android-cts/testcases/CtsWebViewStartupApp.apk',
      'android-cts/testcases/CtsWidgetTestCases.apk',
      'android-cts/testcases/CtsAssistTestCases.apk',
      'android-cts/testcases/CtsAssistApp.apk',
      'android-cts/testcases/CtsAssistService.apk',
      'android-cts/testcases/CtsTextTestCases.apk',
      'android-cts/testcases/CtsMockInputMethod.apk',
      'android-cts/testcases/CtsAutoFillServiceTestCases.apk',
      'android-cts/testcases/CtsInputMethodTestCases.apk',
    ],
    [],
  ),
  'T': (
    '13_r14',
    [
      'android-cts/testcases/CtsWebkitTestCases/{arch}/CtsWebkitTestCases.apk',
      (
        'android-cts/testcases/CtsWebViewStartupApp/'
        '{arch}/CtsWebViewStartupApp.apk'
      ),
      'android-cts/testcases/CtsWidgetTestCases/{arch}/CtsWidgetTestCases.apk',
      'android-cts/testcases/CtsAssistTestCases/{arch}/CtsAssistTestCases.apk',
      'android-cts/testcases/CtsAssistApp/{arch}/CtsAssistApp.apk',
      'android-cts/testcases/CtsAssistService/{arch}/CtsAssistService.apk',
      'android-cts/testcases/CtsTextTestCases/{arch}/CtsTextTestCases.apk',
      'android-cts/testcases/CtsMockInputMethod/{arch}/CtsMockInputMethod.apk',
      (
        'android-cts/testcases/CtsAutoFillServiceTestCases/'
        '{arch}/CtsAutoFillServiceTestCases.apk'
      ),
      'android-cts/testcases/CtsSecurityTestCases/CtsDeviceInfo.apk',
      'android-cts/testcases/CtsPreconditions/{arch}/CtsPreconditions.apk',
    ],
    _HOSTSIDE_DIRS,
  ),
  'U': (
    '14_r10',
    [
      'android-cts/testcases/CtsWebkitTestCases/{arch}/CtsWebkitTestCases.apk',
      (
        'android-cts/testcases/CtsWebViewStartupApp/'
        '{arch}/CtsWebViewStartupApp.apk'
      ),
      'android-cts/testcases/CtsWidgetTestCases/{arch}/CtsWidgetTestCases.apk',
      'android-cts/testcases/CtsAssistTestCases/{arch}/CtsAssistTestCases.apk',
      'android-cts/testcases/CtsAssistApp/{arch}/CtsAssistApp.apk',
      'android-cts/testcases/CtsAssistService/{arch}/CtsAssistService.apk',
      'android-cts/testcases/CtsTextTestCases/{arch}/CtsTextTestCases.apk',
      'android-cts/testcases/CtsMockInputMethod/{arch}/CtsMockInputMethod.apk',
      (
        'android-cts/testcases/CtsAutoFillServiceTestCases/'
        '{arch}/CtsAutoFillServiceTestCases.apk'
      ),
      'android-cts/testcases/CtsSecurityTestCases/CtsDeviceInfo.apk',
      'android-cts/testcases/CtsPreconditions/{arch}/CtsPreconditions.apk',
    ],
    _HOSTSIDE_DIRS,
  ),
  'V': (
    '15_r6',
    [
      'android-cts/testcases/CtsWebkitTestCases/{arch}/CtsWebkitTestCases.apk',
      (
        'android-cts/testcases/CtsWebViewStartupApp/'
        '{arch}/CtsWebViewStartupApp.apk'
      ),
      'android-cts/testcases/CtsWidgetTestCases/{arch}/CtsWidgetTestCases.apk',
      'android-cts/testcases/CtsAssistTestCases/{arch}/CtsAssistTestCases.apk',
      'android-cts/testcases/CtsAssistApp/{arch}/CtsAssistApp.apk',
      'android-cts/testcases/CtsAssistService/{arch}/CtsAssistService.apk',
      'android-cts/testcases/CtsTextTestCases/{arch}/CtsTextTestCases.apk',
      'android-cts/testcases/CtsMockInputMethod/{arch}/CtsMockInputMethod.apk',
      (
        'android-cts/testcases/CtsAutoFillServiceTestCases/'
        '{arch}/CtsAutoFillServiceTestCases.apk'
      ),
      'android-cts/testcases/CtsSecurityTestCases/CtsDeviceInfo.apk',
      'android-cts/testcases/CtsPreconditions/{arch}/CtsPreconditions.apk',
    ],
    _HOSTSIDE_DIRS,
  ),
  # B does not include host-side WebView tests.
  'B': (
    '16_r3',
    [
      'android-cts/testcases/CtsWebkitTestCases/{arch}/CtsWebkitTestCases.apk',
      (
        'android-cts/testcases/CtsWebViewStartupApp/'
        '{arch}/CtsWebViewStartupApp.apk'
      ),
      'android-cts/testcases/CtsWidgetTestCases/{arch}/CtsWidgetTestCases.apk',
      'android-cts/testcases/CtsAssistTestCases/{arch}/CtsAssistTestCases.apk',
      'android-cts/testcases/CtsAssistApp/{arch}/CtsAssistApp.apk',
      'android-cts/testcases/CtsAssistService/{arch}/CtsAssistService.apk',
      'android-cts/testcases/CtsTextTestCases/{arch}/CtsTextTestCases.apk',
      'android-cts/testcases/CtsMockInputMethod/{arch}/CtsMockInputMethod.apk',
      (
        'android-cts/testcases/CtsAutoFillServiceTestCases/'
        '{arch}/CtsAutoFillServiceTestCases.apk'
      ),
    ],
    [],
  ),
  # In CTS 17, helper APKs live under their parent test suites rather than
  # standalone folders. CtsWebViewStartupApp.apk is emitted both flattened in
  # android-cts/testcases/ and in place under CtsHostsideWebViewTests/.
  'C': (
    '17_r3',
    [
      'android-cts/testcases/CtsWebkitTestCases/{arch}/CtsWebkitTestCases.apk',
      'android-cts/testcases/CtsHostsideWebViewTests/CtsWebViewStartupApp.apk',
      'android-cts/testcases/CtsWidgetTestCases/{arch}/CtsWidgetTestCases.apk',
      'android-cts/testcases/CtsAssistTestCases/{arch}/CtsAssistTestCases.apk',
      'android-cts/testcases/CtsAssistTestCases/CtsAssistApp.apk',
      'android-cts/testcases/CtsAssistTestCases/CtsAssistService.apk',
      'android-cts/testcases/CtsTextTestCases/{arch}/CtsTextTestCases.apk',
      (
        'android-cts/testcases/CtsAutoFillServiceTestCases/'
        'CtsMockInputMethod.apk'
      ),
      (
        'android-cts/testcases/CtsAutoFillServiceTestCases/'
        '{arch}/CtsAutoFillServiceTestCases.apk'
      ),
      'android-cts/testcases/CtsSecurityTestCases/CtsDeviceInfo.apk',
      'android-cts/testcases/CtsPreconditions/{arch}/CtsPreconditions.apk',
    ],
    _HOSTSIDE_DIRS,
  ),
}


def _download_file(url, dest_path):
  """Downloads url to dest_path with retries, returning bytes written."""
  for attempt in range(1, _DOWNLOAD_ATTEMPTS + 1):
    try:
      with urllib.request.urlopen(
        url, timeout=_DOWNLOAD_TIMEOUT_SECONDS
      ) as resp:
        with open(dest_path, 'wb') as out_f:
          shutil.copyfileobj(resp, out_f)
          raw_bytes = out_f.tell()
        # HTTPResponse.read(amt) returns b'' on early EOF without raising.
        expected = resp.headers.get('Content-Length')
        if expected is not None and raw_bytes != int(expected):
          raise OSError(f'Short read: {raw_bytes} of {expected} bytes')
        return raw_bytes
    except (OSError, http.client.HTTPException) as exc:
      if attempt == _DOWNLOAD_ATTEMPTS:
        raise
      delay = 5 * attempt
      err = f'Download failed ({attempt}/{_DOWNLOAD_ATTEMPTS}): {exc}'
      print(f'{err}; retrying in {delay}s', file=sys.stderr, flush=True)
      time.sleep(delay)


def _fetch_and_repack(url, dest_path, apks, dirs):
  """Downloads url, extracts selected apks and dirs, and writes dest_path."""
  dest_path = os.path.abspath(dest_path)
  os.makedirs(os.path.dirname(dest_path), exist_ok=True)
  # Keep tmp_path next to dest_path so os.replace() stays on one filesystem.
  tmp_path = dest_path + '.tmp'
  # Required by Info-ZIP 6.00 for >4 GiB ZIP64 CTS archives.
  unzip_env = {**os.environ, 'UNZIP_DISABLE_ZIPBOMB_DETECTION': 'TRUE'}
  try:
    with tempfile.TemporaryDirectory(prefix='cts_archive_') as tmp_dir:
      raw_zip_path = os.path.join(tmp_dir, url.rsplit('/', 1)[-1])
      raw_bytes = _download_file(url, raw_zip_path)
      stage = os.path.join(tmp_dir, 'stage')
      os.makedirs(stage, exist_ok=True)
      if apks:
        testcases_dir = os.path.join(stage, 'android-cts', 'testcases')
        os.makedirs(testcases_dir, exist_ok=True)
        subprocess.run(
          ['unzip', '-q', '-j', raw_zip_path, *apks, '-d', testcases_dir],
          check=True,
          env=unzip_env,
          stdin=subprocess.DEVNULL,
        )
      if dirs:
        subprocess.run(
          ['unzip', '-q', raw_zip_path, *dirs, '-d', stage],
          check=True,
          env=unzip_env,
          stdin=subprocess.DEVNULL,
        )
      # Drop the raw upstream ZIP before writing the repacked archive to limit
      # peak disk usage when tempdir and checkout_dir share a filesystem.
      os.unlink(raw_zip_path)
      count = 0
      with zipfile.ZipFile(tmp_path, 'w', zipfile.ZIP_DEFLATED) as dst_zip:
        # os.walk defaults to followlinks=False, so a directory symlink would
        # be zipped as an empty directory entry instead of recursing (unlike
        # zip -rm). Handle or reject directory symlinks if an upstream CTS
        # archive ever introduces one.
        for dirpath, dirnames, filenames in os.walk(stage):
          dirnames.sort()
          filenames.sort()
          for name in dirnames + filenames:
            path = os.path.join(dirpath, name)
            arcname = os.path.relpath(path, stage).replace(os.sep, '/')
            dst_zip.write(path, arcname)
            count += 1
    os.replace(tmp_path, dest_path)
  except BaseException:
    try:
      os.unlink(tmp_path)
    except OSError:
      pass
    raise
  return count, raw_bytes


def do_latest():
  print(_VERSION)


def do_checkout(checkout_dir):
  """Downloads, repacks, and deletes each upstream CTS ZIP sequentially."""
  root = os.path.abspath(checkout_dir)
  for letter, (release, apks, dirs) in _CTS.items():
    for upstream_arch, out_arch, arch_dir in _ARCHES:
      url = f'{_URL_PREFIX}android-cts-{release}-linux_x86-{upstream_arch}.zip'
      relpath = f'{out_arch}/{letter}/android-cts-{out_arch}-{release}.zip'
      dest_path = os.path.join(root, *relpath.split('/'))
      start = time.monotonic()
      print(f'Fetching {url}...', file=sys.stderr, flush=True)
      count, raw_bytes = _fetch_and_repack(
        url=url,
        dest_path=dest_path,
        apks=[p.format(arch=arch_dir) for p in apks],
        dirs=dirs,
      )
      elapsed = time.monotonic() - start
      out_mib = os.path.getsize(dest_path) / (1 << 20)
      raw_mib = raw_bytes / (1 << 20)
      sizes = f'{out_mib:.1f} MiB repacked from {raw_mib:.1f} MiB'
      msg = f'Wrote {relpath}: {count} entries, {sizes} ({elapsed:.1f}s)'
      print(msg, file=sys.stderr, flush=True)


def main():
  ap = argparse.ArgumentParser()
  sub = ap.add_subparsers(dest='command', required=True)
  sub.add_parser('latest').set_defaults(func=lambda _o: do_latest())
  co = sub.add_parser('checkout')
  co.add_argument('checkout_dir')
  co.set_defaults(func=lambda o: do_checkout(o.checkout_dir))
  opts = ap.parse_args()
  opts.func(opts)


if __name__ == '__main__':
  main()
