# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Per-OS knowledge about the sender DUT.

Each supported --sender_os maps to one Sender subclass. make_sender() is the
only place that looks at the OS name; everything else calls Sender methods.
"""

import abc
import contextlib
import glob
import http.client
import json
import logging
import os
import platform
import select
import shutil
import subprocess
import tempfile
import time
import urllib.error
import urllib.request

import perf_config
import remote_transport
from remote_transport import INFRA_FAILURE_NOTE, RemoteDeviceError

_STATUS_URL = (
    f'http://{perf_config.LOCAL_HOST_IP}:{perf_config.CHROMEDRIVER_PORT}/status'
)
_CHROMEDRIVER_FLAGS = (
    f'--port={perf_config.CHROMEDRIVER_PORT} '
    '--disable-ipv6 --allowed-origins="*" --allowed-ips= '
    '--verbose --log-path=/tmp/chromedriver_verbose.log '
    '--enable-chrome-logs'
)
_CHROMEDRIVER_CHECK_ATTEMPTS = 15
_CHROMEDRIVER_READY_ATTEMPTS = 30

_CFT_JSON_TIMEOUT_SECS = 30
_CFT_JSON_ATTEMPTS = 3
_CFT_JSON_RETRY_DELAY_SECS = 2
CURL_DOWNLOAD_FLAGS = '-fL --retry 3 --retry-delay 2'

# The Chromecast capture is 1080p, so the mirrored tab must fill a 1080p
# window for the video analyzer to find its sync markers.
_SCREEN_WIDTH = 1920
_SCREEN_HEIGHT = 1080
_XVFB_START_TIMEOUT_SECS = 30
_XVFB_STOP_TIMEOUT_SECS = 10

WIN_REMOTE_TMP_DIR = 'C:/cft_temp'
WIN_SYSTEM32_TAR = 'C:/Windows/System32/tar.exe'

# Chrome for Testing builds stay installed between runs, one directory per
# version, so a sharded build that rotates through the Chrome channels
# downloads each version once instead of once per run. The newest few
# versions are kept: one per channel plus a spare for a version change.
CFT_CACHE_VERSIONS = 5
# The lab host's own cache when it is the sender (--sender localhost).
LOCAL_CFT_CACHE_ROOT = '/var/tmp/cft_cache'


def _fetch_cft_json(url=None):
    """Downloads and parses a Chrome for Testing JSON endpoint.

    Args:
        url: Endpoint to read. None means the known-good versions list.
    """
    url = url or perf_config.CFT_JSON_URL
    last_error = None
    for attempt in range(1, _CFT_JSON_ATTEMPTS + 1):
        try:
            with urllib.request.urlopen(
                url, timeout=_CFT_JSON_TIMEOUT_SECS
            ) as response:
                return json.loads(response.read().decode())
        except (
            urllib.error.URLError,
            http.client.HTTPException,
            OSError,
            ValueError,
        ) as e:
            last_error = e
            logging.warning(
                'CfT JSON download attempt %d/%d failed: %s',
                attempt,
                _CFT_JSON_ATTEMPTS,
                e,
            )
            if attempt < _CFT_JSON_ATTEMPTS:
                time.sleep(_CFT_JSON_RETRY_DELAY_SECS * (2 ** (attempt - 1)))
    raise RuntimeError(
        f'Failed to download Chrome for Testing JSON from '
        f'{url} after {_CFT_JSON_ATTEMPTS} attempts: '
        f'{last_error}'
    ) from last_error


def cft_channel_version(channel):
    """Returns the last known good Chrome for Testing version of a channel.

    Args:
        channel: One of perf_config.CHROME_CHANNELS, e.g. 'beta'.
    """
    if channel not in perf_config.CHROME_CHANNELS:
        raise ValueError(f'Unknown Chrome channel: {channel}')
    data = _fetch_cft_json(perf_config.CFT_CHANNELS_JSON_URL)
    try:
        return data['channels'][channel.capitalize()]['version']
    except KeyError as e:
        raise RuntimeError(
            f'Chrome for Testing has no {channel} version: {e}'
        ) from e


def download_cft_urls(platform_name, version=None):
    """Finds Chrome for Testing download URLs.

    Args:
        platform_name: CfT platform, e.g. 'mac-arm64' or 'win64'.
        version: Exact version or milestone prefix. None means the newest.

    Returns:
        (version, chrome_url, chromedriver_url)
    """
    logging.info("Downloading Chrome for Testing JSON data...")
    data = _fetch_cft_json()

    for v in reversed(data['versions']):
        # Match exact version OR the beginning of a version.
        if (
            not version
            or v['version'] == version
            or v['version'].startswith(f"{version}.")
        ):
            chrome_url = None
            driver_url = None
            for download in v['downloads']['chrome']:
                if download['platform'] == platform_name:
                    chrome_url = download['url']
            for download in v['downloads']['chromedriver']:
                if download['platform'] == platform_name:
                    driver_url = download['url']
            if chrome_url and driver_url:
                logging.info(
                    "Found URLs for version %s on platform %s",
                    v['version'],
                    platform_name,
                )
                return v['version'], chrome_url, driver_url

    raise RuntimeError(
        f"Could not find downloads for version {version} on {platform_name}"
    )


def _zip_name_and_dir(url):
    """Returns ('foo.zip', 'foo') for a URL ending in foo.zip."""
    zip_name = url.split('/')[-1]
    return zip_name, zip_name.replace('.zip', '')


class Sender(abc.ABC):
    """A machine that runs Chrome for the perf tests.

    Subclasses provide the OS-specific commands. All commands go through
    `self.transport`, so the same code works for remote and local senders.
    """

    # Value of --sender_os.
    OS_NAME = ''
    # Human-readable name for log messages.
    DISPLAY_NAME = ''
    # Where Chrome for Testing is downloaded and unzipped.
    TMP_DIR = '/tmp'
    # Where Chrome writes startup traces and debug logs. Defaults to TMP_DIR
    # when None; ChromeOS overrides this with /var/log/chrome so the chronos
    # browser process is permitted by SELinux to create and rename files.
    LOG_DIR = None
    # Maps detected arch to Chrome for Testing platform name.
    CFT_PLATFORMS = {}
    # Chrome executable or app bundle inside the unzipped CfT directory.
    CHROME_APP = 'chrome'
    # Where Chrome for Testing versions are cached between runs. Not under
    # /tmp, which the OS cleans file by file and would leave a cached build
    # half deleted.
    CFT_CACHE_ROOT = '/var/tmp/cft_cache'
    TERMINATE_CHROMEDRIVER_CMD = ''
    CHROMEDRIVER_CHECK_CMD = ''
    STATUS_CMD = ''
    GLANCES_PYTHON = 'python3'
    GLANCES_KILL_CMD = 'pkill -f glances'

    def __init__(self, transport):
        self.transport = transport
        # Set by install_chrome() to the installed chromedriver.
        self.driver_path = None

    @abc.abstractmethod
    def _detect_arch(self, probes):
        """Returns the arch ('x64', 'arm64', ...), or None/'' on failure."""

    @abc.abstractmethod
    def _detect_os_version(self, probes):
        """Returns the OS version string, or None/'' on failure."""

    @abc.abstractmethod
    def _install(self, chrome_url, driver_url, version):
        """Installs Chrome on a remote sender and returns the app path.

        Reuses the cached install of `version` when there is one.
        """

    @abc.abstractmethod
    def _console_log_command(self):
        """Returns the command that prints chromedriver's console log."""

    @abc.abstractmethod
    def _downloads_cleanup_command(self):
        """Returns the command that deletes downloaded zips."""

    @abc.abstractmethod
    def _binaries_cleanup_command(self):
        """Returns the command that deletes installed Chrome/chromedriver."""

    def run(self, command):
        """Runs `command` on the sender and returns the CompletedProcess."""
        return self.transport.run(command)

    def _run_checked(self, command, action):
        """Runs `command` and raises if it fails.

        Raises:
            SenderUnreachableError: ssh itself failed.
            RuntimeError: The command exited non-zero.
        """
        result = self.run(command)
        self.transport.raise_if_disconnected(result, action)
        if result.returncode != 0:
            raise RuntimeError(
                f"Failed {action} on sender '{self.transport.host}' "
                f"(rc={result.returncode}): "
                f"{(result.stderr or result.stdout or '').strip()}"
            )
        return result

    def _remove_file_command(self, path):
        """Returns the command that deletes `path` if it exists."""
        return f'rm -f {path}'

    def copy_from(
        self,
        remote_path,
        local_path,
        timeout=remote_transport.COPY_TIMEOUT_SECS,
    ):
        """Copies `remote_path` on the sender to `local_path` here."""
        self.transport.copy_from(remote_path, local_path, timeout=timeout)

    def verify_connectivity(self):
        """Raises RemoteDeviceError if the sender cannot run commands."""
        self.transport.verify_connectivity()

    # --- Platform detection ---

    def detect_platform(self):
        """Detects the sender's CPU arch and OS version.

        Returns:
            {'arch': str, 'os_version': str}

        Raises:
            RemoteDeviceError: A probe returned no usable value.
        """
        self.verify_connectivity()
        if self.transport.is_local:
            arch = platform.machine()
            return {
                'arch': 'x64' if arch == 'x86_64' else arch,
                'os_version': platform.release(),
            }

        arch_probes = []
        version_probes = []
        info = {
            'arch': self._detect_arch(arch_probes),
            'os_version': self._detect_os_version(version_probes),
        }
        self._raise_if_missing(
            info, {'arch': arch_probes, 'os_version': version_probes}
        )
        return info

    def _probe(self, command, probes):
        """Runs `command`, records it in `probes`, returns stripped stdout."""
        result = self.run(command)
        probes.append((command, result))
        return result.stdout.strip()

    def _raise_if_missing(self, info, probes_by_field):
        missing = []
        details = []
        for field, probes in probes_by_field.items():
            if info[field]:
                continue
            missing.append(field)
            for command, result in probes:
                details.append(
                    f'  {field} probe {command!r}: rc={result.returncode}, '
                    f'stdout={result.stdout!r}, stderr={result.stderr!r}'
                )
        if not missing:
            return
        raise RemoteDeviceError(
            f"Could not detect {' and '.join(missing)} of sender "
            f"'{self.transport.host}' (sender_os={self.OS_NAME}). "
            f"{INFRA_FAILURE_NOTE}\n" + '\n'.join(details)
        )

    # --- chromedriver lifecycle ---

    def terminate_chromedriver(self):
        """Kills chromedriver and Chrome, and waits for them to exit."""
        self.verify_connectivity()
        logging.info("Attempting to terminate old chromedriver processes...")
        result = self.run(self.TERMINATE_CHROMEDRIVER_CMD)
        self.transport.raise_if_disconnected(result, 'terminating chromedriver')

        for _ in range(_CHROMEDRIVER_CHECK_ATTEMPTS):
            result = self.run(self.CHROMEDRIVER_CHECK_CMD)
            # grep/pgrep exit 1 when nothing matches, which is the expected
            # result here. Only 255 means ssh itself failed.
            self.transport.raise_if_disconnected(
                result, 'checking for chromedriver'
            )
            if not result.stdout.strip():
                logging.info("Old chromedriver processes confirmed gone.")
                return
            logging.info("Old chromedriver processes still present, waiting...")
            time.sleep(1)
        raise RuntimeError(
            "Chromedriver processes lingered after kill attempts."
        )

    def wait_for_chromedriver(self):
        """Polls chromedriver's /status until it answers 200."""
        logging.info("Starting Chromedriver status check...")
        for i in range(_CHROMEDRIVER_READY_ATTEMPTS):
            try:
                result = self.run(self.STATUS_CMD)
            except subprocess.TimeoutExpired:
                logging.warning("Status check timed out. Retrying...")
            else:
                self.transport.raise_if_disconnected(
                    result, 'checking chromedriver'
                )
                stdout = result.stdout.strip()
                if result.returncode == 0 and stdout == '200':
                    logging.info("Chromedriver is ready.")
                    return
                logging.warning(
                    "Attempt %d failed. Chromedriver not ready. "
                    "Return code: %d, stdout: '%s', stderr: '%s'",
                    i + 1,
                    result.returncode,
                    stdout,
                    result.stderr.strip(),
                )
            time.sleep(2)

        logging.error("Chromedriver failed to start.")
        self.dump_console_logs()
        raise RuntimeError(
            "Chromedriver still not ready after multiple attempts."
        )

    def dump_console_logs(self):
        """Logs chromedriver's console output from the sender."""
        logging.error("Dumping remote console logs:")
        result = self.run(self._console_log_command())
        if result.stdout.strip() or result.stderr.strip():
            logging.error(
                "REMOTE CONSOLE LOG:\nSTDOUT: %s\nSTDERR: %s",
                result.stdout,
                result.stderr,
            )

    def start_tunnel(self):
        """Forwards chromedriver to this host and the test server back.

        Returns:
            The tunnel process, or None for a local sender.
        """
        return self.transport.open_tunnel(
            perf_config.CHROMEDRIVER_PORT, perf_config.SERVER_PORT
        )

    # --- Chrome install ---

    def install_chrome(self, chrome_version):
        """Installs Chrome for Testing and starts a matching chromedriver.

        Args:
            chrome_version: Exact version or milestone. None means newest.

        Returns:
            (path to the installed Chrome app, actual Chrome version)
        """
        self.verify_connectivity()
        info = self.detect_platform()
        logging.info("Detected remote info: %s", info)
        arch = info['arch']
        if arch not in self.CFT_PLATFORMS:
            raise NotImplementedError(
                f"Unsupported OS/Arch: {self.OS_NAME}/{arch}"
            )

        actual_version, chrome_url, driver_url = download_cft_urls(
            self.CFT_PLATFORMS[arch], chrome_version
        )
        if self.transport.is_local:
            app_path = self._install_locally(
                chrome_url, driver_url, actual_version
            )
            return app_path, actual_version

        app_path = self._install(chrome_url, driver_url, actual_version)
        logging.info("Finished chromedriver setup attempt.")
        return app_path, actual_version

    def chrome_binary_path(self, app_path):
        """Returns the Chrome executable to launch for `app_path`.

        This is what ChromeOptions.binary_location should be set to.
        """
        return app_path

    def extra_chrome_args(self):
        """Returns Chrome switches this sender needs on top of the defaults."""
        return []

    def codec_skip_reason(self, codec):
        """Returns why `codec` cannot be tested on this sender, or None."""
        del codec
        return None

    def virtual_display(self):
        """Returns a context manager that provides a display for Chrome.

        Senders with a real desktop session need nothing, so the default does
        nothing.
        """
        return contextlib.nullcontext()

    def _install_locally(self, chrome_url, driver_url, version):
        """Installs Chrome and starts chromedriver on this machine."""
        root = LOCAL_CFT_CACHE_ROOT
        base = f'{root}/{version}'
        _, chrome_dir = _zip_name_and_dir(chrome_url)
        _, driver_dir = _zip_name_and_dir(driver_url)
        app_path = f"{base}/{chrome_dir}/{self.CHROME_APP}"
        driver_path = self.driver_path = f"{base}/{driver_dir}/chromedriver"

        if os.path.exists(app_path) and os.path.exists(driver_path):
            logging.info("Using cached Chrome for Testing %s.", version)
        else:
            logging.info("Downloading Chrome for Testing %s.", version)
            subprocess.run(
                _posix_cache_download_command(
                    chrome_url, driver_url, base, unzip='unzip -q -o'
                ),
                shell=True,
                check=True,
                timeout=300,
            )
            subprocess.run(
                _posix_cache_finalize_command(base),
                shell=True,
                check=True,
                timeout=60,
            )
        subprocess.run(f'chmod +x {driver_path}', shell=True, check=True)
        _prune_local_cft_cache(root, base)
        self.transport.spawn(
            f'nohup {driver_path} {_CHROMEDRIVER_FLAGS} '
            f'> /tmp/chromedriver_console.log 2>&1 &'
        )
        logging.info("Finished local chromedriver setup.")
        return app_path

    # --- Cleanup ---

    def cleanup_downloads(self):
        """Removes downloaded zips from the sender. Never raises."""
        if self.transport.known_unreachable:
            logging.warning('Skipping remote cleanup: sender unreachable.')
            return
        self._run_cleanup(
            self._downloads_cleanup_command(), 'tmp files on remote machine'
        )

    def cleanup_binaries(self):
        """Stops chromedriver and removes old uncached Chrome installs.

        Cached versions under CFT_CACHE_ROOT are kept for the next run. Runs
        from `finally` blocks, so it never raises.
        """
        logging.info("Cleaning up Chrome/Chromedriver directories...")
        if self.transport.known_unreachable:
            logging.warning('Skipping remote cleanup: sender unreachable.')
            return

        try:
            self.terminate_chromedriver()
        except (RuntimeError, subprocess.SubprocessError, OSError) as e:
            # RuntimeError covers RemoteDeviceError and lingering processes.
            logging.warning("Error terminating processes in cleanup: %s", e)

        if self.transport.is_local:
            _remove_local_chrome_dirs()
            return

        # terminate_chromedriver may have just found the sender unreachable.
        if self.transport.known_unreachable:
            logging.warning('Skipping remote cleanup: sender unreachable.')
            return
        self._run_cleanup(
            self._binaries_cleanup_command(),
            'remote Chrome/Chromedriver directories',
        )

    def _run_cleanup(self, command, what):
        try:
            result = self.run(command)
        except (subprocess.SubprocessError, OSError) as e:
            logging.warning('Failed to clean up %s: %s', what, e)
            return
        if result.returncode == 0:
            logging.info('Cleaned up %s.', what)
        else:
            logging.warning(
                'Failed to clean up %s (rc=%d): %s',
                what,
                result.returncode,
                (result.stderr or '').strip(),
            )

    # --- Resource monitoring ---

    def start_monitoring(self, csv_remote_path):
        """Starts glances in the background, writing CSV to the sender."""
        # Glances appends to an existing CSV file, so remove any leftover file
        # from a previously aborted or timed-out run before starting.
        self.run(self._remove_file_command(csv_remote_path))
        glances_cmd = (
            f"{self.GLANCES_PYTHON} -m glances -t 1 --export csv "
            f"--export-csv-file {csv_remote_path} --quiet"
        )
        logging.info("Starting Glances monitoring on sender...")
        return self.transport.spawn(glances_cmd)

    def stop_monitoring(self, monitor_proc, csv_remote_path, csv_local_path):
        """Stops monitoring and copies its output to `csv_local_path`."""
        logging.info("Stopping Glances/Power monitoring...")
        if monitor_proc:
            monitor_proc.terminate()
            try:
                monitor_proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                logging.warning("Monitoring process did not exit; killing it.")
                monitor_proc.kill()

        # Also kill it on the sender in case terminating ssh did not.
        try:
            self.run(self.GLANCES_KILL_CMD)
            self.copy_from(csv_remote_path, csv_local_path)
        finally:
            self.run(self._remove_file_command(csv_remote_path))


