# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Starts Chrome on a ChromeOS sender through Crossbench."""

import base64
import json
import logging
import re
import sys
import time
import urllib.request
from unittest.mock import MagicMock

from selenium.common.exceptions import WebDriverException

import perf_config
import remote_transport
import senders

# Geometry flags are handled by the Viewport, and passing them to the
# autologin launch script crashes it.
_EXCLUDED_FLAGS = [
    '--window-size',
    '--window-position',
    '--start-maximized',
    '--start-fullscreen',
]
_CROS_CHROME_PATH = "/opt/google/chrome/chrome"
_PREINSTALLED_CHROMEDRIVER = "/usr/local/chromedriver/chromedriver"
# Written by Chrome when it starts with --remote-debugging-port=0.
_DEVTOOLS_PORT_PATH = '/home/chronos/DevToolsActivePort'
_DEVTOOLS_TIMEOUT_SECS = 60
_DEVTOOLS_READ_CHUNK_BYTES = 1 << 20


def _prepare_crossbench_imports():
    """Puts Crossbench on sys.path.

    The test runs under Crossbench's own vpython spec (see
    perf_config.reexec_with_crossbench_python), so its Python version and
    dependencies are already in place.
    """
    if perf_config.CROSSBENCH_ROOT not in sys.path:
        sys.path.insert(0, perf_config.CROSSBENCH_ROOT)


def _selenium_driver(browser):
    """Returns the Selenium driver, which Crossbench only exposes privately."""
    return browser._private_driver  # pylint: disable=protected-access


def detect_milestone(cb_platform):
    """Returns the milestone (e.g. '129') of Chrome on the DUT.

    Raises:
        RuntimeError: The version could not be parsed. Falling back to the
            newest chromedriver would usually mismatch the DUT's Chrome.
    """
    version_str = cb_platform.app_version(_CROS_CHROME_PATH)
    version_match = re.search(r'(\d+)\.\d+\.\d+\.\d+', version_str)
    if not version_match:
        raise RuntimeError(
            f"Could not parse the Chrome version on ChromeOS DUT from "
            f"{version_str!r}."
        )
    milestone = version_match.group(1)
    logging.info(
        "Detected remote Chrome version: %s (milestone: %s)",
        version_match.group(0),
        milestone,
    )
    return milestone


def install_chromedriver(sender, milestone):
    """Returns a working chromedriver path on the ChromeOS DUT.

    Prefers the native ChromeOS test-image binary when present so it matches
    the DUT's shared libraries (such as avoiding linux64 X11 deps).
    """
    result = sender.run(f"{_PREINSTALLED_CHROMEDRIVER} --version")
    if result.returncode == 0:
        logging.info(
            "Using preinstalled ChromeOS chromedriver %s (%s).",
            _PREINSTALLED_CHROMEDRIVER,
            (result.stdout or "").strip(),
        )
        return _PREINSTALLED_CHROMEDRIVER
    sender.install_chrome(milestone)
    return sender.driver_path


def _crossbench_flags(chrome_options_list):
    """Converts Chrome switches to Crossbench's (name, value) flag format."""
    flags = []
    has_log_file = False
    for flag in chrome_options_list:
        if any(f in flag for f in _EXCLUDED_FLAGS):
            continue
        if flag.startswith('--log-file'):
            has_log_file = True
        if '=' in flag:
            flags.append(tuple(flag.split('=', 1)))
        else:
            flags.append(flag)

    # Force the window to launch in a maximized state.
    flags.append(("--window-state", "maximized"))
    if not has_log_file:
        flags.append(
            ('--log-file', f'{senders.CrosSender.LOG_DIR}/chrome_debug.log')
        )
    return flags


