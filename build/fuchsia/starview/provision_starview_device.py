# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Provisions physical Starview Android devices for Chromium test runs."""

import json
import logging
import os
import select
import socket
import subprocess
import tempfile
import time
from typing import List, Optional, Sequence

import provision_starview


def resolve_devices(
    adb_path: str, devices: Optional[Sequence[str]] = None
) -> List[str]:
    """Resolves target ADB device serials."""
    if devices:
        return list(devices)
    if os.environ.get('ANDROID_SERIAL'):
        return [os.environ['ANDROID_SERIAL']]
    resolved: List[str] = []
    for line in provision_starview.run_adb(
        adb_path, ['devices']
    ).stdout.splitlines():
        parts = line.strip().split()
        if len(parts) >= 2 and parts[1] == 'device':
            resolved.append(parts[0])
    if not resolved:
        if os.environ.get('FUCHSIA_FASTBOOT_SERNUM'):
            return [os.environ['FUCHSIA_FASTBOOT_SERNUM']]
        raise RuntimeError('No connected ADB devices found.')
    return resolved


def force_stop_packages(adb_path: str, serial: str) -> None:
    """Force-stops any running or leftover Chromium packages on the device.

    Shell calls time out after 15 seconds; timeouts and other subprocess/OS
    failures are logged as warnings and swallowed.
    """
    try:
        for line in provision_starview.run_shell(
            adb_path,
            serial,
            ['pm', 'list', 'packages', 'org.chromium'],
            timeout=15,
        ).splitlines():
            line = line.strip()
            if line.startswith('package:'):
                pkg = line.split('package:', 1)[1].strip()
                if 'org.chromium' in pkg:
                    provision_starview.run_shell(
                        adb_path,
                        serial,
                        ['am', 'force-stop', pkg],
                        timeout=15,
                    )
    except (subprocess.SubprocessError, OSError) as e:
        logging.warning('Failed to clean up packages on %s: %s', serial, e)


def flash_device_if_needed(adb_path: str, serial: str) -> None:
    """Flashes |serial| via fastboot when its build ID mismatches the bundle."""
    ffx_path = os.path.join(
        provision_starview.DIR_SRC_ROOT,
        'third_party',
        'fuchsia-sdk',
        'sdk',
        'tools',
        'x64',
        'ffx',
    )
    assert os.path.exists(ffx_path), f'Missing ffx binary: {ffx_path}'

    starview_dir = os.path.join(provision_starview.DIR_SRC_ROOT, 'starview')
    bundle_path = os.path.join(starview_dir, 'fuchsia_product_bundle.zip')
    if not os.path.exists(bundle_path):
        logging.info('No bundle at %s; skipping device flash', bundle_path)
        return

    build_info_path = os.path.join(starview_dir, 'BUILD_INFO')
    assert os.path.exists(build_info_path), (
        f'Missing BUILD_INFO next to {bundle_path}'
    )
    with open(build_info_path, encoding='utf-8') as f:
        target_bid = json.load(f)['bid']
    assert target_bid, f'Empty bid in {build_info_path}'

    try:
        current_bid = provision_starview.run_shell(
            adb_path,
            serial,
            ['getprop', 'ro.build.version.incremental'],
            timeout=30,
        ).strip()
    except (subprocess.SubprocessError, OSError) as e:
        logging.warning('Failed to read build ID on %s: %s', serial, e)
        current_bid = None
    if current_bid == target_bid:
        logging.info(
            'Device %s already on build %s; skipping flash', serial, target_bid
        )
        return

    logging.info(
        'Flashing %s from build %s to %s', serial, current_bid, target_bid
    )
    try:
        provision_starview.run_adb(
            adb_path, ['reboot', 'bootloader'], serial=serial, timeout=30
        )
    except (subprocess.SubprocessError, OSError) as e:
        dmc_path = os.environ.get('DMC_PATH')
        nodename = os.environ.get('FUCHSIA_NODENAME')
        serial_socket = os.environ.get('FUCHSIA_SERIAL_SOCKET')
        if not (dmc_path and nodename and serial_socket):
            raise
        logging.warning(
            'ADB reboot bootloader failed on %s (%s); power-cycling %s and'
            ' entering fastboot via serial socket.',
            serial,
            e,
            nodename,
        )
        subprocess.run(
            [
                dmc_path,
                'set-power-state',
                '-nodename',
                nodename,
                '-state',
                'cycle',
            ],
            check=True,
            timeout=120,
        )
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as sock:
            sock.settimeout(1.0)
            sock.connect(serial_socket)
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline:
                while select.select([sock], [], [], 0)[0]:
                    if not sock.recv(65536):
                        break
                sock.sendall(b'\r\nf\r\n')
                time.sleep(0.1)

    with tempfile.TemporaryDirectory() as isolate_dir:
        ffx_base = [
            ffx_path,
            '--isolate-dir',
            isolate_dir,
            '-c',
            'daemon.autostart=false',
            '-c',
            'ffx.fastboot.inline_target=true',
            '--target',
            f'serial:{serial}',
        ]
        subprocess.run(
            ffx_base + ['target', 'wait', '--state', 'fastboot'],
            check=True,
            timeout=150,
        )
        subprocess.run(
            ffx_base
            + [
                'target',
                'flash',
                '--skip-authorized-keys',
                '-b',
                bundle_path,
            ],
            check=True,
            timeout=900,
        )


def provision_physical_device(
    serial: str,
    adb_path: str = provision_starview.DEFAULT_ADB_PATH,
) -> None:
    """Provisions a physical Starview device and applies hardware hygiene."""
    flash_device_if_needed(adb_path, serial)
    provision_starview.provision_device(serial, adb_path=adb_path)
    provision_starview.run_shell(
        adb_path,
        serial,
        'settings put system screen_brightness_mode 0; '
        'settings put system screen_brightness 1',
        check=False,
    )
    force_stop_packages(adb_path, serial)