def _partial_dir(base):
    """Returns where a cache entry is built before it is renamed to `base`.

    Installs download, unzip, and fix up Chrome in here and rename it to
    `base` only as the last step, so a run that dies halfway never leaves a
    cache entry that looks complete.
    """
    return f'{base}.partial'


def _posix_cache_download_command(chrome_url, driver_url, base, unzip):
    """Returns a POSIX shell command that unzips Chrome into the partial dir."""
    chrome_zip, _ = _zip_name_and_dir(chrome_url)
    driver_zip, _ = _zip_name_and_dir(driver_url)
    partial = _partial_dir(base)
    # -f makes curl fail on HTTP errors instead of saving the error page as
    # the zip.
    return (
        f"rm -rf '{partial}' && mkdir -p '{partial}' && "
        f"curl {CURL_DOWNLOAD_FLAGS} {chrome_url} "
        f"-o '{partial}/{chrome_zip}' && "
        f"curl {CURL_DOWNLOAD_FLAGS} {driver_url} "
        f"-o '{partial}/{driver_zip}' && "
        f"{unzip} '{partial}/{chrome_zip}' -d '{partial}' && "
        f"{unzip} '{partial}/{driver_zip}' -d '{partial}' && "
        f"rm -f '{partial}/{chrome_zip}' '{partial}/{driver_zip}'"
    )