def setup_cros_environment(args, chrome_version, chrome_options_list):
    """Starts Chrome on the ChromeOS DUT and returns a Selenium driver.

    Returns:
        (Selenium driver, Crossbench platform, Chrome version string)
    """
    del chrome_version  # The DUT's own Chrome version is used instead.
    sender = senders.make_sender(args)
    sender.verify_connectivity()
    logging.info("Setting up ChromeOS environment using Crossbench.")

    _prepare_crossbench_imports()
    # pylint: disable=import-outside-toplevel
    from crossbench.plt.chromeos_ssh import ChromeOsSshPlatform
    from crossbench.plt import PLATFORM as host_platform
    from crossbench.browsers.chrome.webdriver import ChromeWebDriverChromeOsSsh
    from crossbench.browsers.settings import Settings
    from crossbench.browsers.viewport import Viewport
    # pylint: enable=import-outside-toplevel

    cb_platform = ChromeOsSshPlatform(
        host_platform,
        host=args.sender,
        port=0,
        ssh_port=22,
        ssh_user=args.username,
    )
    if getattr(sender.transport, 'using_testing_rsa', False):
        cb_platform.SSH_OPTIONS = (
            *cb_platform.SSH_OPTIONS,
            '-o',
            'PubkeyAcceptedAlgorithms=+ssh-rsa',
            '-i',
            remote_transport.get_testing_rsa_path(),
        )

    # Enable detailed logging for Crossbench to debug autologin issues.
    logging.getLogger('crossbench').setLevel(logging.DEBUG)

    # Aggressively clear any leaked sessions.
    logging.info("Purging stale Chrome processes on device...")
    cb_platform.sh("pkill", "-9", "chrome", check=False)
    # Chrome runs as `chronos` inside a private `/tmp` mount namespace and
    # `cros_browser` SELinux domain: binaries live in `/usr/local/tmp` while
    # browser startup traces and debug logs live in `/var/log/chrome`.
    log_dir = getattr(sender, 'LOG_DIR', None) or sender.TMP_DIR
    cb_platform.sh("mkdir", "-p", sender.TMP_DIR, log_dir, check=False)
    cb_platform.sh("chmod", "1777", sender.TMP_DIR, log_dir, check=False)
    time.sleep(1)

    # Use the DUT's Chrome milestone to pick a matching chromedriver.
    milestone = detect_milestone(cb_platform)
    remote_driver_path = install_chromedriver(sender, milestone)

    chrome_os_flags = _crossbench_flags(chrome_options_list)
    settings = Settings(
        flags=chrome_os_flags,
        platform=cb_platform,
        driver_path=remote_driver_path,
        viewport=Viewport.MAXIMIZED,
    )

    # We must explicitly provide the binary path on ChromeOS.
    browser = ChromeWebDriverChromeOsSsh(
        label="cros_perf_test", path=_CROS_CHROME_PATH, settings=settings
    )

    # Crossbench filters out geometry flags by default for ChromeOS in
    # '_filter_flags_for_run'. We override this behavior to ensure our flags
    # reach the launch script (autologin.py).
    browser.UNSUPPORTED_FLAGS += ("--user-data-dir",)

    def _safe_setup_window():
        # Window handles can be briefly unavailable while autologin runs.
        for _ in range(20):
            try:
                handles = _selenium_driver(browser).window_handles
                if handles:
                    _selenium_driver(browser).switch_to.window(handles[0])
                    return
            except WebDriverException as e:
                logging.debug("Window not ready yet: %s", e)
            time.sleep(0.5)
        logging.warning(
            "No browser window found; continuing without switching windows."
        )

    # Crossbench has no public hook for window setup.
    # pylint: disable-next=protected-access
    browser._setup_window = _safe_setup_window

    logging.info("Starting Crossbench Browser on ChromeOS...")
    # Crossbench's start() expects a session/run group.
    mock_session = MagicMock()
    mock_session.timing.timeout_unit = None
    mock_session.out_dir = perf_config.RECORDINGS_DIR
    # Prevent Crossbench from trying to use mock secrets for login.
    mock_session.browser.secrets.google = None

    server_port = perf_config.SERVER_PORT
    # Crossbench requires the network to be 'open' before starting the browser.
    with browser.network.open(mock_session):
        # Reverse-forward the local HTTP server so the DUT can reach it.
        logging.info(
            "Setting up reverse port forwarding for port %d...", server_port
        )
        try:
            # Clears a forward left over from an earlier run, if any.
            cb_platform.ports.stop_reverse_forward(server_port)
        # Crossbench does not document what this raises when there is none.
        except Exception as e:
            logging.debug("No stale reverse forward to stop: %s", e)
        cb_platform.ports.reverse_forward(server_port, server_port)
        logging.info("Final ChromeOS flags: %s", chrome_os_flags)
        try:
            browser.start(mock_session)
        except Exception:
            logging.error("Browser failed to start.")
            raise

    driver = _selenium_driver(browser)
    actual_version = str(browser.version)
    logging.info("Detected remote Chrome version: %s", actual_version)
    return driver, cb_platform, actual_version


