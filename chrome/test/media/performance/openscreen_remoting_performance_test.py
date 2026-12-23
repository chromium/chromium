#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Performance test suite for media remoting on a laptop device.

This script uses Selenium and Chromedriver to automate performance tests for
media remoting. It sets up an SSH tunnel to a remote machine, records the
output using a Basler camera, and analyzes the results for performance metrics.
"""

import argparse
import logging
import os
import shutil
import subprocess
import sys
import time

from selenium import webdriver
from selenium.webdriver.common.by import By
from selenium.webdriver.chrome.options import Options as ChromeOptions
from selenium.webdriver.support.ui import WebDriverWait
from selenium.webdriver.support import expected_conditions as ec

import common
import remote_transport
import test_results

# Must follow common, which puts these modules on sys.path.
import camera
from repeating_log import RepeatingLog

CHROME_OPTIONS = [
    # Redirects logging output to stderr to better catch automation issues.
    "--enable-logging=stderr",
    # Sets the default verbose logging level to 1.
    "--v=1",
    # Disables the sandbox, often necessary in automated test environments.
    "--no-sandbox",
    # Disables the GPU sandbox, used to prevent issues with GPU crashes.
    "--disable-gpu-sandbox",
    # Launches Chrome in fullscreen mode to prevent scrollbar clipping.
    "--start-fullscreen",
    # HEADLESS is needed for bot environments.
    "--headless=new",
    "--disable-gpu",
    "--disable-dev-shm-usage",
    "--remote-allow-origins=*",
    "--autoplay-policy=no-user-gesture-required",
    f"--disable-features={','.join(common.CHROME_DISABLED_FEATURES)}",
]

ADB_PATH = '/opt/infra-android/tools/platform-tools/adb'
if not os.path.exists(ADB_PATH):
    ADB_PATH = 'adb'

LOG_DIR = os.environ.get('ISOLATED_OUTDIR', '/tmp')

# This is set by the fleet team as the IP for all receiver devices.
RECEIVER_IP = "172.16.0.3:5555"

# Use 8080 to avoid collision with adbd (which uses 8000 on the device).
SERVER_PORT = 8080

RECEIVER_TYPE_CAST = 'cast'
RECEIVER_TYPE_FUCHSIA = 'fuchsia'
CAST_TEARDOWN_SETTLE_SEC = 10
CAST_EXCLUDED_OPTIONS = frozenset({'--headless=new', '--disable-gpu'})

# The bucket for signed Android builds.
GCS_BUCKET = "gs://chrome-signed/android-B0urB0N"
CHROME_APK = "ChromeSystemStable.apk"

monitors = None
version = None


def fuchsia_infra_is_available():
    global monitors, version
    try:
        import importlib.util

        TEST_SCRIPTS_ROOT = os.path.join(
            common.REPO_ROOT, 'build', 'fuchsia', 'test'
        )
        _fuchsia_common_path = os.path.join(TEST_SCRIPTS_ROOT, "common.py")
        if os.path.exists(_fuchsia_common_path):
            _spec = importlib.util.spec_from_file_location(
                "fuchsia_common", _fuchsia_common_path
            )
            _fuchsia_common = importlib.util.module_from_spec(_spec)
            _spec.loader.exec_module(_fuchsia_common)

            # Inject required attributes into local common to satisfy monitors.
            common.DIR_SRC_ROOT = _fuchsia_common.DIR_SRC_ROOT
            common.run_ffx_command = _fuchsia_common.run_ffx_command
            common.get_host_tool_path = _fuchsia_common.get_host_tool_path
            common.get_build_info = _fuchsia_common.get_build_info

            sys.path.append(TEST_SCRIPTS_ROOT)
            import monitors
            import version

            return True
        logging.warning(
            "Result reporting infra not found at %s.", _fuchsia_common_path
        )
        return False
    except (ImportError, OSError) as e:
        logging.warning("Result reporting infra not available: %s", e)
        return False


# Surgically resolve the common.py name collision to allow result reporting.
FUCHSIA_INFRA_AVAILABLE = fuchsia_infra_is_available()


def _wait_js_condition(driver: webdriver, element, condition: str) -> bool:
    """Waits a condition on the element once a second for at most 30 seconds,
    returns True if the condition met."""
    start = time.time()
    while not driver.execute_script(
        f'return arguments[0].{condition};', element
    ):
        if time.time() - start >= 30:
            return False
        time.sleep(1)
    return True


def _get_chrome_options(receiver_type: str) -> list[str]:
    """Returns Chrome launch flags tailored to the receiver mode."""
    if receiver_type == RECEIVER_TYPE_CAST:
        options = [
            opt for opt in CHROME_OPTIONS if opt not in CAST_EXCLUDED_OPTIONS
        ]
        options.append('--media-router-cast-allow-all-ips')
        return options
    return list(CHROME_OPTIONS)


def setup_test_environment(args, chrome_version):
    """
    Sets up the remote chromedriver and SSH tunnel for testing.

    Returns:
        tuple: A tuple containing the WebDriver, the tunnel process, and the
               actual chrome version used.
    """
    sender = common.make_sender(args)
    sender.terminate_chromedriver()
    remote_app_path, actual_version = sender.install_chrome(chrome_version)
    sender.wait_for_chromedriver()
    tunnel_proc = sender.start_tunnel()

    chrome_options = ChromeOptions()
    for option in _get_chrome_options(
        getattr(args, 'receiver_type', 'android')
    ):
        chrome_options.add_argument(option)

    binary_path = sender.chrome_binary_path(remote_app_path)
    logging.info("Setting binary_location to: %s", binary_path)
    chrome_options.binary_location = binary_path
    driver = common.connect_to_remote_driver(chrome_options)

    return driver, tunnel_proc, actual_version


def _parse_adb_devices(output):
    """Parses `adb devices` stdout into (serial, state) pairs."""
    devices = []
    in_list = False
    for line in (output or '').splitlines():
        stripped = line.strip()
        if not in_list:
            if stripped.startswith('List of devices attached'):
                in_list = True
            continue
        if not stripped or stripped.startswith('*'):
            continue
        parts = stripped.split()
        if len(parts) >= 2:
            devices.append((parts[0], parts[1]))
    return devices


def _run_adb_best_effort(adb_args, timeout=5):
    """Runs an ADB command without aborting the run on non-fatal errors."""
    try:
        subprocess.run([ADB_PATH, *adb_args], check=False, timeout=timeout)
    except (subprocess.SubprocessError, OSError) as e:
        logging.warning("ADB command %r failed: %s", adb_args, e)


def verify_android_device():
    """Ensures an authorized Android device is reachable over ADB.

    Returns:
        The first ready device serial string.

    Raises:
        remote_transport.RemoteDeviceError: No authorized ADB device is ready.
    """
    try:
        res = subprocess.run(
            [ADB_PATH, 'devices'],
            capture_output=True,
            text=True,
            check=False,
            timeout=10,
        )
        devices = _parse_adb_devices(res.stdout)
        ready = [serial for serial, state in devices if state == 'device']
        if not ready:
            _run_adb_best_effort(['connect', RECEIVER_IP], timeout=15)
            res = subprocess.run(
                [ADB_PATH, 'devices'],
                capture_output=True,
                text=True,
                check=False,
                timeout=10,
            )
            devices = _parse_adb_devices(res.stdout)
            ready = [serial for serial, state in devices if state == 'device']
    except (subprocess.SubprocessError, OSError) as e:
        raise remote_transport.RemoteDeviceError(
            f"Failed to query ADB devices via '{ADB_PATH}': {e}. "
            f'{remote_transport.INFRA_FAILURE_NOTE}'
        ) from e

    if not ready:
        if devices:
            states = ', '.join(
                f'{serial} ({state})' for serial, state in devices
            )
            msg = f'No ready Android device found via ADB (saw: {states}).'
        else:
            msg = f"No Android device found via '{ADB_PATH} devices'."
        raise remote_transport.RemoteDeviceError(
            f'{msg} Check USB cable and device power. '
            f'{remote_transport.INFRA_FAILURE_NOTE}'
        )

    logging.info('Verified ADB Android device: %s', ready[0])
    return ready[0]


def dismiss_android_system_dialogs():
    """Best-effort dismissal of lock screen and sticky system dialogs."""
    _run_adb_best_effort(['shell', 'cmd', 'statusbar', 'collapse'])
    _run_adb_best_effort(['shell', 'wm', 'dismiss-keyguard'])
    try:
        focus_res = subprocess.run(
            [ADB_PATH, 'shell', 'dumpsys', 'window'],
            capture_output=True,
            text=True,
            check=False,
            timeout=10,
        )
    except (subprocess.SubprocessError, OSError) as e:
        logging.warning('Failed to inspect Android window focus: %s', e)
        return

    if 'CellBroadcastAlertDialog' in (focus_res.stdout or ''):
        logging.warning(
            'CellBroadcastAlertDialog is blocking Android screen; '
            'stopping alert dialog packages.'
        )
        for pkg in (
            'com.google.android.cellbroadcastreceiver',
            'com.android.cellbroadcastreceiver',
        ):
            _run_adb_best_effort(['shell', 'am', 'force-stop', pkg])
        _run_adb_best_effort(['shell', 'input', 'keyevent', 'KEYCODE_HOME'])


def setup_android_receiver():
    """Verifies the ADB receiver, prepares the screen, and binds reverse."""
    verify_android_device()

    logging.info("Attempting to get ADB root...")
    _run_adb_best_effort(['root'], timeout=10)

    logging.info("Waking up device and setting max brightness...")
    _run_adb_best_effort(['shell', 'input', 'keyevent', 'KEYCODE_WAKEUP'])
    dismiss_android_system_dialogs()
    _run_adb_best_effort(
        ['shell', 'settings', 'put', 'system', 'screen_brightness', '255']
    )
    _run_adb_best_effort(
        [
            'shell',
            'pm',
            'grant',
            'com.android.chrome',
            'android.permission.POST_NOTIFICATIONS',
        ]
    )
    _run_adb_best_effort(
        ['shell', 'rm', '-f', '/data/local/tmp/*.perfetto-trace']
    )

    try:
        reverse_res = subprocess.run(
            [ADB_PATH, 'reverse', f'tcp:{SERVER_PORT}', f'tcp:{SERVER_PORT}'],
            capture_output=True,
            text=True,
            check=False,
            timeout=10,
        )
    except (subprocess.SubprocessError, OSError) as e:
        raise remote_transport.RemoteDeviceError(
            f'Failed to establish ADB reverse tunnel on port {SERVER_PORT}: '
            f'{e}. {remote_transport.INFRA_FAILURE_NOTE}'
        ) from e
    if reverse_res.returncode != 0:
        detail = (
            reverse_res.stderr or reverse_res.stdout or ''
        ).strip() or f'rc={reverse_res.returncode}'
        raise remote_transport.RemoteDeviceError(
            f'Failed to establish ADB reverse tunnel on port {SERVER_PORT} '
            f'({detail}). {remote_transport.INFRA_FAILURE_NOTE}'
        )
    logging.info("USB data bridge established on port %d.", SERVER_PORT)


def configure_android_chrome():
    """Applies developer bypass settings and flags to Chrome on Android."""
    logging.info("Applying official Chrome Android bypass sequence...")
    _run_adb_best_effort(
        ['shell', 'pm', 'clear', 'com.android.chrome'], timeout=10
    )
    _run_adb_best_effort(
        ['shell', 'am', 'set-debug-app', '--persistent', 'com.android.chrome'],
        timeout=10,
    )
    flags = " ".join(
        [
            "chrome",
            "--disable-fre",
            "--no-default-browser-check",
            "--no-first-run",
            "--autoplay-policy=no-user-gesture-required",
        ]
    )
    _run_adb_best_effort(
        [
            'shell',
            f'echo "{flags}" > /data/local/tmp/chrome-command-line',
        ]
    )


def install_chrome_on_android(version):
    """Downloads matching Chrome APKs from GCS and installs them on device.

    Returns:
        True if APKs downloaded and installed cleanly, False otherwise.
    """
    logging.info("Attempting to sync Android Chrome to version: %s", version)

    # Locate repo-local gsutil (usually in third_party/catapult).
    gsutil_locations = [
        os.path.join(
            common.REPO_ROOT,
            'third_party',
            'catapult',
            'third_party',
            'gsutil',
            'gsutil',
        ),
        os.path.join(
            os.path.dirname(__file__),
            '..',
            '..',
            '..',
            '..',
            'third_party',
            'catapult',
            'third_party',
            'gsutil',
            'gsutil',
        ),
        'gsutil',
    ]

    gsutil_path = 'gsutil'
    for loc in gsutil_locations:
        if os.path.exists(loc):
            gsutil_path = loc
            break

    try:
        remote_path = f"{GCS_BUCKET}/{version}/arm_64/{CHROME_APK}"
        local_path = f"/tmp/{CHROME_APK}"
        logging.info("Downloading %s using %s...", CHROME_APK, gsutil_path)
        subprocess.run(
            [gsutil_path, "cp", remote_path, local_path],
            check=True,
            timeout=120,
        )

        logging.info("Installing %s to device...", CHROME_APK)
        subprocess.run(
            [ADB_PATH, "install", "-r", "-d", local_path],
            check=True,
            timeout=120,
        )

        logging.info("Successfully updated Android Chrome to %s.", version)
        return True
    except (subprocess.SubprocessError, OSError) as e:
        logging.error(
            "Failed to update Android Chrome: %s. "
            "Proceeding with on-board version.",
            e,
        )
        return False


def start_tab_mirroring(driver, receiver: str, max_retries: int = 15) -> None:
    """Starts tab mirroring to a Cast receiver via CDP with retries."""
    if not receiver:
        raise ValueError(
            '--receiver must be set when using --receiver-type=cast.'
        )
    for attempt in range(1, max_retries + 1):
        try:
            driver.execute_cdp_cmd(
                'Cast.startTabMirroring', {'sinkName': receiver}
            )
            logging.info(
                "'Cast.startTabMirroring' command sent to %s.", receiver
            )
            return
        except common.WEBDRIVER_ERRORS as e:
            logging.warning(
                'Attempt %d failed to start mirroring to %s: %s. Retrying...',
                attempt,
                receiver,
                e,
                exc_info=False,
            )
            if attempt < max_retries:
                time.sleep(1)

    raise RuntimeError(
        f'Failed to start tab mirroring to {receiver} after {max_retries} '
        'attempts.'
    )


def request_video_fullscreen(driver) -> None:
    """Requests fullscreen on #video via CDP with a transient user gesture."""
    res = driver.execute_cdp_cmd(
        'Runtime.evaluate',
        {
            'expression': (
                "document.getElementById('video').requestFullscreen()"
            ),
            'userGesture': True,
            'awaitPromise': True,
        },
    )
    if res and res.get('exceptionDetails'):
        raise RuntimeError(
            f"Failed to enter fullscreen: {res['exceptionDetails']}"
        )