def _posix_cache_finalize_command(base):
    """Returns a POSIX shell command that publishes the partial dir."""
    return f"rm -rf '{base}' && mv '{_partial_dir(base)}' '{base}'"


def _posix_cache_prune_command(root, base):
    """Returns a command that marks `base` used and keeps the newest few."""
    return (
        f"touch '{base}' && cd '{root}' && ls -1t | "
        f"tail -n +{CFT_CACHE_VERSIONS + 1} | "
        'while read -r old; do rm -rf "$old"; done'
    )


def _prune_local_cft_cache(root, base):
    """Marks `base` used and removes all but the newest cached versions."""
    try:
        os.utime(base)
        entries = sorted(
            (os.path.join(root, name) for name in os.listdir(root)),
            key=os.path.getmtime,
            reverse=True,
        )
    except OSError as e:
        logging.warning("Failed to prune the Chrome for Testing cache: %s", e)
        return
    for path in entries[CFT_CACHE_VERSIONS:]:
        logging.info("Removing cached Chrome for Testing %s", path)
        shutil.rmtree(path, ignore_errors=True)


def _remove_local_chrome_dirs():
    tmp_dir = tempfile.gettempdir()
    for pattern in ['chrome*', 'chromedriver*']:
        for path in glob.glob(os.path.join(tmp_dir, pattern)):
            logging.info("Removing local path: %s", path)
            try:
                if os.path.isdir(path):
                    shutil.rmtree(path, ignore_errors=True)
                else:
                    os.remove(path)
            except OSError as e:
                logging.warning("Failed to remove %s: %s", path, e)
    logging.info("Cleaned up local Chrome/Chromedriver directories.")


