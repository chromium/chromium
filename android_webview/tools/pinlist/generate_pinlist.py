#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Generates a pinlist for the WebView APK by analyzing its memory residency.

The pinlist covers every range of the APK (native library, DEX, resources,
assets, ...) that is resident after running the WebView workloads in priority
order.
"""

import argparse
import logging
import pathlib
import shlex
import struct
import sys
import re
import time
import subprocess
import os

_SRC_PATH = pathlib.Path(__file__).resolve().parents[3]
sys.path.append(str(_SRC_PATH / 'third_party/catapult/devil'))
sys.path.append(str(_SRC_PATH / 'android_webview/tools'))
from devil.android import device_utils  # noqa: E402
import remove_preinstalled_webview  # noqa: E402

_MAX_INITIAL_RESIDENCY_PERCENTAGE = 3.0
_WEBVIEW_SHELL_PACKAGE = 'org.chromium.webview_shell'

# StartupTimeActivity targets in priority order: earlier workloads appear first
# in the merged pinlist so they stay within Android's pinning quota.
_WORKLOADS = (
  ('startup', '6'),
  ('load_about_blank', '3'),
)

# Android PinnerService format: big-endian (offset, length) int32 pairs.
_PIN_RANGE = struct.Struct('>ii')

# Normal startup pins ~11 MiB; far less suggests WebView didn't start. There is
# no upper bound: PinnerService pins the ranges in order until its quota (20 MiB
# by default for WebView) is used up and ignores the rest.
_MIN_PINNED_BYTES = 5 * 1024 * 1024


def _GetWebViewProviderPackage(device):
  """Returns the package name of the currently set WebView provider."""
  package_name = device.GetWebViewProvider()
  logging.info('Current WebView provider package: %s', package_name)
  return package_name


def _GetWebViewProviderApkPath(device, package_name):
  """Returns the APK path of the given WebView provider package."""
  apk_paths = device.GetApplicationPaths(package_name)
  if not apk_paths:
    raise RuntimeError(f'Could not find APK paths for {package_name}')
  logging.info('APK path for %s: %s', package_name, apk_paths[0])
  return apk_paths[0]


def _LogResidentEntries(pintool_output, max_entries=10):
  """Logs the APK entries that are resident, largest first."""
  entries = []
  for line in pintool_output:
    match = re.match(r'^(\S+) size\(B\)=(\d+) resident\(B\)=(\d+)', line)
    if match and int(match.group(3)):
      entries.append((int(match.group(3)), int(match.group(2)), match.group(1)))
  entries.sort(reverse=True)
  logging.info(
    '%d APK entries are resident (%.2f MB). Largest:',
    len(entries),
    sum(e[0] for e in entries) / (1024 * 1024),
  )
  for resident, size, name in entries[:max_entries]:
    logging.info(
      '  %10.1f of %10.1f KiB  %s', resident / 1024, size / 1024, name
    )


def _GetLibWebViewChromiumResidency(device, apk_path):
  """Runs pintool and parses the residency for libwebviewchromium.so."""
  pintool_cmd = [
    'pintool',
    'file',
    apk_path,
    '--zip',
    '--gen-probe',
    '--dump',
  ]
  logging.info('Running pintool command: %s', ' '.join(pintool_cmd))
  output = device.RunShellCommand(pintool_cmd, as_root=True, large_output=True)
  # Log all the entries, not just the library, since any APK page that stays
  # resident after clearing the page cache would end up in the pinlist.
  _LogResidentEntries(output)

  in_webview_section = False
  webview_total_size = 0
  webview_resident_size = 0
  resident_ranges = []
  for line in output:
    if 'lib/arm64-v8a/libwebviewchromium.so' in line:
      in_webview_section = True
      match = re.search(r'size\(B\)=(\d+) resident\(B\)=(\d+)', line)
      if match:
        webview_total_size = int(match.group(1))
        webview_resident_size = int(match.group(2))
    elif in_webview_section:
      if line.startswith('zip_offset='):
        # pintool dump output for resident ranges looks like:
        # zip_offset=14303232 file_offset=0 total_bytes=106496
        resident_ranges.append(
          {k: int(v) for k, v in (p.split('=') for p in line.split())}
        )
      elif 'size(B)=' in line:
        # Reached the next file section
        break

  percentage_resident = 0.0
  if webview_total_size > 0:
    percentage_resident = (webview_resident_size / webview_total_size) * 100
    logging.info(
      'Libwebviewchromium.so: %d resident ranges, '
      'Total size: %.2f MB, '
      'Resident size: %.2f MB, '
      'Resident percentage: %.2f%%',
      len(resident_ranges),
      webview_total_size / (1024 * 1024),
      webview_resident_size / (1024 * 1024),
      percentage_resident,
    )
  else:
    logging.info(
      'Found %d resident ranges for libwebviewchromium.so',
      len(resident_ranges),
    )
  return resident_ranges, percentage_resident


def _KillProcessesMappingApk(device, apk_path):
  """Kills app processes that have the WebView APK mapped.

  Pages that are mapped by a live process survive drop_caches, so e.g. an
  active GMS process or a previously run app that has loaded WebView would keep
  parts of the APK resident even after am kill-all. Only app processes
  (uid >= 10000) are killed, leaving system_server and the WebView zygote
  alone.
  """
  script = (
    f'for m in $(grep -l -F {shlex.quote(apk_path)} /proc/[0-9]*/maps '
    '2>/dev/null); do pid=${m#/proc/}; pid=${pid%/maps}; '
    'uid=$(stat -c %u /proc/$pid 2>/dev/null) || continue; '
    'if [ "$uid" -ge 10000 ]; then '
    'echo "$pid $(tr "\\0" " " < /proc/$pid/cmdline 2>/dev/null)"; '
    'kill -9 $pid 2>/dev/null || true; fi; done'
  )
  output = device.RunShellCommand(
    script, shell=True, as_root=True, check_return=True
  )
  for line in output:
    logging.info('Killed process that had the WebView APK mapped: %s', line)


def _ClearPageCache(device, webview_apk_path):
  """Clears the page cache and kills app processes mapping the WebView APK."""
  logging.info('Clearing cache and killing background apps...')
  device.RunShellCommand(['am', 'kill-all'], check_return=True)
  _KillProcessesMappingApk(device, webview_apk_path)
  device.RunShellCommand(
    'sync && echo 3 > /proc/sys/vm/drop_caches',
    shell=True,
    as_root=True,
    check_return=True,
  )


def _CompileWebView(device, package_name):
  """Compiles the WebView provider with the speed compiler filter."""
  logging.info('Compiling %s for speed...', package_name)
  device.RunShellCommand(
    ['cmd', 'package', 'compile', '-m', 'speed', '-f', package_name],
    check_return=True,
  )


def _InstallWebView(build_dir, build_target):
  """Installs and sets the WebView provider."""
  logging.info('Using build directory: %s', build_dir)

  install_script = build_dir / 'bin' / build_target
  if not install_script.exists():
    raise FileNotFoundError(
      f'Installer script not found at {install_script}. '
      f'Did you build {build_target}?'
    )

  logging.info('Installing %s...', build_target)
  subprocess.run([str(install_script), 'install'], check=True)
  logging.info('Setting WebView provider...')
  subprocess.run([str(install_script), 'set-webview-provider'], check=True)
  logging.info('WebView provider set successfully.')

  shell_build_target = 'system_webview_shell_apk'
  shell_install_script = build_dir / 'bin' / shell_build_target
  if not shell_install_script.exists():
    raise FileNotFoundError(
      f'Installer script not found at {shell_install_script}. '
      'Did you build system_webview_shell_apk?'
    )

  logging.info('Installing %s...', shell_build_target)
  subprocess.run([str(shell_install_script), 'install'], check=True)
  logging.info('WebView shell installed successfully.')


def _DisableWebViewMemoryPinning(device):
  """Disables WebView memory pinning."""
  logging.info('Disabling WebView memory pinning...')
  device.RunShellCommand(
    ['setprop', 'pinner.pin_webview_size', '0'],
    as_root=True,
    check_return=True,
  )


def _DisableDiskReadAhead(device):
  """Disables disk read-ahead for the /data partition."""
  logging.info('Disabling disk read-ahead for /data partition...')
  output = device.RunShellCommand(['df', '/data'], check_return=True)
  if len(output) < 2:
    raise RuntimeError(f'Unexpected "df /data" output: {output}')

  # The second line of output contains the filesystem info.
  # e.g., /dev/block/dm-57...
  block_device_path = output[1].split()[0]
  if not block_device_path.startswith('/dev/block/'):
    raise RuntimeError(f'Unexpected block device path: {block_device_path}')

  block_device_name = os.path.basename(block_device_path)
  read_ahead_path = f'/sys/block/{block_device_name}/queue/read_ahead_kb'

  if not device.PathExists(read_ahead_path, as_root=True):
    logging.warning(
      'Could not find %s. Skipping disable read-ahead.', read_ahead_path
    )
    return

  logging.info(
    'Attempting to disable disk read-ahead by running: echo 1 > %s (as root)',
    read_ahead_path,
  )
  cmd = f'echo 1 > {read_ahead_path}'
  device.RunShellCommand(cmd, shell=True, as_root=True, check_return=True)
  content = device.ReadFile(read_ahead_path, as_root=True).strip()
  if int(content) <= 1:
    logging.info('Disk read-ahead disabled successfully (set to %s).', content)
  else:
    logging.warning(
      'Failed to disable disk read-ahead. Current value is %s.', content
    )


def _GetWebViewCommandLineFlags(device):
  """Reads the current WebView command line flags from the device."""
  flags_path = '/data/local/tmp/webview-command-line'
  if device.PathExists(flags_path):
    return device.ReadFile(flags_path)
  return None


def _RestoreWebViewCommandLineFlags(device, original_content):
  """Restores the WebView command line flags to their original state."""
  logging.info('Restoring WebView command line flags...')
  flags_path = '/data/local/tmp/webview-command-line'
  if original_content is None:
    if device.PathExists(flags_path):
      device.RemovePath(flags_path)
  else:
    device.WriteFile(flags_path, original_content)
  logging.info('WebView command line flags restored.')


def _SetWebViewCommandLineFlags(device):
  """Sets WebView command line flags."""
  logging.info('Setting WebView command line flags...')
  flags_path = '/data/local/tmp/webview-command-line'
  device.WriteFile(
    flags_path, '_ --disable-features=WebViewPrefetchNativeLibrary\n'
  )
  logging.info('WebView command line flags set successfully.')


def _InitialSetup(device):
  """Performs initial device setup."""
  _DisableWebViewMemoryPinning(device)
  _SetWebViewCommandLineFlags(device)

  logging.info('Restarting Android framework...')
  # The 'stop' command will terminate the shell, so we don't check for success.
  device.RunShellCommand(['stop'], as_root=True, check_return=False)

  # Give the device a moment to process 'stop' before 'start'.
  time.sleep(2)

  # 'start' should bring the UI back up.
  device.RunShellCommand(['start'], as_root=True, check_return=False)

  # Wait for the device to be fully booted and responsive again.
  device.WaitUntilFullyBooted()
  logging.info('Framework restarted and device ready.')

  logging.info('Waiting 5 seconds for lock screen to be ready...')
  time.sleep(5)
  logging.info('Unlocking screen...')
  device.RunShellCommand(
    ['input', 'keyevent', 'KEYCODE_MENU'], check_return=True
  )
  _DisableDiskReadAhead(device)


def _EnsureLowInitialResidency(device, webview_apk_path, max_retries=10):
  """Ensures that the initial residency of libwebviewchromium.so
  is below a threshold."""
  logging.info(
    'Ensuring initial residency of libwebviewchromium.so is < %.2f%%...',
    _MAX_INITIAL_RESIDENCY_PERCENTAGE,
  )
  for i in range(max_retries):
    _ClearPageCache(device, webview_apk_path)
    _, percentage_resident = _GetLibWebViewChromiumResidency(
      device, webview_apk_path
    )
    if percentage_resident < _MAX_INITIAL_RESIDENCY_PERCENTAGE:
      logging.info(
        'Initial residency is %.2f%%, which is acceptable.',
        percentage_resident,
      )
      return
    logging.warning(
      'Initial residency is %.2f%%, trying again (%d/%d)...',
      percentage_resident,
      i + 1,
      max_retries,
    )
  raise RuntimeError(
    'Failed to achieve low initial residency after multiple retries.'
  )


def _MergePinlists(pinlists, page_size=4096):
  """Merges pinlists in priority order without duplicate pages.

  Each pinlist is an iterable of (offset, length) ranges. Ranges are aligned
  to |page_size| so pages pinned by an earlier workload are not charged to
  Android's pinning quota a second time by a later workload.
  """
  merged = []
  seen = set()
  for ranges in pinlists:
    new_pages = set()
    for offset, length in ranges:
      start = offset // page_size
      end = (offset + length + page_size - 1) // page_size
      new_pages.update(range(start, end))
    new_pages -= seen
    seen |= new_pages
    workload_ranges = []
    for page in sorted(new_pages):
      offset = page * page_size
      if workload_ranges and sum(workload_ranges[-1]) == offset:
        prev_offset, prev_len = workload_ranges[-1]
        workload_ranges[-1] = (prev_offset, prev_len + page_size)
      else:
        workload_ranges.append((offset, page_size))
    merged.extend(workload_ranges)
  return merged


def _RunWorkload(device, workload_name, target):
  """Runs a StartupTimeActivity workload."""
  logging.info('Running %s workload (target=%s)...', workload_name, target)
  cmd = [
    'am',
    'start',
    '-n',
    f'{_WEBVIEW_SHELL_PACKAGE}/.StartupTimeActivity',
    '-a',
    'android.intent.action.VIEW',
    '--ei',
    'target',
    target,
  ]
  device.RunShellCommand(cmd, check_return=True)

  logging.info(
    'Waiting 5 seconds for %s workload to complete...', workload_name
  )
  time.sleep(5)


def _ValidatePinlist(data):
  """Checks that the pinlist is well-formed and pins a plausible amount."""
  if not data:
    raise RuntimeError('pinlist.meta is empty')
  if len(data) % _PIN_RANGE.size:
    raise RuntimeError(
      f'pinlist.meta size ({len(data)} bytes) is not a multiple of '
      f'{_PIN_RANGE.size} bytes'
    )
  ranges = list(_PIN_RANGE.iter_unpack(data))
  invalid_ranges = [(o, n) for o, n in ranges if o < 0 or n <= 0]
  if invalid_ranges:
    raise RuntimeError(f'invalid (offset, length) ranges: {invalid_ranges[:5]}')
  pinned_bytes = sum(n for _, n in ranges)
  if pinned_bytes < _MIN_PINNED_BYTES:
    raise RuntimeError(
      f'pinlist.meta pins {pinned_bytes} bytes, fewer than the minimum of '
      f'{_MIN_PINNED_BYTES}'
    )
  logging.info(
    'Pinlist has %d ranges that pin %.2f MB',
    len(ranges),
    pinned_bytes / (1024 * 1024),
  )


def _CapturePinlist(device, apk_path, workload_name):
  """Captures all resident APK ranges as (offset, length) pairs."""
  pinlist_device_path = '/data/local/tmp/pinlist.meta'
  pintool_cmd = [
    'pintool',
    'file',
    apk_path,
    '--zip',
    '--gen-probe',
    '--dump',
    '-o',
    pinlist_device_path,
  ]
  logging.info(
    'Capturing %s pinlist with: %s', workload_name, ' '.join(pintool_cmd)
  )
  device.RemovePath(pinlist_device_path, force=True, as_root=True)
  try:
    output = device.RunShellCommand(
      pintool_cmd, as_root=True, check_return=True, large_output=True
    )
    _LogResidentEntries(output)
    data = device.ReadFile(
      pinlist_device_path, as_root=True, force_pull=True, encoding=None
    )
  finally:
    device.RemovePath(pinlist_device_path, force=True, as_root=True)
  ranges = list(_PIN_RANGE.iter_unpack(data))
  if not ranges:
    raise RuntimeError(f'Captured empty pinlist for {workload_name} workload')
  logging.info(
    'Captured %s pinlist: %d ranges (%.2f MB)',
    workload_name,
    len(ranges),
    sum(length for _, length in ranges) / (1024 * 1024),
  )
  return ranges


def _GeneratePinlist(device, apk_path, out_dir):
  """Runs workloads in priority order and writes a merged pinlist."""
  page_size = int(
    device.RunShellCommand(
      ['getconf', 'PAGESIZE'], single_line=True, check_return=True
    ).strip()
  )
  _EnsureLowInitialResidency(device, apk_path)
  pinlists = []
  for workload_name, target in _WORKLOADS:
    # pintool reads the header of every APK entry after it probes residency,
    # so clear the page cache to keep those pages out of the next pinlist.
    _ClearPageCache(device, apk_path)
    try:
      _RunWorkload(device, workload_name, target)
      pinlists.append(_CapturePinlist(device, apk_path, workload_name))
    finally:
      device.ForceStop(_WEBVIEW_SHELL_PACKAGE)

  merged = _MergePinlists(pinlists, page_size=page_size)
  data = b''.join(_PIN_RANGE.pack(*r) for r in merged)
  _ValidatePinlist(data)
  out_dir.mkdir(parents=True, exist_ok=True)
  pinlist_host_path = out_dir / 'pinlist.meta'
  pinlist_host_path.write_bytes(data)
  logging.info(
    'Wrote merged pinlist at %s: %d ranges (%.2f MB)',
    pinlist_host_path,
    len(merged),
    sum(length for _, length in merged) / (1024 * 1024),
  )

  pinlist_target_dir = _SRC_PATH / 'android_webview/pinlist'
  pinlist_target_dir.mkdir(parents=True, exist_ok=True)
  target_pinlist_path = pinlist_target_dir / 'pinlist.meta'
  target_pinlist_path.write_bytes(data)
  logging.info('Copied %s to %s', pinlist_host_path, target_pinlist_path)


def main():
  parser = argparse.ArgumentParser()
  parser.add_argument(
    '-v',
    '--verbose',
    action='count',
    default=0,
    help='Increase verbosity level (repeat as needed)',
  )
  parser.add_argument(
    '-C',
    '--builddir',
    type=pathlib.Path,
    required=True,
    help='Path to the build directory.',
  )
  parser.add_argument(
    '--webview-build-target',
    default='system_webview_google_64_32_bundle',
    help='The WebView installer/bundle target to use. (default: %(default)s)',
  )
  parser.add_argument(
    '--outputdir',
    type=pathlib.Path,
    help='Path to store final outputs, default is builddir.',
  )
  parser.add_argument(
    '--isolated-script-test-output',
    type=pathlib.Path,
    help='Output.json file that the script can write to.',
  )
  parser.add_argument(
    '--isolated-script-test-perf-output',
    help='Deprecated and ignored, but bots pass it.',
  )

  options = parser.parse_args()

  if options.verbose >= 2:
    level = logging.DEBUG
  elif options.verbose == 1:
    level = logging.INFO
  else:
    level = logging.WARNING
  logging.basicConfig(
    level=level, format='%(levelname).1s %(relativeCreated)6d %(message)s'
  )

  options.builddir = options.builddir.resolve()

  if options.isolated_script_test_output:
    options.isolated_script_test_output = (
      options.isolated_script_test_output.resolve()
    )
    options.outputdir = options.isolated_script_test_output.parent
  elif options.outputdir:
    options.outputdir = options.outputdir.resolve()
  else:
    options.outputdir = options.builddir

  logging.info('Output directory: %s', options.outputdir)

  devices = device_utils.DeviceUtils.HealthyDevices()
  assert devices, 'Expected at least one connected device'
  device = devices[0]

  remove_preinstalled_webview.RemovePreinstalledWebViews(device)
  _InstallWebView(options.builddir, options.webview_build_target)
  # RemovePreinstalledWebViews may cache an empty APK path list for the
  # uninstalled package; clear it since _InstallWebView runs in a subprocess.
  device.ClearCache()

  original_flags = _GetWebViewCommandLineFlags(device)

  try:
    _InitialSetup(device)
    webview_provider_package = _GetWebViewProviderPackage(device)
    webview_apk_path = _GetWebViewProviderApkPath(
      device, webview_provider_package
    )
    _CompileWebView(device, webview_provider_package)
    _GeneratePinlist(device, webview_apk_path, options.outputdir)
  finally:
    _RestoreWebViewCommandLineFlags(device, original_flags)
    logging.info('Rebooting device to restore system state...')
    device.Reboot()


if __name__ == '__main__':
  main()