def run_performance_test(
    video_file: str, driver: webdriver, args, is_first_run=False
):
    """
    Runs a single remoting performance test.
    """
    camera_params = camera.Parameters()
    camera_params.file = video_file.replace('.mp4', '').replace('.webm', '')
    camera_params.output_path = common.RECORDINGS_DIR
    camera_params.duration_sec = 35
    camera_params.fps = 120
    camera_params.max_frames = 1200

    original_video = os.path.join(common.server.VIDEO_DIR, video_file)

    # Start the local video player.
    driver.get(
        f'http://{common.LOCAL_HOST_IP}:'
        f'{SERVER_PORT}/remoting_video.html?file={video_file}'
    )

    # Wait for the video element to be present.
    wait = WebDriverWait(driver, 30)
    video = wait.until(ec.presence_of_element_located((By.ID, "video")))

    with (
        common.measures.time_consumption(
            video_file, 'video_perf', 'playback', 'loading'
        ),
        RepeatingLog(f'Waiting for video {video_file} to be loaded.'),
    ):
        if not _wait_js_condition(driver, video, 'readyState >= 2'):
            logging.warning(
                '%s failed to load within timeout. Skipping.', video_file
            )
            common.measures.average(
                video_file, 'video_perf', 'playback', 'failed_to_load'
            ).record(1)
            return None

    if args.receiver_type == RECEIVER_TYPE_CAST:
        # Hold playback at 0 until tab mirroring starts so the clip does not
        # finish early during the recording window.
        driver.execute_script(
            'arguments[0].pause(); arguments[0].currentTime = 0;', video
        )

    # Enable Cast discovery.
    logging.info("Enabling Cast discovery via CDP...")
    driver.execute_cdp_cmd("Cast.enable", {"presentationUrl": ""})

    # We need to patch the camera module INSIDE the child process.
    def camera_start_wrapper(params):
        import camera as camera_module
        import getpass

        _orig_run = subprocess.run
        username = getpass.getuser()
        groupname = 'video'
        logging.info(
            "Camera process starting as user: %s, group: %s",
            username,
            groupname,
        )

        def run_with_ids(args, **kwargs):
            new_args = list(args)
            for i, arg in enumerate(new_args):
                if arg == '--uid=':
                    new_args[i] = f'--uid={username}'
                if arg == '--gid=':
                    new_args[i] = f'--gid={groupname}'
            return _orig_run(new_args, **kwargs)

        camera_module.subprocess.run = run_with_ids
        try:
            return camera_module.start(params)
        finally:
            camera_module.subprocess.run = _orig_run

    # Start the Basler camera recording in a separate process.
    with common.StartProcess(camera_start_wrapper, [camera_params], False):
        logging.info("Started camera recording.")

        logging.info("Starting Sender Trace...")
        driver.execute_cdp_cmd(
            'Tracing.start',
            {
                'categories': 'cast,cast.stream,media,webrtc,gpu,blink',
                'transferMode': 'ReturnAsStream',
            },
        )

        try:
            if args.receiver_type == RECEIVER_TYPE_CAST:
                start_tab_mirroring(driver, args.receiver)
                if getattr(args, 'fullscreen', False):
                    request_video_fullscreen(driver)
                driver.execute_script(
                    'arguments[0].currentTime = 0; arguments[0].play();',
                    video,
                )
            elif args.receiver_type == 'android':
                # Re-establish the USB data bridge immediately before use.
                subprocess.run(
                    [
                        ADB_PATH,
                        'reverse',
                        f'tcp:{SERVER_PORT}',
                        f'tcp:{SERVER_PORT}',
                    ],
                    check=False,
                    timeout=10,
                )

                check_tunnels = subprocess.run(
                    [ADB_PATH, 'reverse', '--list'],
                    capture_output=True,
                    text=True,
                    check=False,
                )
                logging.info("Active ADB Tunnels: %s", check_tunnels.stdout)

                # Step 1: Launch Chrome to about:blank to prepare the window.
                logging.info("Preparing browser window...")
                subprocess.run(
                    [
                        ADB_PATH,
                        'shell',
                        'am',
                        'start',
                        '-n',
                        'com.android.chrome/com.google.android.apps.chrome.Main',
                        '-a',
                        'android.intent.action.VIEW',
                        '-d',
                        'about:blank',
                        '--ez',
                        'create_new_tab',
                        'true',
                        '--ez',
                        'no-first-run',
                        'true',
                    ],
                    check=False,
                    timeout=10,
                )

                # Step 2: Force landscape orientation BEFORE loading the video.
                logging.info("Enforcing landscape orientation...")
                subprocess.run(
                    [
                        ADB_PATH,
                        'shell',
                        'settings',
                        'put',
                        'system',
                        'user_rotation',
                        '1',
                    ],
                    check=False,
                    timeout=5,
                )

                # Step 3: Wait for the layout to settle.
                time.sleep(1)

                # Step 4: Load the actual video URL into the browser.
                remote_url = (
                    f'http://127.0.0.1:{SERVER_PORT}/'
                    f'remoting_video.html?file={video_file}'
                )
                logging.info("Loading video page into landscape browser...")
                subprocess.run(
                    [
                        ADB_PATH,
                        'shell',
                        'am',
                        'start',
                        '-n',
                        'com.android.chrome/com.google.android.apps.chrome.Main',
                        '-a',
                        'android.intent.action.VIEW',
                        '-d',
                        remote_url,
                    ],
                    check=False,
                    timeout=10,
                )

                # Step 5: Dismiss any modal (if first run) and kick reload.
                if is_first_run:
                    subprocess.run(
                        [
                            ADB_PATH,
                            'shell',
                            'input',
                            'keyevent',
                            'KEYCODE_BACK',
                        ],
                        check=False,
                        timeout=5,
                    )

                subprocess.run(
                    [ADB_PATH, 'shell', 'input', 'keyevent', 'KEYCODE_F5'],
                    check=False,
                    timeout=5,
                )

            # Playback duration.
            time.sleep(30)
        finally:
            logging.info("Stopping Sender Trace...")
            try:
                tracing_end_resp = driver.execute_cdp_cmd('Tracing.end', {})
                stream_id = tracing_end_resp.get('stream')
                if stream_id:
                    sender_trace_path = os.path.join(
                        common.TRACES_DIR,
                        f"{video_file}_sender.perfetto-trace",
                    )
                    with open(sender_trace_path, 'w', encoding='utf-8') as f:
                        while True:
                            read_resp = driver.execute_cdp_cmd(
                                'IO.read', {'handle': stream_id}
                            )
                            f.write(read_resp.get('data', ''))
                            if read_resp.get('eof'):
                                break
                    driver.execute_cdp_cmd('IO.close', {'handle': stream_id})
            except common.WEBDRIVER_ERRORS as e:
                logging.error("Failed to collect sender trace: %s", e)

            # Stop casting/playback.
            if args.receiver_type == 'android':
                logging.info("Stopping playback on device...")
                subprocess.run(
                    [
                        ADB_PATH,
                        'shell',
                        'am',
                        'force-stop',
                        'com.android.chrome',
                    ],
                    check=False,
                    timeout=5,
                )
            else:
                try:
                    driver.execute_cdp_cmd(
                        "Cast.stopCasting", {"sinkName": args.receiver}
                    )
                    time.sleep(CAST_TEARDOWN_SETTLE_SEC)
                except common.WEBDRIVER_ERRORS as e:
                    logging.warning("Failed to stop casting: %s", e)

    logging.info("Recording finished. Analyzing video...")

    # Analyze the camera recording output.
    results = common.video_analyzer.from_original_video(
        camera_params.video_file, original_video
    )

    if not results:
        raise RuntimeError("Missing video analyzer results.")

    def record(key: str) -> None:
        value = results.get(key, common.FAIL_CODE)
        # Upload with the test results, like the Cast test and PSNR/SSIM, so
        # the lab dashboards see remoting quality on every sender.
        common.measures.average(video_file, 'video_perf', key).record(value)
        if FUCHSIA_INFRA_AVAILABLE:
            monitors.average(video_file, 'playback', key).record(value)

    for metric in common.METRICS:
        record(metric)

    common.calculate_psnr_ssim(
        video_file, camera_params.video_file, original_video
    )

    # Explicitly log the results to the console.
    logging.warning('Video analysis result of %s: %s', video_file, results)

    # Clean up trace/info file.
    if os.path.exists(camera_params.info_file):
        shutil.move(camera_params.info_file, LOG_DIR)

    return None