class PosixSender(Sender):
    """Shared behavior for macOS, Linux, and ChromeOS senders."""

    UNAME = 'uname'
    CHROMEDRIVER_CHECK_CMD = 'pgrep chromedriver'
    # Match exact process names, not full command lines. `pkill -f chrome`
    # also matches the shell running this command (and, for a local sender,
    # the harness under chrome/test/), so procps versions that don't skip
    # their ancestors kill the SSH session mid-command.
    TERMINATE_CHROMEDRIVER_CMD = (
        'pkill -x chromedriver || true; pkill -x chrome || true'
    )
    STATUS_CMD = f'curl -s -o /dev/null -w "%{{http_code}}" {_STATUS_URL}'

    def _console_log_command(self):
        return (
            f'tail -n 200 {self.TMP_DIR}/chromedriver_*.log 2>/dev/null || true'
        )

    def _downloads_cleanup_command(self):
        # Through sh: macOS logs in with zsh, which fails a glob that
        # matches nothing, and the zips now unzip inside the cache instead.
        return f"sh -c 'rm -f {self.TMP_DIR}/*.zip'"

    def _binaries_cleanup_command(self):
        # Removes installs from before the cache. Through sh for the same
        # zsh reason as above; usually nothing matches now.
        return (
            f"sh -c 'rm -rf {self.TMP_DIR}/chrome* "
            f"{self.TMP_DIR}/chromedriver*'"
        )

    def _detect_arch(self, probes):
        arch = self._probe(f'{self.UNAME} -m', probes)
        return 'x64' if arch == 'x86_64' else arch

    def _install(self, chrome_url, driver_url, version):
        root = self.CFT_CACHE_ROOT
        base = f'{root}/{version}'
        _, chrome_dir = _zip_name_and_dir(chrome_url)
        _, driver_dir = _zip_name_and_dir(driver_url)
        app_path = f"{base}/{chrome_dir}/{self.CHROME_APP}"
        driver_path = self.driver_path = f"{base}/{driver_dir}/chromedriver"
        check_cmd = (
            f"{self._installed_test(app_path, driver_path)} && "
            "echo 'EXISTS' || echo 'MISSING'"
        )

        check = self.run(check_cmd)
        if check.stdout.strip() == 'EXISTS':
            logging.info(self._already_installed_message(version))
        else:
            logging.info("Downloading Chrome for Testing %s.", version)
            self._run_checked(
                _posix_cache_download_command(
                    chrome_url, driver_url, base, unzip='unzip -q -o'
                ),
                'downloading and unzipping Chrome',
            )
            # Fix up before publishing, so the cache never holds a build
            # that is still quarantined on macOS.
            partial = _partial_dir(base)
            self._after_extract(
                f'{partial}/{chrome_dir}', f'{partial}/{driver_dir}'
            )
            self._run_checked(
                _posix_cache_finalize_command(base),
                'publishing Chrome to the cache',
            )
            if self.run(check_cmd).stdout.strip() != 'EXISTS':
                raise RuntimeError(
                    f"Chrome is missing on sender '{self.transport.host}' "
                    f"after install: expected {app_path}"
                )

        self._run_cleanup(
            _posix_cache_prune_command(root, base),
            'old cached Chrome for Testing versions',
        )
        self._start_chromedriver(driver_path)
        return app_path

    def _installed_test(self, app_path, driver_path):
        return f"[ -f '{app_path}' ] && [ -f '{driver_path}' ]"

    def _already_installed_message(self, version):
        return (
            f"Using cached Chrome for Testing {version} on {self.DISPLAY_NAME}."
        )

    def _after_extract(self, chrome_dir, driver_dir):
        """Hook for OS-specific fixups after unzipping."""

    def _start_chromedriver(self, driver_path):
        self._run_checked(
            f'chmod +x {driver_path}', 'making chromedriver executable'
        )
        self.transport.spawn(
            f'nohup {driver_path} {_CHROMEDRIVER_FLAGS} '
            f'> /tmp/chromedriver_console.log 2>&1 &'
        )


