#!/usr/bin/env vpython3
# Copyright 2025 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Performance test suite for video casting on a Chromecast device.

This script uses Selenium and Chromedriver to automate performance tests for
video playback and casting. It sets up an SSH tunnel to a remote machine,
records the casted video using ffmpeg, and analyzes the output for metrics
like dropped frames and smoothness.
"""

import argparse
import contextlib
import logging
import os
import platform
import subprocess
import sys
import time
from typing import NamedTuple

from selenium import webdriver
from selenium.webdriver.common.by import By
from selenium.webdriver.chrome.options import Options as ChromeOptions
from selenium.webdriver.support.ui import WebDriverWait
from selenium.webdriver.support import expected_conditions as ec

import common
import cros_setup
import cros_updater
import perf_config
import remote_transport
import senders
import test_results

# Must follow common, which puts these modules on sys.path.
from repeating_log import RepeatingLog

CAST_BTN_XPATH = "//button[text()='Launch app']"
CAST_URL = (
    f"http://{common.LOCAL_HOST_IP}:{common.SERVER_PORT}/"
    "cast_starter.html?flavor=stable"
)
# This is set by the fleet team as the IP for all receiver devices.
RECEIVER_IP = "172.16.0.3:5555"
RECEIVER_TRACE_DIR = "/data/misc/perfetto-traces"

ADB_PATH = '/opt/infra-android/tools/platform-tools/adb'
if not os.path.exists(ADB_PATH):
    ADB_PATH = 'adb'

CHROME_OPTIONS = [
    # Redirects logging output to file.
    "--enable-logging",
    # Allows casting to devices with public IPs, which is necessary for our
    # current lab setup.
    "--media-router-cast-allow-all-ips",
    # Sets the default verbose logging level to 1.
    "--v=1",
    # Verbose levels for routing, casting, mirroring, and openscreen.
    "--vmodule=media_router*=3,discovery_mdns*=3,*cast*=3,"
    "webrtc_logging*=3,*mirroring*=3,*openscreen*=3",
    # Force-enable stats collection loop, RTCP reporting, and 60fps streaming.
    "--enable-features=EnableRtcpReporting,CastStreaming60fps",
    # Disable features that trigger blank-password Windows logon checks.
    f"--disable-features={','.join(common.CHROME_DISABLED_FEATURES)}",
    # Skips the first-run experience modal.
    "--no-first-run",
    # Prevents the "Set as default browser" prompt from appearing.
    "--no-default-browser-check",
    # Launches Chrome in fullscreen mode to prevent scrollbar clipping.
    "--start-fullscreen",
    # Enables WebRTC event logging extensions.
    "--enable-webrtc-event-logging-extensions",
]

CHROME_RECEIVER_TRACE_CONFIG = (
    r'{\"included_categories\":[\"openscreen\",\"cast.stream\",\"media\"]}'
)

PERFETTO_CONFIG = f"""
buffers: {{
    size_kb: 65536
    fill_policy: DISCARD
}}
data_sources: {{
    config {{
        name: "linux.ftrace"
        ftrace_config {{
            ftrace_events: "sched/sched_switch"
            ftrace_events: "sched/sched_wakeup"
            ftrace_events: "power/cpu_frequency"
            ftrace_events: "power/cpu_idle"
        }}
    }}
}}
data_sources: {{
    config {{
        name: "android.track_event"
    }}
}}
data_sources: {{
    config {{
        name: "track_event"
        chrome_config {{
            trace_config: "{CHROME_RECEIVER_TRACE_CONFIG}"
        }}
    }}
}}
data_sources: {{
    config {{
        name: "org.chromium.trace_event"
        chrome_config {{
            trace_config: "{CHROME_RECEIVER_TRACE_CONFIG}"
        }}
    }}
}}
duration_ms: 45000
"""

# Chrome trace categories recorded on the sender. `openscreen` carries the
# Open Screen frame and flow events, `cast.stream` carries frame drops and
# transport slices, and `cast_perf_test` marks frames for this test.
SENDER_TRACE_CATEGORIES = (
    'openscreen,cast.stream,cast_perf_test,media,webrtc,gpu,blink'
)


# Receiver models whose software VP8 decoder cannot sustain 1080p60 in real
# time (for example Chromecast HD's Cortex-A35 software VP8 decoder, which
# drops ~45% of frames on 1080p60 VP8). Production Chrome negotiates hardware
# H.264 or VP9 on these devices.
SOFTWARE_VP8_30FPS_ONLY_MODELS = frozenset({'chromecast hd'})


def should_run_vp9_tests(args) -> bool:
    """Detects whether VP9 tests should be run on the sender."""
    if args.sender_os == 'win':
        sender = common.make_sender(args)
        if sender.transport.is_local:
            cpu_name = platform.processor().upper()
        else:
            sender.verify_connectivity()
            cpu_cmd = (
                'powershell -Command "(Get-CimInstance Win32_Processor).Name"'
            )
            try:
                cpu_res = sender.run(cpu_cmd)
                cpu_name = cpu_res.stdout.upper()
            except (subprocess.SubprocessError, OSError) as e:
                logging.warning("Failed to check remote CPU: %s", e)
                cpu_name = ''
        if 'RYZEN' in cpu_name:
            return False
    return True


# What the receiver logs when it drops a video stream from the OFFER.
_CODEC_REJECTED_LOG = 'Video codec not supported'


def should_run_60fps_vp8_tests(
    receiver_ip: str = RECEIVER_IP, adb_path: str = ADB_PATH
) -> bool:
    """Returns False when the ADB receiver cannot decode 1080p60 VP8."""
    try:
        res = subprocess.run(
            [
                adb_path,
                '-s',
                receiver_ip,
                'shell',
                'getprop',
                'ro.product.model',
            ],
            capture_output=True,
            text=True,
            check=False,
            timeout=5,
        )
        if res.returncode == 0:
            model = res.stdout.strip().lower()
            if model in SOFTWARE_VP8_30FPS_ONLY_MODELS:
                return False
    except (subprocess.SubprocessError, OSError) as e:
        logging.warning("Failed to query receiver model: %s", e)
    return True


class ReceiverRejectedCodecError(RuntimeError):
    """The receiver turned down the codec under test for mirroring."""


def receiver_rejected_codec(
    codec_name: str, receiver_ip: str = RECEIVER_IP, adb_path: str = ADB_PATH
) -> bool:
    """Returns True if the receiver refused `codec_name` in the OFFER.

    Older receivers (for example the MediaShell 1.52 built into Sabrina)
    support VP9 for remoting but not for mirroring. They log the refusal and
    answer with audio only, so the capture shows no video and the clip would
    otherwise fail later with missing analyzer results.
    """
    try:
        res = subprocess.run(
            [
                adb_path,
                '-s',
                receiver_ip,
                'logcat',
                '-d',
                '-e',
                _CODEC_REJECTED_LOG,
            ],
            capture_output=True,
            text=True,
            check=False,
            timeout=10,
        )
    except (subprocess.SubprocessError, OSError) as e:
        logging.warning("Failed to read receiver logcat: %s", e)
        return False
    needle = f'{_CODEC_REJECTED_LOG}: {codec_name.lower()}'
    return any(
        line.rstrip().endswith(needle) for line in res.stdout.splitlines()
    )


class SenderSession(NamedTuple):
    """What setup_test_environment started on the sender."""

    driver: object
    # The SSH tunnel process; on ChromeOS, the Crossbench platform instead.
    tunnel_proc: object
    chrome_version: str
    # Remote startup trace file. None on ChromeOS, which uses devtools_trace.
    trace_file_path: str
    # ChromeOS only: the running cros_setup.DevToolsTrace, or None.
    devtools_trace: object = None


def _sender_log_dir(sender):
    """Returns the remote directory where Chrome writes traces and logs."""
    raw_log_dir = getattr(sender, 'LOG_DIR', None)
    return raw_log_dir if isinstance(raw_log_dir, str) else sender.TMP_DIR


def setup_test_environment(
    args,
    chrome_version,
    chrome_options_list=None,
    codec_name=None,
    video_name=None,
):
    """
    Sets up the remote chromedriver and SSH tunnel for testing.

    Args:
        args: Command line arguments.
        chrome_version (str): The version of Chrome to setup.
        chrome_options_list (list): Optional list of Chrome options.
        codec_name (str): The name of the codec being tested.
        video_name (str): The name of the video being tested.

    Returns:
        SenderSession: The WebDriver, the tunnel process, the actual Chrome
            version used, and the sender's trace file path.
    """
    sender = common.make_sender(args)
    sender.verify_connectivity()
    if chrome_options_list is None:
        chrome_options_list = CHROME_OPTIONS
    log_dir = _sender_log_dir(sender)

    if args.sender_os == 'cros':
        chrome_options_list = list(chrome_options_list)
        video_key = f"{codec_name}_{video_name}" if video_name else codec_name
        log_file_path = f'{log_dir}/chrome_debug_{video_key}.log'
        # No --trace-startup flags: autologin.py forces
        # --trace-startup-owner=devtools, so Chrome would never write the
        # file. The trace is recorded over DevTools instead.
        chrome_options_list.append(f'--log-file={log_file_path}')
        driver, cb_platform, actual_version = common.setup_cros_environment(
            args, chrome_version, chrome_options_list
        )
        devtools_trace = _start_cros_trace(cb_platform)
        try:
            enable_tab_mirroring(driver)
        except BaseException:
            # No session is returned, so nothing else would release the
            # trace's websocket and port forward.
            if devtools_trace:
                devtools_trace.close()
            raise
        return SenderSession(
            driver, cb_platform, actual_version, None, devtools_trace
        )

    sender.terminate_chromedriver()
    remote_app_path, actual_version = sender.install_chrome(chrome_version)
    sender.wait_for_chromedriver()
    tunnel_proc = sender.start_tunnel()

    chrome_options = ChromeOptions()

    # Enable native Chrome tracing to file for the entire session.
    video_key = f"{codec_name}_{video_name}" if video_name else codec_name
    trace_file_path = f'{log_dir}/{video_key}_sender.perfetto-trace'
    chrome_options.add_argument(f'--trace-startup={SENDER_TRACE_CATEGORIES}')
    chrome_options.add_argument(f'--trace-startup-file={trace_file_path}')
    chrome_options.add_argument(
        '--trace-startup-record-mode=record-continuously'
    )
    chrome_options.add_argument('--trace-startup-duration=45')

    for option in chrome_options_list:
        chrome_options.add_argument(option)
    for option in sender.extra_chrome_args():
        chrome_options.add_argument(option)

    # Dynamically set the --log-file path.
    log_file_path = f'{log_dir}/chrome_debug_{video_key}.log'
    chrome_options.add_argument(f'--log-file={log_file_path}')

    binary_path = sender.chrome_binary_path(remote_app_path)
    logging.info("Setting binary_location to: %s", binary_path)
    chrome_options.binary_location = binary_path
    driver = common.connect_to_remote_driver(chrome_options)

    enable_tab_mirroring(driver)

    return SenderSession(driver, tunnel_proc, actual_version, trace_file_path)


def enable_tab_mirroring(driver):
    """
    Navigates to the CastHelloVideo page and enables Cast discovery.

    This function first loads a specific URL, waits for the 'Launch app' button
    to be clickable, clicks it, sends a CDP command to enable Cast discovery,
    and then waits for a receiver to be found.

    Args:
        driver: The Selenium WebDriver instance.
    """
    driver.get(CAST_URL)

    wait = WebDriverWait(driver, 300)
    button = wait.until(ec.element_to_be_clickable((By.XPATH, CAST_BTN_XPATH)))
    button.click()

    logging.info("Enabling Cast discovery via CDP...")
    driver.execute_cdp_cmd("Cast.enable", {"presentationUrl": ""})

    # Wait for the debug message to indicate a receiver has been found.
    logging.info("Waiting for receiver to be found...")
    wait.until(
        ec.text_to_be_present_in_element(
            (By.ID, "debugmessage"), "receiver found"
        )
    )
    logging.info("Receiver found in debug message.")


def start_tab_mirroring(driver, args):
    """
    Starts tab mirroring to a specified Cast receiver with retries.

    This function attempts to start tab mirroring to a receiver using CDP. It
    includes a retry loop to handle potential race conditions, and it will fail
    with a RuntimeError if the command does not succeed after multiple attempts.

    Args:
        driver: The Selenium WebDriver instance.
        args: The parsed command-line arguments.

    Returns:
        bool: True if tab mirroring was successfully initiated.

    Raises:
        RuntimeError: If tab mirroring fails after all retries.
    """
    max_retries = 5
    for attempt in range(1, max_retries + 1):
        try:
            driver.execute_cdp_cmd(
                "Cast.startTabMirroring", {"sinkName": args.receiver}
            )
            logging.info(
                "'Cast.startTabMirroring' command sent to %s.", args.receiver
            )
            return True
        except common.WEBDRIVER_ERRORS as e:
            logging.warning(
                "Attempt %d failed to start mirroring: %s. Retrying...",
                attempt,
                e,
                exc_info=False,
            )
            time.sleep(1)

    raise RuntimeError("Failed to start tab mirroring.")


def run_performance_test(
    video_file: str, driver: webdriver, codec_name: str, args
):
    """
    Runs a single video performance test by casting and recording the video.

    This function navigates to the video player page, enables Cast discovery,
    starts an ffmpeg recording process, initiates tab mirroring, plays a video,
    and then analyzes the recorded output for performance metrics.

    Args:
        video_file (str): The name of the video file to be tested.
        driver (webdriver.Remote): The Selenium WebDriver instance.
        codec_name (str): The mirroring codec configuration name.
        args: The parsed command-line arguments.

    Returns:
        subprocess.Popen: The Popen object for the ffmpeg recording process.
    """
    # force video output to mp4 and include the codec name
    output_file = os.path.join(
        common.RECORDINGS_DIR,
        f"{codec_name}_{video_file.replace('.webm', '.mp4')}",
    )
    receiver_trace_remote_path = (
        f'{RECEIVER_TRACE_DIR}/{codec_name}_{video_file}.perfetto-trace'
    )
    video_key = f"{codec_name}_{video_file}"

    host_recording_cmd = [
        'ffmpeg',
        # Overwrite output files without asking.
        '-y',
        # Set the input format to Video4Linux2.
        '-f',
        'video4linux2',
        # Force V4L2 capture framerate to 60fps.
        '-framerate',
        '60',
        # Set the input pixel format.
        '-input_format',
        'yuyv422',
        # Specify the input file (video device).
        '-i',
        '/dev/video0',
        # Set the size of the input buffer to help prevent dropped frames.
        '-thread_queue_size',
        '1024',
        # Set the video codec to libx264 (H.264).
        '-c:v',
        'libx264',
        # Use the ultrafast preset for real-time encoding.
        '-preset',
        'ultrafast',
        # Set the Constant Rate Factor for quality (lower is better).
        '-crf',
        '28',
        # Set the output pixel format for compatibility.
        '-pix_fmt',
        'yuv420p',
        # Set the Group of Pictures (GOP) size for better seeking.
        '-g',
        '60',
        # Set the duration of the recording.
        '-t',
        '40',
        output_file,
    ]

    wait = WebDriverWait(driver, 30)
    driver.get(
        f'http://{common.LOCAL_HOST_IP}:'
        f'{common.SERVER_PORT}/video.html?file={video_file}'
    )
    wait.until(ec.presence_of_element_located((By.ID, "video")))

    casting = False
    rec_proc_local = None
    receiver_trace_proc = None
    glances_proc = None
    if args.sender_os == 'win':
        csv_remote_path = f"C:/Users/Public/glances_{video_key}.csv"
    else:
        csv_remote_path = f"/tmp/glances_{video_key}.csv"
    csv_local_path = os.path.join(common.TRACES_DIR, f"glances_{video_key}.csv")
    try:
        glances_proc = common.start_glances_monitoring(args, csv_remote_path)
        # Returned to the caller, which stops it after recording.
        # pylint: disable-next=consider-using-with
        rec_proc_local = subprocess.Popen(
            host_recording_cmd,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )

        logging.info(
            "ffmpeg recording process started. Waiting for 'Stream "
            "mapping:' confirmation..."
        )

        while True:
            line = rec_proc_local.stderr.readline()
            if not line:
                raise RuntimeError("ffmpeg process exited before starting.")
            line = line.strip()
            logging.info("FFMPEG STARTUP: %s", line)
            if "Stream mapping:" in line:
                logging.info("Started recording.")
                break

        # Start this clip's receiver log fresh, so the codec check below
        # never matches a rejection left over from an earlier clip or an
        # aborted run.
        try:
            subprocess.run(
                [ADB_PATH, '-s', RECEIVER_IP, 'logcat', '-c'],
                check=False,
                timeout=10,
            )
        except (subprocess.SubprocessError, OSError) as e:
            logging.warning("Failed to clear receiver logcat: %s", e)

        logging.info("Starting Receiver Perfetto trace via ADB...")
        try:
            # Pre-clean the remote trace path to ensure fresh data.
            subprocess.run(
                [
                    ADB_PATH,
                    '-s',
                    RECEIVER_IP,
                    'shell',
                    'rm',
                    '-f',
                    receiver_trace_remote_path,
                ],
                check=False,
                timeout=5,
            )
            # Collected in the finally block below.
            # pylint: disable-next=consider-using-with
            receiver_trace_proc = subprocess.Popen(
                [
                    ADB_PATH,
                    '-s',
                    RECEIVER_IP,
                    'shell',
                    'perfetto',
                    '-c',
                    '-',
                    '--txt',
                    '-o',
                    receiver_trace_remote_path,
                ],
                stdin=subprocess.PIPE,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
            )
            receiver_trace_proc.stdin.write(PERFETTO_CONFIG)
            receiver_trace_proc.stdin.close()
        except (subprocess.SubprocessError, OSError) as e:
            logging.error("Failed to start receiver trace: %s", e)

        casting = start_tab_mirroring(driver, args)

        def _wait_js_condition(driver, element, condition: str) -> bool:
            """Waits a condition on the element once a second for at most 30
            seconds, returns True if the condition met."""
            start = time.time()
            while not driver.execute_script(
                f'return arguments[0].{condition};', element
            ):
                if time.time() - start >= 30:
                    return False
                time.sleep(1)
            return True

        video = driver.find_element(By.ID, 'video')

        with (
            common.measures.time_consumption(
                video_file, 'video_perf', 'playback', 'loading'
            ),
            RepeatingLog(f'Waiting for video {video_file} to be loaded.'),
        ):
            if not _wait_js_condition(driver, video, 'readyState >= 2'):
                # Capture video element state for better root-causing.
                v_state = driver.execute_script(
                    "return { "
                    "  error: arguments[0].error ? "
                    "arguments[0].error.code : 'none', "
                    "  networkState: arguments[0].networkState, "
                    "  readyState: arguments[0].readyState, "
                    "  src: arguments[0].src "
                    "}",
                    video,
                )
                logging.warning(
                    '%s failed to load within timeout. Skipping. State: %s',
                    video_file,
                    v_state,
                )
                common.measures.average(
                    video_key, 'video_perf', 'playback', 'failed_to_load'
                ).record(1)
                # Gracefully stop the recording process since we're skipping.
                rec_proc_local.terminate()
                rec_proc_local.wait()
                return None

        # Let the WebRTC pipeline stabilize and adjust its bitrate before
        # we start playback. This minimizes startup frame drops.
        logging.info("Sleeping 2.5s to let mirroring stabilize...")
        time.sleep(2.5)

        video.click()
        logging.info("Started playing video.")

        logging.info(
            "Casting for 30 seconds (script will then stop casting and quit)..."
        )
        time.sleep(30)

        rec_proc_local.communicate()
        logging.info("recording finished.")

        # Checked after the recording rather than at session start: slower
        # senders can take several seconds to send the OFFER. This still
        # skips the long video analyzer wait on a recording with no video.
        if receiver_rejected_codec(codec_name):
            raise ReceiverRejectedCodecError(
                f"Receiver does not support {codec_name} for mirroring."
            )

        results = common.video_analyzer.from_original_video(
            output_file, f"/usr/local/cipd/videostack_videos_30s/{video_file}"
        )
        if not results:
            raise RuntimeError(
                "Missing video analyzer results. See log for further details."
            )

        def record(key: str) -> None:
            # If the video_analyzer does not generate any result, treat it as an
            # error and use the default value to filter them out instead of
            # failing the tests.
            common.measures.average(video_key, 'video_perf', key).record(
                results.get(key, common.FAIL_CODE)
            )

        for metric in common.METRICS:
            record(metric)

        original_video = f"/usr/local/cipd/videostack_videos_30s/{video_file}"
        common.calculate_psnr_ssim(video_key, output_file, original_video)

        logging.warning('Video analysis result of %s: %s', video_file, results)
    finally:
        if driver and casting and args.receiver:
            logging.info('Attempting to stop casting to "%s"...', args.receiver)
            try:
                driver.execute_cdp_cmd(
                    "Cast.stopCasting", {"sinkName": args.receiver}
                )
                logging.info("'Cast.stopCasting' command sent.")
                casting = False
                # Wait for the sink to disconnect for stable logging.
                time.sleep(10)
            except common.WEBDRIVER_ERRORS as e:
                logging.error("Error stopping cast: %s", e)

        # Collect the Receiver Trace
        try:
            if receiver_trace_proc:
                logging.info("Waiting for Receiver Perfetto trace to finish...")
                try:
                    # Perfetto runs for 40 seconds. We've slept for 30s +
                    # some overhead, so it should finish within 25s.
                    receiver_trace_proc.wait(timeout=25)
                    logging.info("Receiver Perfetto trace finished.")
                    stdout_data = receiver_trace_proc.stdout.read()
                    stderr_data = receiver_trace_proc.stderr.read()
                    if receiver_trace_proc.returncode != 0:
                        logging.error(
                            "Receiver Perfetto trace failed with code %d. "
                            "Stderr: %s",
                            receiver_trace_proc.returncode,
                            stderr_data,
                        )
                except subprocess.TimeoutExpired:
                    logging.warning(
                        "Receiver Perfetto trace did not finish within "
                        "timeout. Terminating..."
                    )
                    receiver_trace_proc.terminate()
                    receiver_trace_proc.wait()
                    stdout_data = receiver_trace_proc.stdout.read()  # noqa: F841
                    stderr_data = receiver_trace_proc.stderr.read()
                    logging.error(
                        "Receiver Perfetto trace timed out. Stderr: %s",
                        stderr_data,
                    )

                logging.info("Collecting Receiver Trace...")
                receiver_trace_local_path = os.path.join(
                    common.TRACES_DIR, f"{video_key}_receiver.perfetto-trace"
                )
                subprocess.run(
                    [
                        ADB_PATH,
                        '-s',
                        RECEIVER_IP,
                        'pull',
                        receiver_trace_remote_path,
                        receiver_trace_local_path,
                    ],
                    check=False,
                    timeout=30,
                )
        except (subprocess.SubprocessError, OSError) as e:
            logging.error("Failed to collect receiver trace: %s", e)

        # Collect Receiver Logcat
        try:
            logging.info("Collecting Receiver Logcat...")
            logcat_path = os.path.join(
                common.TRACES_DIR, f"{video_key}_receiver_logcat.txt"
            )
            with open(logcat_path, 'w', encoding='utf-8') as f:
                subprocess.run(
                    [ADB_PATH, '-s', RECEIVER_IP, 'logcat', '-d'],
                    stdout=f,
                    check=False,
                    timeout=30,
                )
            subprocess.run(
                [ADB_PATH, '-s', RECEIVER_IP, 'logcat', '-c'],
                check=False,
                timeout=30,
            )
        except (subprocess.SubprocessError, OSError) as e:
            logging.error("Failed to collect receiver logcat: %s", e)

        # Collect the Sender Chrome Log
        try:
            logging.info("Collecting Sender Chrome Log...")
            sender = common.make_sender(args)
            log_dir = _sender_log_dir(sender)
            log_file_path = f'{log_dir}/chrome_debug_{video_key}.log'
            sender_log_local_path = os.path.join(
                common.TRACES_DIR, f"{video_key}_chrome_debug.log"
            )
            try:
                sender.copy_from(
                    log_file_path, sender_log_local_path, timeout=30
                )
            finally:
                # pylint: disable-next=protected-access
                sender.run(sender._remove_file_command(log_file_path))
        except (
            common.RemoteDeviceError,
            subprocess.SubprocessError,
            OSError,
        ) as e:
            logging.error("Failed to collect sender log: %s", e)

        if glances_proc:
            try:
                common.stop_glances_monitoring(
                    args, glances_proc, csv_remote_path, csv_local_path
                )
                common.parse_glances_csv_and_record(
                    video_key, csv_local_path, args.sender_os
                )
            except (subprocess.SubprocessError, OSError) as e:
                logging.error(
                    "Failed to stop or parse glances monitoring: %s", e
                )
    return rec_proc_local


def run_video_case(args, session, codec_name, video_name, case):
    """Mirrors one video, then tears down `session` and pulls its trace.

    Args:
        session: The SenderSession from setup_test_environment().
        case: The test_results case handle, used to report a skip.

    Returns:
        The skip reason if the receiver refused the codec, so the caller can
        skip the codec's other clips, or None.
    """
    try:
        logging.info("Starting test for video: %s", video_name)
        rec_proc = None
        try:
            rec_proc = run_performance_test(
                video_name, session.driver, codec_name, args
            )
            if rec_proc is None:
                logging.warning("Video %s was skipped.", video_name)
                case.skip(
                    "Video did not load on the sender within the timeout."
                )
        except ReceiverRejectedCodecError as e:
            logging.warning("Skipping %s: %s", video_name, e)
            case.skip(str(e))
            return str(e)
        except Exception:
            logging.exception("Error during video %s test", video_name)
            common.dump_remote_logs(args)
            raise
        finally:
            common.teardown_recording_process(rec_proc)
    finally:
        # Before teardown, which stops Chrome on the DUT.
        if session.devtools_trace:
            save_cros_trace(session.devtools_trace, codec_name, video_name)
        if session.driver or session.tunnel_proc:
            common.teardown_test_environment(
                session.driver, session.tunnel_proc, args
            )
        if session.chrome_version and session.trace_file_path:
            collect_sender_trace(
                args, codec_name, video_name, session.trace_file_path
            )
    return None


def _start_cros_trace(cb_platform):
    """Starts a DevTools trace on the DUT. Returns None if it fails."""
    trace = cros_setup.DevToolsTrace(
        cb_platform, SENDER_TRACE_CATEGORIES.split(',')
    )
    try:
        trace.start()
    # The trace is diagnostic, so never fail the test over it. Errors come
    # from Crossbench, urllib, and websocket-client, which share no base.
    except Exception as e:  # pylint: disable=broad-exception-caught
        logging.warning('Could not start the ChromeOS sender trace: %s', e)
        return None
    return trace


def save_cros_trace(devtools_trace, codec_name, video_name):
    """Ends the DevTools trace and saves it next to the receiver trace."""
    local_path = os.path.join(
        common.TRACES_DIR, f'{codec_name}_{video_name}_sender.perfetto-trace'
    )
    try:
        devtools_trace.stop(local_path)
    # See _start_cros_trace.
    except Exception as e:  # pylint: disable=broad-exception-caught
        logging.error('Failed to save the ChromeOS sender trace: %s', e)


def collect_sender_trace(args, codec_name, video_name, trace_file_path):
    """Pulls the sender Perfetto trace from the remote machine.

    Best effort: RemoteDeviceError, SubprocessError and OSError are logged,
    not raised, since this runs during teardown.
    """
    # Since the browser exited, we wait a few seconds for it to finish
    # flushing the trace file to disk.
    try:
        logging.info("Sleeping 5s to let Chrome finish flushing the trace...")
        time.sleep(5)

        logging.info("Collecting Sender Perfetto trace...")
        video_key = f"{codec_name}_{video_name}"
        sender_trace_local_path = os.path.join(
            common.TRACES_DIR,
            f"{video_key}_sender.perfetto-trace",
        )
        sender = common.make_sender(args)
        try:
            sender.copy_from(
                trace_file_path,
                sender_trace_local_path,
                timeout=60,
            )
        finally:
            # pylint: disable-next=protected-access
            sender.run(sender._remove_file_command(trace_file_path))
    except (
        common.RemoteDeviceError,
        subprocess.SubprocessError,
        OSError,
    ) as e:
        logging.error("Failed to collect sender perfetto trace: %s", e)


def main():
    """
    Runs the performance testing suite for all videos.

    This function sets up a single remote test environment (Chromedriver and SSH
    tunnel) and then iterates through a list of videos. For each video, it runs
    a performance test, logs any errors, and cleans up the video-specific
    resources (like the recording process). Finally, it tears down the shared
    test environment (Chromedriver and SSH tunnel).

    Each codec/video pair is reported as a test case, so a failed run names
    the case that failed and why.

    Returns:
        int: The exit code for the script, typically 0 for success.
    """
    logging.getLogger().setLevel(logging.INFO)
    reporter = test_results.TestReporter.from_argv()
    with reporter:
        return _run_tests(reporter)


def _case_name(codec_name, video):
    return f"{codec_name}/{video['name']}"


def pick_chrome_channel(requested, environ=None):
    """Returns the Chrome channel this run tests.

    For 'auto', each Swarming shard takes the next channel in
    perf_config.CHROME_CHANNELS, so one build with N shards per rig repeats
    every channel N / 4 times. An unsharded run tests Canary.
    """
    if requested != 'auto':
        return requested
    environ = os.environ if environ is None else environ
    try:
        shard_index = int(environ.get('GTEST_SHARD_INDEX', '0'))
    except ValueError:
        shard_index = 0
    channels = perf_config.CHROME_CHANNELS
    return channels[shard_index % len(channels)]


def resolve_chrome_build(args, environ=None):
    """Returns (Chrome version or None, channel or None) for this run.

    An explicit --chrome-version is tested as is, with no channel. ChromeOS
    senders test the Chrome in their Canary image, and their version string
    already names the image's channel, so they get no channel either.
    """
    if args.chrome_version:
        return args.chrome_version, None
    if args.sender_os == 'cros':
        return None, None
    channel = pick_chrome_channel(args.chrome_channel, environ)
    version = senders.cft_channel_version(channel)
    logging.info("Testing Chrome %s %s.", channel, version)
    return version, channel


def result_tag(chrome_version, channel):
    """Returns the results tag: the version, then the channel if known."""
    if chrome_version and channel:
        return f"{chrome_version} {channel}"
    return chrome_version


def _run_tests(reporter):
    """Runs every codec/video case, reporting each one to `reporter`."""
    parser = argparse.ArgumentParser(
        description="Performance test for media played via Chromecast.",
    )
    parser.add_argument('--username', help='Sender device username.')
    parser.add_argument('--sender', help='Sender device IP.')
    parser.add_argument('--receiver', help='Receiver device sink name.')
    parser.add_argument(
        '--chrome-version',
        default=None,
        help='Chrome for Testing version to use. Overrides --chrome-channel.',
    )
    parser.add_argument(
        '--chrome-channel',
        choices=('auto',) + perf_config.CHROME_CHANNELS,
        default='auto',
        help='Chrome channel to test. "auto" rotates through the channels '
        'across Swarming shards and tests Canary when unsharded. ChromeOS '
        'senders always test the Chrome in their Canary image.',
    )
    parser.add_argument(
        '--sender-os',
        choices=['mac', 'win', 'linux', 'cros'],
        help='OS of the sender device.',
    )
    parser.add_argument(
        '--skip-cros-update',
        action='store_true',
        help='Skip auto-updating a ChromeOS sender DUT to LATEST-main.',
    )
    args, _ = parser.parse_known_args()
    cv, channel = resolve_chrome_build(args)
    run_vp9_tests = should_run_vp9_tests(args)
    logging.info("Should run VP9 tests: %s", run_vp9_tests)

    common.reset_output_dirs()

    # Fail fast if the Chromecast receiver cannot be reached over ADB.
    common.verify_receiver_connectivity(RECEIVER_IP, ADB_PATH)
    run_60fps_vp8_tests = should_run_60fps_vp8_tests()
    logging.info("Should run 60fps VP8 tests: %s", run_60fps_vp8_tests)

    if args.sender_os == 'cros' and not args.skip_cros_update:
        # A failed update should not block the run: testing the image that is
        # already on the DUT is still useful, and the sender version is
        # recorded with the results.
        try:
            cros_updater.ensure_latest_canary(args)
        except remote_transport.RemoteDeviceError:
            raise
        except Exception:
            logging.exception(
                "ChromeOS Canary update failed for '%s'; testing the "
                "current image.",
                args.sender,
            )

    # Configure Perfetto tracing on the ADB receiver.
    try:
        # Attempt to get ADB root.
        logging.info("Attempting to get ADB root...")
        res_root = subprocess.run(
            [ADB_PATH, '-s', RECEIVER_IP, 'root'],
            capture_output=True,
            text=True,
            check=False,
            timeout=10,
        )
        if res_root.returncode != 0:
            logging.error("ADB root failed: %s", res_root.stderr.strip())

        # Reconnect after root.
        res_conn = subprocess.run(
            [ADB_PATH, 'connect', RECEIVER_IP],
            capture_output=True,
            text=True,
            check=False,
            timeout=15,
        )
        if res_conn.returncode != 0:
            logging.error("ADB reconnect failed: %s", res_conn.stderr.strip())

        # Ensure the tracing daemons are enabled and started.
        res_enable = subprocess.run(
            [
                ADB_PATH,
                '-s',
                RECEIVER_IP,
                'shell',
                'setprop',
                'persist.traced.enable',
                '1',
            ],
            capture_output=True,
            text=True,
            check=False,
            timeout=5,
        )
        if res_enable.returncode != 0:
            logging.error(
                "Failed to enable tracing daemons: %s",
                res_enable.stderr.strip(),
            )

        # Ensure the trace directory exists and is writable.
        res_mkdir = subprocess.run(
            [
                ADB_PATH,
                '-s',
                RECEIVER_IP,
                'shell',
                'mkdir',
                '-p',
                RECEIVER_TRACE_DIR,
            ],
            capture_output=True,
            text=True,
            check=False,
            timeout=5,
        )
        if res_mkdir.returncode != 0:
            logging.error(
                "Failed to create trace directory: %s", res_mkdir.stderr.strip()
            )

        res_chmod = subprocess.run(
            [
                ADB_PATH,
                '-s',
                RECEIVER_IP,
                'shell',
                'chmod',
                '777',
                RECEIVER_TRACE_DIR,
            ],
            capture_output=True,
            text=True,
            check=False,
            timeout=5,
        )
        if res_chmod.returncode != 0:
            logging.error(
                "Failed to chmod trace directory: %s", res_chmod.stderr.strip()
            )

        # Restore SELinux context on the newly created directory.
        res_restorecon = subprocess.run(
            [
                ADB_PATH,
                '-s',
                RECEIVER_IP,
                'shell',
                'restorecon',
                '-R',
                RECEIVER_TRACE_DIR,
            ],
            capture_output=True,
            text=True,
            check=False,
            timeout=5,
        )
        if res_restorecon.returncode != 0:
            logging.error(
                "Failed to restorecon trace directory: %s",
                res_restorecon.stderr.strip(),
            )
    except (subprocess.SubprocessError, OSError) as e:
        logging.error(
            "Failed to setup ADB receiver: %s. "
            "Receiver traces will not be collected.",
            e,
        )

    CODECS = ['H264', 'VP8', 'VP9']
    COMMON_VIDEOS = [
        {'name': '1080p30fpsH264_foodmarket_yt_sync.mp4', 'fps': 30},
        {'name': '1080p60fpsH264_boat_yt_sync.mp4', 'fps': 60},
    ]

    CONFIGURATIONS = {}
    for codec in CODECS:
        config = {
            'enable_features': ['CastStreaming60fps'],
            # HEVC and AV1 are currently not supported by *any* receivers.
            'disable_features': [
                'CastStreamingHardwareHevc',
                'CastStreamingAv1',
            ],
            'switches': [],
            'videos': COMMON_VIDEOS,
        }

        # Isolate the competing codecs
        other_codecs = [c for c in CODECS if c != codec]

        # 2. Handle Feature Flags (VP8 and VP9 only, as H264 has none)
        if codec in ['VP8', 'VP9']:
            config['enable_features'].append(
                f'CastStreaming{codec.capitalize()}'
            )

        config['disable_features'].extend(
            [
                f'CastStreaming{c.capitalize()}'
                for c in other_codecs
                if c != 'H264'
            ]
        )

        # 3. Handle Hardware Switches
        if codec == 'H264':
            config['switches'].append(
                f'--cast-streaming-force-enable-hardware-{codec.lower()}'
            )
        else:
            config['switches'].append(
                f'--cast-streaming-force-disable-hardware-{codec.lower()}'
            )

        config['switches'].extend(
            [
                f'--cast-streaming-force-disable-hardware-{c.lower()}'
                for c in other_codecs
            ]
        )

        CONFIGURATIONS[codec] = config

    reporter.plan(
        _case_name(codec_name, video)
        for codec_name, config in CONFIGURATIONS.items()
        for video in config['videos']
    )
    # Reported up front so that they read as deliberate skips even if an
    # earlier case fails and stops the run.
    sender = common.make_sender(args)
    skip_reasons = {
        codec: sender.codec_skip_reason(codec) for codec in CONFIGURATIONS
    }
    if not run_vp9_tests:
        skip_reasons['VP9'] = "Sender or receiver does not support VP9."
    skip_reasons = {c: r for c, r in skip_reasons.items() if r}
    skipped_cases = {}
    for codec_name, reason in skip_reasons.items():
        for video in CONFIGURATIONS[codec_name]['videos']:
            skipped_cases[_case_name(codec_name, video)] = reason
    if not run_60fps_vp8_tests and 'VP8' not in skip_reasons:
        for video in CONFIGURATIONS['VP8']['videos']:
            if video['fps'] > 30:
                skipped_cases[_case_name('VP8', video)] = (
                    "Receiver software VP8 decoder cannot sustain 60fps."
                )
    for case_id, reason in skipped_cases.items():
        reporter.skip(case_id, reason)

    # A local Linux sender is a headless lab host, so it needs a virtual
    # display for Chrome. Other senders return a no-op context.
    with contextlib.ExitStack() as stack:
        try:
            stack.enter_context(sender.virtual_display())
        except (OSError, RuntimeError) as e:
            display_error = RuntimeError('Xvfb did not start on the lab host')
            display_error.__cause__ = e
            for codec_name, config in CONFIGURATIONS.items():
                for video in config['videos']:
                    case_id = _case_name(codec_name, video)
                    if case_id not in skipped_cases:
                        reporter.fail(case_id, display_error)
            raise display_error
        _run_configurations(
            args,
            cv,
            reporter,
            CONFIGURATIONS,
            skip_reasons,
            skipped_cases,
            channel=channel,
        )


def _run_configurations(
    args,
    cv,
    reporter,
    configurations,
    skip_reasons,
    skipped_cases,
    channel=None,
):
    """Runs every planned codec/video case and cleans up the sender."""
    actual_version = None
    last_version = None
    first_clip_error = None
    try:
        for codec_name, config in configurations.items():
            if codec_name in skip_reasons:
                logging.info(
                    "Skipping %s tests: %s",
                    codec_name,
                    skip_reasons[codec_name],
                )
                continue
            logging.info(
                "Starting tests for codec configuration: %s", codec_name
            )

            # Dynamically build chrome options for this configuration
            chrome_options_list = [
                opt
                for opt in CHROME_OPTIONS
                if (
                    not opt.startswith('--enable-features=')
                    and not opt.startswith('--disable-features=')
                )
            ]
            enabled_features = ['EnableRtcpReporting'] + config.get(
                'enable_features', []
            )
            chrome_options_list.append(
                f"--enable-features={','.join(enabled_features)}"
            )

            disabled_features = list(common.CHROME_DISABLED_FEATURES) + list(
                config.get('disable_features', [])
            )
            if disabled_features:
                chrome_options_list.append(
                    f"--disable-features={','.join(disabled_features)}"
                )

            for switch in config.get('switches', []):
                chrome_options_list.append(switch)

            logging.info(
                "Chrome options for %s: %s", codec_name, chrome_options_list
            )

            rejected_reason = None
            for video in config['videos']:
                case_id = _case_name(codec_name, video)
                if case_id in skipped_cases:
                    logging.info(
                        "Skipping %s: %s",
                        case_id,
                        skipped_cases[case_id],
                    )
                    continue
                # The receiver will refuse this codec for every clip.
                if rejected_reason:
                    logging.info("Skipping %s: %s", case_id, rejected_reason)
                    reporter.skip(case_id, rejected_reason)
                    continue

                # TODO(b/512198717): Enable HEVC tests on ChromeOS.
                # Currently these tests are rendering a blank white screen,
                # so we skip them to bring up the other cros tests.
                if args.sender_os == 'cros' and 'HEVC' in video['name']:
                    logging.info("Skipping HEVC on ChromeOS: %s", video['name'])
                    reporter.skip(
                        _case_name(codec_name, video),
                        "HEVC is disabled on ChromeOS (b/512198717).",
                    )
                    continue

                setup_done = False
                try:
                    with reporter.case(_case_name(codec_name, video)) as case:
                        # Reset first: setup may fail before reporting one.
                        actual_version = None
                        try:
                            session = setup_test_environment(
                                args,
                                cv,
                                chrome_options_list,
                                codec_name,
                                video['name'],
                            )
                        except Exception:
                            logging.exception(
                                "Setup failed for video %s", video['name']
                            )
                            common.dump_remote_logs(args)
                            raise
                        setup_done = True
                        actual_version = session.chrome_version
                        last_version = actual_version
                        rejected_reason = run_video_case(
                            args, session, codec_name, video['name'], case
                        )
                except common.RemoteDeviceError:
                    raise
                except Exception as e:
                    if not setup_done:
                        raise
                    # `reporter.case()` already recorded FAIL for this clip.
                    # Continue so the remaining videos still run and collect
                    # their traces, then re-raise after the loop.
                    if first_clip_error is None:
                        first_clip_error = e
        if first_clip_error is not None:
            raise first_clip_error
    finally:
        final_version = actual_version or last_version
        common.cleanup_binaries(args, final_version)
        # Last, since it raises if the upload fails.
        common.finalize_results(result_tag(final_version, channel))


if __name__ == '__main__':
    perf_config.reexec_with_crossbench_python(__file__)
    with common.StartProcess(common.server.start, [common.SERVER_PORT], True):
        sys.exit(main())