def run_video_case(video_name, driver, args, chrome_version, is_first_run):
    """Remotes one video, dumping the sender logs if it fails."""
    rec_proc = None
    try:
        rec_proc = run_performance_test(
            video_name, driver, args, is_first_run=is_first_run
        )
    except Exception:
        logging.exception("Error during video %s test", video_name)
        common.dump_remote_logs(args)
        raise
    finally:
        common.teardown_recording_process(rec_proc)


def main():
    """
    Runs the performance testing suite for all videos.

    Shared setup and each video are reported as test cases, so a failed run
    names the step that failed and why.
    """
    logging.getLogger().setLevel(logging.INFO)
    reporter = test_results.TestReporter.from_argv()
    with reporter:
        return _run_tests(reporter)


def _run_tests(reporter):
    """Sets up the sender and receiver, then runs and reports each video."""
    parser = argparse.ArgumentParser(
        description="Performance test for media remoted to a device.",
    )
    parser.add_argument('--username', help='Sender device username.')
    parser.add_argument(
        '--sender',
        default='localhost',
        help='Sender device IP (default: localhost for NUC).',
    )
    parser.add_argument('--receiver', help='Receiver device sink name.')
    parser.add_argument(
        '--receiver-type',
        choices=['android', RECEIVER_TYPE_CAST, RECEIVER_TYPE_FUCHSIA],
        default='android',
        help='Type of receiver device.',
    )
    parser.add_argument(
        '--fullscreen',
        action='store_true',
        help=(
            'Request fullscreen on the sender video element during Cast '
            'remoting runs.'
        ),
    )
    parser.add_argument(
        '--chrome-version', default=None, help='Chrome version to use.'
    )
    parser.add_argument(
        '--sender-os', default='linux', help='OS of the sender device.'
    )
    args, _ = parser.parse_known_args()
    cv = args.chrome_version

    # If receiver is RECEIVER_TYPE_FUCHSIA, default receiver-type to it.
    if args.receiver == RECEIVER_TYPE_FUCHSIA and not any(
        arg.startswith('--receiver-type') for arg in sys.argv
    ):
        args.receiver_type = RECEIVER_TYPE_FUCHSIA

    if args.receiver_type == RECEIVER_TYPE_CAST and not args.receiver:
        parser.error('--receiver is required when --receiver-type=cast.')

    if args.receiver_type == RECEIVER_TYPE_FUCHSIA:
        # TODO(b/502641691): Add support for OpenScreen remoting test cases.
        # This early-exit logic keeps the Fuchsia hosts from entering bad states
        # by running failing code.
        logging.info("Fuchsia tests are currently rigged to pass.")
        for video in common.VIDEOS:
            reporter.skip(
                video['name'],
                "OpenScreen remoting is not yet supported on Fuchsia "
                "(b/502641691).",
            )
        return 0

    common.reset_output_dirs()

    driver = None
    tunnel_proc = None
    actual_version = None

    reporter.plan(
        [test_results.SETUP_CASE] + [video['name'] for video in common.VIDEOS]
    )

    try:
        with reporter.case(test_results.SETUP_CASE):
            if args.receiver_type == 'android':
                setup_android_receiver()

            driver, tunnel_proc, actual_version = setup_test_environment(
                args, cv
            )

            if args.receiver_type == 'android':
                # Sync the receiver Chrome version to match the sender when
                # available, and always apply the developer bypass flags.
                install_chrome_on_android(actual_version)
                configure_android_chrome()

        for i, video in enumerate(common.VIDEOS):
            logging.info("Starting test for video: %s", video['name'])
            with reporter.case(video['name']):
                # Pass is_first_run for the first video to trigger UI cleanup.
                run_video_case(
                    video['name'],
                    driver,
                    args,
                    actual_version,
                    is_first_run=(i == 0),
                )
    except Exception:
        if FUCHSIA_INFRA_AVAILABLE:
            monitors.clear()
        raise
    finally:
        if FUCHSIA_INFRA_AVAILABLE:
            monitors.dump(LOG_DIR)
        common.teardown_test_environment(driver, tunnel_proc, args)
        common.cleanup_binaries(args, actual_version)
        # Last, since it raises if the upload fails.
        common.finalize_results(actual_version)


if __name__ == '__main__':
    with common.StartProcess(common.server.start, [SERVER_PORT], True):
        sys.exit(main())