class MacSender(PosixSender):
    """macOS sender."""

    OS_NAME = 'mac'
    DISPLAY_NAME = 'Mac'
    # Absolute paths avoid PATH issues in non-interactive SSH sessions.
    UNAME = '/usr/bin/uname'
    CHROME_APP = 'Google Chrome for Testing.app'
    CFT_PLATFORMS = {'arm64': 'mac-arm64', 'x64': 'mac-x64'}
    # Writable by every user and not cleaned by macOS.
    CFT_CACHE_ROOT = '/Users/Shared/cft_cache'
    CHROMEDRIVER_CHECK_CMD = 'ps aux | grep chromedriver | grep -v grep'
    TERMINATE_CHROMEDRIVER_CMD = (
        'killall chromedriver 2>/dev/null || true; '
        'killall "Google Chrome for Testing" 2>/dev/null || true'
    )

    def _detect_os_version(self, probes):
        return self._probe('/usr/bin/sw_vers -productVersion', probes)

    def chrome_binary_path(self, app_path):
        return f'{app_path}/Contents/MacOS/Google Chrome for Testing'

    def _installed_test(self, app_path, driver_path):
        # The Chrome app is a bundle directory on macOS.
        return f"[ -d '{app_path}' ] && [ -f '{driver_path}' ]"

    def _after_extract(self, chrome_dir, driver_dir):
        # Clear quarantine attributes so Gatekeeper does not block launch.
        self._run_checked(
            f"xattr -cr {chrome_dir} && xattr -cr {driver_dir}",
            'clearing quarantine attributes',
        )