def _connect_websocket(url):
    # websocket-client is in Crossbench's vpython spec, which ChromeOS runs
    # use (see perf_config.reexec_with_crossbench_python).
    import websocket  # pylint: disable=import-outside-toplevel

    # Chrome rejects DevTools websockets that send an Origin header (403)
    # unless --remote-allow-origins allows it; websocket-client sends one by
    # default.
    return websocket.create_connection(
        url, timeout=_DEVTOOLS_TIMEOUT_SECS, suppress_origin=True
    )


class DevToolsTrace:
    """Records a Chrome trace on the ChromeOS DUT over DevTools.

    autologin.py (Telemetry) always launches Chrome with
    --trace-startup-owner=devtools, so Chrome never writes a
    --trace-startup-file on ChromeOS. Instead, this forwards the DUT's
    DevTools port and runs Tracing.start and Tracing.end over CDP.
    """

    def __init__(self, cb_platform, categories, connect=_connect_websocket):
        self._platform = cb_platform
        self._categories = list(categories)
        self._connect = connect
        self._local_port = None
        self._ws = None
        self._next_id = 0
        self._events = []

    def start(self):
        """Starts tracing. Raises on failure after releasing the port."""
        try:
            remote_port = int(
                self._platform.cat(_DEVTOOLS_PORT_PATH).split()[0]
            )
            self._local_port = self._platform.ports.forward(0, remote_port)
            version_url = f'http://127.0.0.1:{self._local_port}/json/version'
            with urllib.request.urlopen(
                version_url, timeout=_DEVTOOLS_TIMEOUT_SECS
            ) as response:
                browser_url = json.load(response)['webSocketDebuggerUrl']
            # The URL names the DUT-side port; connect through the forward.
            self._ws = self._connect(
                re.sub(
                    r'^ws://[^/]+',
                    f'ws://127.0.0.1:{self._local_port}',
                    browser_url,
                )
            )
            self._call(
                'Tracing.start',
                transferMode='ReturnAsStream',
                streamFormat='proto',
                traceConfig={
                    'recordMode': 'recordContinuously',
                    'includedCategories': self._categories,
                },
            )
        except BaseException:
            self.close()
            raise
        logging.info('Started DevTools trace on ChromeOS.')

    def stop(self, local_path):
        """Ends tracing and writes the Perfetto trace to `local_path`."""
        try:
            self._call('Tracing.end')
            stream = self._wait_for_stream()
            size = 0
            with open(local_path, 'wb') as out_file:
                while True:
                    result = self._call(
                        'IO.read',
                        handle=stream,
                        size=_DEVTOOLS_READ_CHUNK_BYTES,
                    )
                    data = result.get('data', '')
                    chunk = (
                        base64.b64decode(data)
                        if result.get('base64Encoded')
                        else data.encode('utf-8')
                    )
                    out_file.write(chunk)
                    size += len(chunk)
                    if result.get('eof'):
                        break
            self._call('IO.close', handle=stream)
            logging.info(
                'Wrote %d-byte ChromeOS sender trace to %s.', size, local_path
            )
        finally:
            self.close()

    def _call(self, method, **params):
        self._next_id += 1
        call_id = self._next_id
        self._ws.send(
            json.dumps({'id': call_id, 'method': method, 'params': params})
        )
        while True:
            message = json.loads(self._ws.recv())
            if message.get('id') != call_id:
                self._events.append(message)
                continue
            if 'error' in message:
                raise RuntimeError(f'{method} failed: {message["error"]}')
            return message.get('result', {})

    def _wait_for_stream(self):
        deadline = time.monotonic() + _DEVTOOLS_TIMEOUT_SECS
        while time.monotonic() < deadline:
            for event in self._events:
                if event.get('method') == 'Tracing.tracingComplete':
                    stream = event.get('params', {}).get('stream')
                    if not stream:
                        raise RuntimeError('Tracing completed without data.')
                    return stream
            self._events.append(json.loads(self._ws.recv()))
        raise RuntimeError('Timed out waiting for Tracing.tracingComplete.')

    def close(self):
        """Releases the websocket and port forward without saving a trace.

        Safe to call more than once. Never raises, so it cannot hide the
        error that made the caller clean up.
        """
        ws, self._ws = self._ws, None
        if ws is not None:
            # The websocket client and Crossbench do not document what they
            # raise, and cleanup must not raise.
            try:
                ws.close()
            except Exception as e:
                logging.warning('Failed to close the DevTools websocket: %s', e)
        port, self._local_port = self._local_port, None
        if port is not None:
            try:
                self._platform.ports.stop_forward(port)
            except Exception as e:
                logging.warning(
                    'Failed to stop DevTools port forwarding: %s', e
                )
