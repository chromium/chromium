# Copyright 2025 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""A common module for media performance tests.

The implementation lives in smaller modules:
  perf_config       Paths, ports, and output directories.
  remote_transport  Running commands on the sender (SSH or local) and the
                    sender connectivity preflight.
  senders           Per-OS sender behavior; use make_sender(args).
  cros_setup        Starting Chrome on ChromeOS through Crossbench.
  media_metrics     PSNR/SSIM, resource monitoring metrics, result upload.

This module re-exports what the test scripts use and keeps thin
args-based wrappers for the teardown and monitoring helpers.
"""

import logging
import multiprocessing
import subprocess
import time

from contextlib import AbstractContextManager

from selenium import webdriver
from selenium.common.exceptions import (
    SessionNotCreatedException,
    WebDriverException,
)
import urllib3

# Imported first: puts build/util, fuchsia_web/av_testing, and
# build/fuchsia/test on sys.path for the imports below.
from perf_config import (
    BUILD_UTIL_ROOT,
    CHROME_FUCHSIA_ROOT,
    CFT_JSON_URL,
    CHROMEDRIVER_PORT,
    LOCAL_HOST_IP,
    RECORDINGS_DIR,
    REMOTE_URL,
    REPO_ROOT,
    SERVER_PORT,
    TEST_SCRIPTS_ROOT,
    TRACES_DIR,
    reset_output_dirs,
)
from lib.proto import measures
import server
import video_analyzer
import camera
from repeating_log import RepeatingLog

from cros_setup import setup_cros_environment
from media_metrics import (
    calculate_psnr_ssim,
    finalize_results,
    parse_glances_csv_and_record,
)
from remote_transport import (
    ReceiverAdbError,
    ReceiverUnreachableError,
    RemoteDeviceError,
    SenderNotFoundError,
    SenderSshError,
    SenderUnreachableError,
    verify_receiver_connectivity,
)
from senders import WIN_REMOTE_TMP_DIR, make_sender

__all__ = [
    # Re-exported for the test scripts.
    'BUILD_UTIL_ROOT',
    'CFT_JSON_URL',
    'CHROMEDRIVER_PORT',
    'CHROME_FUCHSIA_ROOT',
    'LOCAL_HOST_IP',
    'RECORDINGS_DIR',
    'REMOTE_URL',
    'REPO_ROOT',
    'SERVER_PORT',
    'TEST_SCRIPTS_ROOT',
    'TRACES_DIR',
    'ReceiverAdbError',
    'ReceiverUnreachableError',
    'RemoteDeviceError',
    'RepeatingLog',
    'SenderNotFoundError',
    'SenderSshError',
    'SenderUnreachableError',
    'WIN_REMOTE_TMP_DIR',
    'calculate_psnr_ssim',
    'camera',
    'finalize_results',
    'make_sender',
    'measures',
    'parse_glances_csv_and_record',
    'reset_output_dirs',
    'server',
    'setup_cros_environment',
    'verify_receiver_connectivity',
    'video_analyzer',
    # Defined here.
    'CHROME_DISABLED_FEATURES',
    'FAIL_CODE',
    'METRICS',
    'VIDEOS',
    'StartProcess',
    'WEBDRIVER_ERRORS',
    'cleanup_binaries',
    'connect_to_remote_driver',
    'dump_remote_logs',
    'start_glances_monitoring',
    'stop_glances_monitoring',
    'teardown_recording_process',
    'teardown_test_environment',
]

# TODO(crbug.com/541310282): Remove once fresh-profile Chrome startup on
# Windows no longer calls LogonUser with a blank password, which locks out
# chrome-bot after 10 launches in 10 minutes on workgroup lab rigs.
CHROME_DISABLED_FEATURES = (
    'AutofillAiWalletPrivatePasses',
    'AutofillAmbientAutofill',
)

# This code is used as the default failure value for recordings in the case that
# `results.get()` throws an unexpected error. -128 is chosen as a clear fail
# case (large negative) that won't overly distort tracking graphs.
FAIL_CODE = -128

METRICS = [
    'smoothness',
    'freezing',
    'dropped_frame_count',
    'total_frame_count',
    'dropped_frame_percentage',
]

# What a WebDriver call raises when it fails: a WebDriver protocol error, or
# an HTTP/socket error when chromedriver or the tunnel is down.
WEBDRIVER_ERRORS = (WebDriverException, urllib3.exceptions.HTTPError, OSError)

_CONNECT_ATTEMPTS = 20
_SESSION_CREATE_ATTEMPTS = 2

# Framerate is now legacy data, but until our results are standardized we'll
# maintain the data in case it's necessary to pass later.
VIDEOS = [
    {'name': '1080p30fpsAV1_foodmarket_sync.mp4', 'fps': 30},
    {'name': '1080p30fpsH264_foodmarket_yt_sync.mp4', 'fps': 30},
    {'name': '1080p60fpsHEVC_boat_sync.mp4', 'fps': 60},
    {'name': '1080p60fpsVP9_boat_yt_sync.webm', 'fps': 60},
]


class StartProcess(AbstractContextManager):
    """Starts a multiprocessing.Process."""

    def __init__(self, target, args, terminate: bool):
        self._proc = multiprocessing.Process(target=target, args=args)
        self._terminate = terminate

    def __enter__(self):
        self._proc.start()

    def __exit__(self, exc_type, exc_value, traceback):
        if self._terminate:
            self._proc.terminate()
        self._proc.join()
        if not self._terminate:
            assert self._proc.exitcode == 0


def connect_to_remote_driver(chrome_options):
    """Starts a WebDriver session through the tunnel.

    Retries while chromedriver and the tunnel come up. Stops early if
    chromedriver is already reachable and Chrome itself fails to launch.

    Raises:
        RuntimeError: No session could be started.
    """
    logging.info("Attempting connection to %s.", REMOTE_URL)
    last_error = None
    session_failures = 0
    for _ in range(_CONNECT_ATTEMPTS):
        try:
            driver = webdriver.Remote(
                command_executor=REMOTE_URL, options=chrome_options
            )
        except SessionNotCreatedException as e:
            last_error = e
            session_failures += 1
            logging.warning(
                "Chromedriver reachable, but Chrome failed to start session "
                "(%d/%d): %s",
                session_failures,
                _SESSION_CREATE_ATTEMPTS,
                e,
            )
            if session_failures >= _SESSION_CREATE_ATTEMPTS:
                break
            time.sleep(2)
            continue
        except WEBDRIVER_ERRORS as e:
            last_error = e
            logging.info("Tunnel not yet up. Sleeping ... Error: %s", e)
            time.sleep(2)
            continue
        logging.info("Successfully connected!")
        return driver
    raise RuntimeError(
        "Could not connect to the remote chromedriver."
    ) from last_error


def _sender_for_cleanup(args):
    """Returns the Sender for `args`, or None if there is none to clean up."""
    try:
        return make_sender(args)
    except NotImplementedError as e:
        logging.warning('Skipping remote cleanup: %s', e)
        return None


def dump_remote_logs(args):
    """Logs the sender's chromedriver console output. Never raises.

    Called while handling a test failure, so its own errors are logged
    rather than raised: they must not replace the failure being reported.
    Every console log in the sender's temp directory is dumped.
    """
    try:
        sender = _sender_for_cleanup(args)
        if sender:
            sender.dump_console_logs()
    # Broad on purpose: any error here, even a bug, would replace the failure
    # being reported.
    except Exception as e:
        logging.warning(
            'Could not dump remote console logs: %s', e, exc_info=True
        )


def teardown_recording_process(rec_proc):
    """
    Tears down the recording process.

    This function safely tears down the ffmpeg recording process via either
    a graceful wait or a forceful terminate.

    Args:
        rec_proc (subprocess.Popen): The video recording process.
    """
    if rec_proc is not None:
        logging.info("Waiting for recording to finish...")
        try:
            rec_proc.communicate(timeout=20)
            logging.info("Recording finished.")
        except subprocess.TimeoutExpired as e:
            logging.warning(
                "WARNING: Recording process timed out after 20 "
                "seconds. Terminating it now."
            )
            rec_proc.terminate()
            rec_proc.wait()
            raise RuntimeError(
                "Recording process timed out and was forcefully terminated."
            ) from e


def teardown_test_environment(driver, tunnel_proc, args):
    """
    Tears down the test environment, ensuring the driver and tunnel are safely
    terminated.

    This function safely terminates the Selenium WebDriver, and the SSH
    tunnel, then removes downloaded zips from the sender. The sender cleanup
    never raises.

    Args:
        driver (webdriver.Remote): The Selenium WebDriver instance.
        tunnel_proc: The SSH tunnel process, or the Crossbench platform on
            ChromeOS.
        args: The parsed command-line arguments.
    """
    if driver:
        try:
            driver.quit()
            logging.info("Terminated chromedriver.")
        except WEBDRIVER_ERRORS as e:
            logging.warning("Failed to quit the WebDriver session: %s", e)

    if tunnel_proc:
        if hasattr(tunnel_proc, 'poll'):
            if tunnel_proc.poll() is None:
                tunnel_proc.terminate()
                logging.info("Terminated tunnel.")
        elif hasattr(tunnel_proc, 'ports'):
            # Handle Crossbench platform objects.
            try:
                tunnel_proc.ports.stop_reverse_forward(SERVER_PORT)
                logging.info("Stopped Crossbench port forwarding.")
            # Crossbench does not document what this raises, and teardown
            # must not raise.
            except Exception as e:
                logging.warning("Failed to stop Crossbench forwarding: %s", e)
            if hasattr(tunnel_proc, 'sh'):
                try:
                    # Send SIGTERM so Chrome's StartupTracingController flushes
                    # and renames its temporary startup trace file on exit.
                    tunnel_proc.sh('pkill', '-TERM', 'chrome', check=False)
                except Exception as e:
                    logging.warning("Failed to stop Chrome on ChromeOS: %s", e)

    sender = _sender_for_cleanup(args)
    if sender:
        sender.cleanup_downloads()


def cleanup_binaries(args, chrome_version=None):
    """Removes Chrome/chromedriver from the sender. Never raises."""
    del chrome_version
    sender = _sender_for_cleanup(args)
    if sender:
        sender.cleanup_binaries()


def start_glances_monitoring(args, csv_remote_path):
    """Starts glances (or ChromeOS power logging) on the sender."""
    return make_sender(args).start_monitoring(csv_remote_path)


def stop_glances_monitoring(
    args, glances_proc, csv_remote_path, csv_local_path
):
    """Stops monitoring, copies its output here, and cleans up the sender."""
    make_sender(args).stop_monitoring(
        glances_proc, csv_remote_path, csv_local_path
    )