class LinuxSender(PosixSender):
    """Desktop Linux sender.

    With --sender localhost, the lab host itself is the sender and casts to
    its own Chromecast. The hosts are headless servers, so a local sender runs
    Chrome on a virtual display.
    """

    OS_NAME = 'linux'
    DISPLAY_NAME = 'Linux'
    CFT_PLATFORMS = {'x64': 'linux64'}

    def _detect_os_version(self, probes):
        return self._probe('uname -r', probes)

    def extra_chrome_args(self):
        if not self.transport.is_local:
            return []
        return [
            # Ubuntu 24.04 restricts unprivileged user namespaces through
            # AppArmor, so Chrome's sandbox cannot start as `chrome-bot`.
            '--no-sandbox',
            # Xvfb has no window manager, so --start-fullscreen does nothing
            # and the tab would not fill the 1080p capture.
            f'--window-size={_SCREEN_WIDTH},{_SCREEN_HEIGHT}',
            '--window-position=0,0',
        ]

    def virtual_display(self):
        if not self.transport.is_local or os.environ.get('DISPLAY'):
            return contextlib.nullcontext()
        return _xvfb_display()

    def codec_skip_reason(self, codec):
        if self.transport.is_local and codec == 'H264':
            # The H264 configuration forces hardware encode and disables the
            # other video codecs, so the offer would carry audio only.
            return 'The lab host has no hardware H.264 encoder.'
        return None


@contextlib.contextmanager
def _xvfb_display():
    """Runs Xvfb and points DISPLAY at it for as long as the context lasts.

    Xvfb picks a free display number and writes it to -displayfd once it is
    ready to accept clients.

    Raises:
        RuntimeError: Xvfb did not start.
    """
    read_fd, write_fd = os.pipe()
    try:
        proc = subprocess.Popen(  # pylint: disable=consider-using-with
            [
                'Xvfb',
                '-displayfd',
                str(write_fd),
                '-screen',
                '0',
                f'{_SCREEN_WIDTH}x{_SCREEN_HEIGHT}x24',
                '-nolisten',
                'tcp',
            ],
            pass_fds=(write_fd,),
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
    except BaseException:
        os.close(read_fd)
        raise
    finally:
        os.close(write_fd)

    old_display = os.environ.get('DISPLAY')
    try:
        with os.fdopen(read_fd) as reader:
            ready, _, _ = select.select(
                [reader], [], [], _XVFB_START_TIMEOUT_SECS
            )
            number = reader.readline().strip() if ready else ''
        if not number:
            raise RuntimeError(
                f'Xvfb did not start within {_XVFB_START_TIMEOUT_SECS}s '
                f'(exit code {proc.poll()}).'
            )
        os.environ['DISPLAY'] = f':{number}'
        logging.info('Started Xvfb on display :%s.', number)
        yield
    finally:
        if old_display is None:
            os.environ.pop('DISPLAY', None)
        else:
            os.environ['DISPLAY'] = old_display
        proc.terminate()
        try:
            proc.wait(timeout=_XVFB_STOP_TIMEOUT_SECS)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()


class CrosSender(LinuxSender):
    """ChromeOS DUT. Chrome is driven through Crossbench (see cros_setup)."""

    OS_NAME = 'cros'
    DISPLAY_NAME = 'ChromeOS'
    TMP_DIR = '/usr/local/tmp'
    LOG_DIR = '/var/log/chrome'
    # Next to TMP_DIR, on the stateful partition the DUT already uses.
    CFT_CACHE_ROOT = '/usr/local/tmp/cft_cache'
    UNAME = '/usr/bin/uname'

    def _detect_os_version(self, probes):
        return 'cros'

    def extra_chrome_args(self):
        # The DUT has its own display and sandbox.
        return []

    def codec_skip_reason(self, codec):
        del codec
        return None

    def virtual_display(self):
        return contextlib.nullcontext()

    def _installed_test(self, app_path, driver_path):
        return f"[ -f '{app_path}' ]"

    def _already_installed_message(self, version):
        return f"Using cached Chrome for Testing {version} on ChromeOS."

    def _start_chromedriver(self, driver_path):
        # Crossbench launches chromedriver itself.
        pass

    def start_monitoring(self, csv_remote_path):
        """Logs SoC package power once a second instead of using glances.

        Lab DUTs stay on AC with a full battery, so battery current reads 0.
        The Intel RAPL package energy counter measures SoC power on AC
        instead. Each line is the average power in microwatts over the last
        interval. Without RAPL nothing is logged, rather than a false 0.
        """
        self.run("rm -f /tmp/cros_power.txt")
        rapl = '/sys/class/powercap/intel-rapl:0'
        # The PID goes to /tmp/cros_power.pid so stop_monitoring can kill it.
        cros_cmd = (
            "sh -c 'echo $$ > /tmp/cros_power.pid; "
            f"E={rapl}/energy_uj; [ -r $E ] || exit 0; "
            f"M=$(cat {rapl}/max_energy_range_uj); "
            "pe=$(cat $E); pt=$(date +%s%N); "
            "while sleep 1; do "
            "e=$(cat $E); t=$(date +%s%N); d=$((e - pe)); "
            "[ $d -lt 0 ] && d=$((d + M)); "
            "echo $((d * 1000000000 / (t - pt))) >> /tmp/cros_power.txt; "
            "pe=$e; pt=$t; done'"
        )
        logging.info("Starting ChromeOS SoC power monitoring in background...")
        return self.transport.spawn(cros_cmd)

    def stop_monitoring(self, monitor_proc, csv_remote_path, csv_local_path):
        logging.info("Stopping Glances/Power monitoring...")
        remote_log = "/tmp/cros_power.txt"
        try:
            self.run(
                "if [ -f /tmp/cros_power.pid ]; then "
                "kill -9 $(cat /tmp/cros_power.pid) 2>/dev/null || true; "
                "rm -f /tmp/cros_power.pid; "
                "fi"
            )
            self.copy_from(remote_log, csv_local_path)
        finally:
            self.run(f"rm -f {remote_log}")


class WindowsSender(Sender):
    """Windows sender. Commands are wrapped in PowerShell."""

    OS_NAME = 'win'
    DISPLAY_NAME = 'Windows'
    TMP_DIR = WIN_REMOTE_TMP_DIR
    CFT_CACHE_ROOT = f'{WIN_REMOTE_TMP_DIR}/cft_cache'
    CHROME_APP = 'chrome.exe'
    CFT_PLATFORMS = {'x64': 'win64', 'x86': 'win32'}
    CHROMEDRIVER_CHECK_CMD = (
        'powershell -Command "Get-Process -Name chromedriver -ErrorAction '
        'SilentlyContinue"'
    )
    TERMINATE_CHROMEDRIVER_CMD = (
        'powershell -Command "Stop-Process -Name '
        'chromedriver,chrome,glances,python,python3 -Force '
        '-ErrorAction SilentlyContinue; '
        'taskkill /F /IM chromedriver.exe /IM chrome.exe '
        '/IM python.exe /IM python3.exe /T; '
        'Remove-Item -Path C:/Users/Public/glances_*.csv,'
        f'{WIN_REMOTE_TMP_DIR}/*.perfetto-trace,'
        f'{WIN_REMOTE_TMP_DIR}/*.log,'
        'C:/Users/*/AppData/Local/Temp/scoped_dir* '
        '-Recurse -Force -ErrorAction SilentlyContinue; exit 0"'
    )
    STATUS_CMD = f'curl.exe -s -o NUL -w "%{{http_code}}" {_STATUS_URL}'
    GLANCES_PYTHON = 'python'
    # Avoid $_ pipeline variables inside double-quoted powershell -Command
    # strings, which expand to empty when sshd's login shell is PowerShell.
    GLANCES_KILL_CMD = (
        'powershell -Command "Stop-Process -Name glances,python,python3 '
        '-Force -ErrorAction SilentlyContinue; '
        'taskkill /F /IM python.exe /IM python3.exe /T; exit 0"'
    )

    # Win32_Processor.Architecture enum values: 0 = x86, 9 = x64, 12 = ARM64.
    # Chrome for Testing only publishes win32 and win64 builds, so ARM64 runs
    # the x64 build under emulation.
    _CIM_ARCH = {'0': 'x86', '9': 'x64', '12': 'x64'}
    _ENV_ARCH = {'AMD64': 'x64', 'ARM64': 'x64', 'x86': 'x86'}

    def _console_log_command(self):
        # chromedriver logs next to itself, inside its cached version. Read
        # the two newest logs (console and verbose), which are from the last
        # run. No $ variables: sshd's PowerShell login shell expands them.
        return (
            'powershell -Command "Get-ChildItem -Path '
            f"'{self.CFT_CACHE_ROOT}/*/chromedriver-win*' "
            "-Filter 'chromedriver_*.log' -ErrorAction SilentlyContinue | "
            'Sort-Object LastWriteTime -Descending | Select-Object -First 2 | '
            'Get-Content -Tail 200"'
        )

    def _downloads_cleanup_command(self):
        return (
            'powershell -Command "Remove-Item -Path '
            f'{self.TMP_DIR}/*.zip '
            '-Force -ErrorAction SilentlyContinue"'
        )

    def _binaries_cleanup_command(self):
        return (
            'powershell -Command "Remove-Item -Path '
            f'{self.TMP_DIR}/chrome*,{self.TMP_DIR}/chromedriver* '
            '-Recurse -Force -ErrorAction SilentlyContinue"'
        )

    def _detect_arch(self, probes):
        # CIM avoids shell-specific environment issues.
        cim_code = self._probe(
            'powershell -Command '
            '"(Get-CimInstance Win32_Processor).Architecture"',
            probes,
        )
        if cim_code in self._CIM_ARCH:
            return self._CIM_ARCH[cim_code]
        # Fall back to environment variables if CIM fails. Unknown or empty
        # values stay None rather than guessing x86.
        env_arch = self._probe(
            'powershell -Command "if ($env:PROCESSOR_ARCHITEW6432) '
            '{ $env:PROCESSOR_ARCHITEW6432 } else '
            '{ $env:PROCESSOR_ARCHITECTURE }"',
            probes,
        )
        return self._ENV_ARCH.get(env_arch)

    def _detect_os_version(self, probes):
        return self._probe(
            'powershell -Command '
            '"[System.Environment]::OSVersion.Version.ToString()"',
            probes,
        )

    def _install(self, chrome_url, driver_url, version):
        root = self.CFT_CACHE_ROOT
        self._run_checked(
            f"powershell -Command \"if (!(Test-Path '{root}')) "
            f"{{ New-Item -ItemType Directory -Path '{root}' -Force }}\"",
            f'creating {root}',
        )

        base = f'{root}/{version}'
        partial = _partial_dir(base)
        chrome_zip, chrome_dir = _zip_name_and_dir(chrome_url)
        driver_zip, driver_dir = _zip_name_and_dir(driver_url)
        app_path = f'{base}/{chrome_dir}/{self.CHROME_APP}'
        driver_path = self.driver_path = f'{base}/{driver_dir}/chromedriver.exe'
        check_cmd = (
            f"powershell -Command \"if ((Test-Path '{app_path}') -and "
            f"(Test-Path '{driver_path}')) "
            f"{{ Write-Output 'EXISTS' }} else {{ Write-Output 'MISSING' }}\""
        )

        check = self.run(check_cmd)
        if check.stdout.strip() == 'EXISTS':
            logging.info(self._already_installed_message(version))
        else:
            logging.info("Downloading Chrome for Testing %s.", version)
            # Unzip into the partial dir and rename it only once everything
            # is there. ErrorActionPreference does not apply to native
            # commands like curl.exe and tar.exe, so check for the files
            # they should have produced before publishing. That check uses
            # no $ variables (like $LASTEXITCODE), which sshd's PowerShell
            # login shell would expand to empty.
            result = self.run(
                f"powershell -Command \"Set-Variable -Name "
                f"ErrorActionPreference -Value Stop; Set-Variable -Name "
                f"ProgressPreference -Value SilentlyContinue; "
                f"Stop-Process -Name chromedriver,chrome -Force "
                f"-ErrorAction SilentlyContinue; "
                f"Remove-Item -Path '{partial}' -Recurse -Force "
                f"-ErrorAction SilentlyContinue; "
                f"New-Item -ItemType Directory -Path '{partial}' -Force "
                f"| Out-Null; "
                f"curl.exe {CURL_DOWNLOAD_FLAGS} '{chrome_url}' "
                f"-o '{partial}/{chrome_zip}'; "
                f"curl.exe {CURL_DOWNLOAD_FLAGS} '{driver_url}' "
                f"-o '{partial}/{driver_zip}'; "
                f"if (Test-Path '{WIN_SYSTEM32_TAR}') {{ "
                f"Set-Location '{partial}'; "
                f"& '{WIN_SYSTEM32_TAR}' -xf '{chrome_zip}'; "
                f"& '{WIN_SYSTEM32_TAR}' -xf '{driver_zip}'; "
                f"Set-Location '{root}' "
                f"}} else {{ "
                f"Expand-Archive -Path '{partial}/{chrome_zip}' "
                f"-DestinationPath '{partial}' -Force; "
                f"Expand-Archive -Path '{partial}/{driver_zip}' "
                f"-DestinationPath '{partial}' -Force }}; "
                f"if (!(Test-Path '{partial}/{chrome_dir}/chrome.exe') "
                f"-or !(Test-Path '{partial}/{chrome_dir}/resources.pak') "
                f"-or !(Test-Path '{partial}/{driver_dir}/chromedriver.exe')) "
                f"{{ throw 'Chrome for Testing download or unzip failed' }}; "
                f"Remove-Item -Path '{partial}/*.zip' -Force; "
                f"Remove-Item -Path '{base}' -Recurse -Force "
                f"-ErrorAction SilentlyContinue; "
                f"Move-Item -Path '{partial}' -Destination '{base}'\""
            )
            self.transport.raise_if_disconnected(result, 'installing Chrome')
            if (
                result.returncode != 0
                or self.run(check_cmd).stdout.strip() != 'EXISTS'
            ):
                raise RuntimeError(
                    f"Failed to setup Chrome/Chromedriver on Windows "
                    f"(rc={result.returncode}): {result.stderr}"
                )

        # Mark this version used, then keep only the newest few. A pipeline
        # with no $_ variable, which sshd's PowerShell login shell would
        # expand to empty.
        self._run_cleanup(
            f"powershell -Command \"(Get-Item '{base}').LastWriteTime = "
            f"Get-Date; Get-ChildItem -Path '{root}' -Directory | "
            f"Sort-Object LastWriteTime -Descending | "
            f"Select-Object -Skip {CFT_CACHE_VERSIONS} | "
            f"Remove-Item -Recurse -Force -ErrorAction SilentlyContinue\"",
            'old cached Chrome for Testing versions',
        )
        self._start_chromedriver(f'{base}/{driver_dir}')
        return app_path

    def _already_installed_message(self, version):
        return f"Using cached Chrome for Testing {version} on Windows."

    def _remove_file_command(self, path):
        return (
            f"powershell -Command \"Remove-Item -Path '{path}' -Force "
            "-ErrorAction SilentlyContinue\""
        )

    def _start_chromedriver(self, driver_dir):
        """Starts chromedriver in the interactive session via schtasks.

        chromedriver must run in the logged-in desktop session to open
        windows, which a plain SSH session cannot do.
        """
        batch_script = (
            'DisplaySwitch.exe /external\n'
            f'set PATH=%PATH%;{driver_dir}\n'
            f'cd /d "{driver_dir}"\n'
            f'"{driver_dir}/chromedriver.exe" '
            f'--port={perf_config.CHROMEDRIVER_PORT} '
            '--disable-ipv6 --allowed-origins=* --allowed-ips= --verbose '
            f'--log-path="{driver_dir}/chromedriver_verbose.log" '
            '--enable-chrome-logs > '
            f'"{driver_dir}/chromedriver_console.log" '
            '2>&1\n'
        )
        batch_path = f'{self.TMP_DIR}/start_chromedriver.bat'
        self._run_checked(
            f"powershell -Command \"'{batch_script}' | "
            f"Out-File -FilePath '{batch_path}' -Encoding ascii\"",
            'writing the chromedriver launch script',
        )

        # Wrapped in PowerShell so this works whether sshd's shell is cmd,
        # PowerShell, or bash. Deleting fails if the task does not exist yet,
        # which is fine.
        self.run(
            'powershell -Command '
            '"schtasks /delete /tn StartChromeDriverTask /f"'
        )
        self._run_checked(
            'powershell -Command '
            '"schtasks /create /tn StartChromeDriverTask /tr '
            f'\'{batch_path}\' /sc ONCE /st 23:59 /IT /f"',
            'scheduling chromedriver',
        )
        self._run_checked(
            'powershell -Command "schtasks /run /tn StartChromeDriverTask"',
            'starting chromedriver',
        )


SENDER_CLASSES = {
    cls.OS_NAME: cls
    for cls in (MacSender, LinuxSender, CrosSender, WindowsSender)
}


def make_sender(args):
    """Returns the Sender for `args.sender_os` on `args.sender`."""
    try:
        sender_class = SENDER_CLASSES[args.sender_os]
    except KeyError:
        raise NotImplementedError(
            f"Unsupported sender_os: {args.sender_os}"
        ) from None
    return sender_class(
        remote_transport.make_transport(
            args.sender,
            args.username,
            allow_testing_rsa=(args.sender_os == 'cros'),
        )
    )
