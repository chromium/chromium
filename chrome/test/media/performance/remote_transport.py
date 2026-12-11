# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Runs commands on the sender DUT, either over SSH or on this machine.

Use make_transport() to get the right Transport for a sender hostname. The
rest of the perf test code should not need to know whether the sender is local.
"""

import abc
import atexit
import base64
import http.client
import logging
import os
import shutil
import socket
import subprocess
import tempfile
import time
import urllib.error
import urllib.request

import perf_config

LOCAL_SENDERS = ('localhost', '127.0.0.1', None)
SSH_PORT = 22
SSH_KEY_PATH = os.path.expanduser('~/.ssh/id_ed25519')
# Canonical ChromeOS test SSH key in chromite. third_party/chromite is gated on
# checkout_chromeos in DEPS and is absent on non-CrOS builders such as
# mediarouter-perf (mac), so fall back to fetching it from Gitiles when needed.
TESTING_RSA_URL = (
    'https://chromium.googlesource.com/chromiumos/chromite/'
    '+/HEAD/ssh_keys/testing_rsa?format=TEXT'
)
_TESTING_RSA_FETCH_TIMEOUT_SECS = 15
_testing_rsa_path = None


def _read_testing_rsa_bytes():
    """Loads ChromeOS testing_rsa from chromite, ~/.ssh, or Gitiles."""
    candidates = (
        os.path.join(
            perf_config.REPO_ROOT,
            'third_party',
            'chromite',
            'ssh_keys',
            'testing_rsa',
        ),
        os.path.expanduser('~/.ssh/testing_rsa'),
    )
    for candidate in candidates:
        if os.path.exists(candidate):
            with open(candidate, 'rb') as fp:
                key_bytes = fp.read()
            break
    else:
        with urllib.request.urlopen(
            TESTING_RSA_URL, timeout=_TESTING_RSA_FETCH_TIMEOUT_SECS
        ) as response:
            key_bytes = base64.b64decode(response.read())
    if not key_bytes.startswith(b'-----BEGIN '):
        raise ValueError('Loaded testing_rsa does not contain a PEM key.')
    return key_bytes


def get_testing_rsa_path():
    """Returns a 0600 path to the ChromeOS testing_rsa private key."""
    global _testing_rsa_path
    if _testing_rsa_path and os.path.exists(_testing_rsa_path):
        return _testing_rsa_path
    key_bytes = _read_testing_rsa_bytes()
    fd, path = tempfile.mkstemp(prefix='cros_testing_rsa_')
    os.chmod(path, 0o600)
    with os.fdopen(fd, 'wb') as fp:
        fp.write(key_bytes)
    atexit.register(lambda p=path: os.path.exists(p) and os.remove(p))
    _testing_rsa_path = path
    return path


# BatchMode makes ssh fail instead of hanging on a password/passphrase prompt,
# and ConnectTimeout bounds how long ssh waits for an unreachable host.
SSH_BASE_OPTS = [
    '-o',
    'StrictHostKeyChecking=no',
    '-o',
    'BatchMode=yes',
    '-o',
    'ConnectTimeout=10',
]
# ssh exits with 255 when it fails to connect or authenticate. Any other code
# is the exit status of the remote command.
SSH_CONNECT_ERROR = 255
COMMAND_TIMEOUT_SECS = 120
COPY_TIMEOUT_SECS = 30
TUNNEL_STARTUP_CHECK_SECS = 2

PREFLIGHT_TCP_TIMEOUT_SECS = 5
PREFLIGHT_MAX_ATTEMPTS = 3
PREFLIGHT_RETRY_DELAY_SECS = 5
INFRA_FAILURE_NOTE = 'This is an infra failure, not a test failure.'

ADB_DEFAULT_PORT = 5555
ADB_CONNECT_TIMEOUT_SECS = 15
ADB_COMMAND_TIMEOUT_SECS = 10

# Maps (host, username) or ('adb', receiver_addr) -> None on success, or the
# RemoteDeviceError that made the connectivity check fail. Keeps the check to
# once per process.
_preflight_results = {}
_testing_rsa_hosts = set()


class RemoteDeviceError(RuntimeError):
    """A remote lab DUT (sender or receiver) is unusable.

    This is an infra failure, not a test failure.
    """

    def __init__(self, message, reason=None):
        super().__init__(message)
        # Short cause (e.g. "[Errno 113] No route to host") for retry logs.
        self.reason = reason or message


class SenderNotFoundError(RemoteDeviceError):
    """The sender hostname does not resolve in DNS.

    This is an infra failure, not a test failure.
    """


class SenderUnreachableError(RemoteDeviceError):
    """The sender cannot be reached over the network on the SSH port.

    This is an infra failure, not a test failure.
    """


class SenderSshError(RemoteDeviceError):
    """The SSH port is reachable, but running a command over SSH fails.

    This is an infra failure, not a test failure.
    """


class ReceiverUnreachableError(RemoteDeviceError):
    """The receiver cannot be reached over the network on the ADB port.

    This is an infra failure, not a test failure.
    """


class ReceiverAdbError(RemoteDeviceError):
    """The ADB port is reachable, but running a command over ADB fails.

    This is an infra failure, not a test failure.
    """


class Transport(abc.ABC):
    """Runs shell commands on the sender."""

    def __init__(self, host, username):
        self.host = host
        self.username = username

    @property
    @abc.abstractmethod
    def is_local(self):
        """True if commands run on this machine rather than over SSH."""

    @abc.abstractmethod
    def run(self, command, timeout=COMMAND_TIMEOUT_SECS):
        """Runs `command` to completion.

        Returns:
            subprocess.CompletedProcess with text stdout and stderr.
        """

    @abc.abstractmethod
    def spawn(self, command):
        """Starts `command` without waiting for it.

        Returns:
            subprocess.Popen with piped stdin, stdout, and stderr.
        """

    @abc.abstractmethod
    def copy_from(self, remote_path, local_path, timeout=COPY_TIMEOUT_SECS):
        """Copies `remote_path` on the sender to `local_path` on this host."""

    def verify_connectivity(self):
        """Raises RemoteDeviceError if the sender cannot run commands."""

    @property
    def known_unreachable(self):
        """True if an earlier check found the sender unreachable."""
        return False

    def raise_if_disconnected(self, result, action):
        """Raises SenderUnreachableError if `result` is an ssh failure."""

    def open_tunnel(self, local_port, remote_port):
        """Forwards `local_port` to the sender and `remote_port` back.

        Returns:
            The tunnel's subprocess.Popen, or None if no tunnel is needed.
        """
        del local_port, remote_port


class LocalTransport(Transport):
    """Runs commands on this machine."""

    @property
    def is_local(self):
        return True

    def run(self, command, timeout=COMMAND_TIMEOUT_SECS):
        logging.debug('Executing local command: %s', command)
        return subprocess.run(
            command,
            shell=True,
            capture_output=True,
            text=True,
            timeout=timeout,
            check=False,
        )

    def spawn(self, command):
        logging.debug('Executing local command: %s', command)
        return subprocess.Popen(
            command,
            shell=True,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )

    def copy_from(self, remote_path, local_path, timeout=COPY_TIMEOUT_SECS):
        del timeout
        if os.path.exists(remote_path):
            shutil.copy(remote_path, local_path)

    def open_tunnel(self, local_port, remote_port):
        logging.info("Local sender detected. Skipping SSH tunnel.")
        return super().open_tunnel(local_port, remote_port)


class SshTransport(Transport):
    """Runs commands on the sender over SSH."""

    def __init__(self, host, username, allow_testing_rsa=False):
        super().__init__(host, username)
        self._allow_testing_rsa = allow_testing_rsa
        self._use_testing_rsa = False

    @property
    def is_local(self):
        return False

    @property
    def _destination(self):
        return f'{self.username}@{self.host}'

    @property
    def using_testing_rsa(self):
        return self._allow_testing_rsa and (
            self._use_testing_rsa or self._cache_key in _testing_rsa_hosts
        )

    def _ssh_identity_opts(self):
        if self.using_testing_rsa:
            return [
                '-o',
                'PubkeyAcceptedAlgorithms=+ssh-rsa',
                '-i',
                get_testing_rsa_path(),
            ]
        return ['-i', SSH_KEY_PATH]

    def _ssh_argv(self, command):
        return [
            'ssh',
            *SSH_BASE_OPTS,
            *self._ssh_identity_opts(),
            self._destination,
            command,
        ]

    def run(
        self, command, timeout=COMMAND_TIMEOUT_SECS, log_connect_error=True
    ):
        argv = self._ssh_argv(command)
        logging.debug('Executing SSH command: %s', ' '.join(argv))
        result = subprocess.run(
            argv, capture_output=True, text=True, timeout=timeout, check=False
        )
        if log_connect_error and result.returncode == SSH_CONNECT_ERROR:
            logging.error(
                'SSH to %s failed (rc=%d): %s',
                self.host,
                result.returncode,
                (result.stderr or '').strip(),
            )
        return result

    def spawn(self, command):
        argv = self._ssh_argv(command)
        logging.debug('Executing SSH command: %s', ' '.join(argv))
        return subprocess.Popen(
            argv,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )

    def copy_from(self, remote_path, local_path, timeout=COPY_TIMEOUT_SECS):
        res = subprocess.run(
            [
                'scp',
                *self._ssh_identity_opts(),
                *SSH_BASE_OPTS,
                f'{self._destination}:{remote_path}',
                local_path,
            ],
            check=False,
            timeout=timeout,
        )
        if res.returncode != 0 and not os.path.exists(local_path):
            self._copy_via_ssh_stream(remote_path, local_path, timeout)

    def _copy_via_ssh_stream(self, remote_path, local_path, timeout):
        """Streams `remote_path` over SSH when SFTP/scp is blocked by SELinux."""
        with open(local_path, 'wb') as out_file:
            res = subprocess.run(
                self._ssh_argv(f"cat '{remote_path}'"),
                stdout=out_file,
                stderr=subprocess.PIPE,
                check=False,
                timeout=timeout,
            )
        if res.returncode != 0 and os.path.exists(local_path):
            os.remove(local_path)

    def open_tunnel(self, local_port, remote_port):
        self.verify_connectivity()
        tunnel_argv = [
            'ssh',
            *SSH_BASE_OPTS,
            *self._ssh_identity_opts(),
            # Optimization for tunnel throughput. Disable compression as video
            # data is already compressed.
            '-o',
            'Compression=no',
            '-o',
            'ServerAliveInterval=10',
            '-o',
            'ServerAliveCountMax=10',
            '-o',
            'TCPKeepAlive=yes',
            '-o',
            'ExitOnForwardFailure=yes',
            '-L',
            f'{local_port}:{perf_config.LOCAL_HOST_IP}:{local_port}',
            '-R',
            f'{remote_port}:{perf_config.LOCAL_HOST_IP}:{remote_port}',
            self._destination,
            '-N',
        ]
        # stderr is inherited rather than piped: the tunnel lives for the
        # whole run, and a full pipe would block ssh. Its errors show up in
        # the log directly.
        # pylint: disable-next=consider-using-with
        tunnel = subprocess.Popen(tunnel_argv)
        # With ExitOnForwardFailure, ssh exits within a moment if it cannot
        # connect or a port is already in use. A tunnel that is still
        # running after this wait is treated as up.
        try:
            tunnel.wait(timeout=TUNNEL_STARTUP_CHECK_SECS)
        except subprocess.TimeoutExpired:
            logging.info("Started tunnel.")
            return tunnel

        raise SenderSshError(
            f"SSH tunnel to {self._destination} exited immediately "
            f"(rc={tunnel.returncode}) while forwarding ports {local_port} "
            f"and {remote_port}. See the ssh output above; check for stale "
            f"tunnels or chromedriver processes holding these ports. "
            f"{INFRA_FAILURE_NOTE}",
            f"tunnel exited (rc={tunnel.returncode})",
        )

    # --- Connectivity ---

    @property
    def _cache_key(self):
        return (self.host, self.username)

    @property
    def known_unreachable(self):
        return _preflight_results.get(self._cache_key) is not None

    def _mark_unreachable(self, error):
        _preflight_results[self._cache_key] = error

    def raise_if_disconnected(self, result, action):
        if result.returncode != SSH_CONNECT_ERROR:
            return
        stderr = (result.stderr or '').strip() or '<empty>'
        error = SenderUnreachableError(
            f"Lost SSH connection to sender '{self.host}' while {action} "
            f"(rc={result.returncode}): {stderr}. {INFRA_FAILURE_NOTE}",
            stderr,
        )
        self._mark_unreachable(error)
        raise error

    def verify_connectivity(self):
        """Fails fast if the sender is missing or unreachable.

        Checks, in order, that the host resolves in DNS, accepts TCP
        connections on port 22, and can run a trivial command over SSH. The
        sequence is retried so that a briefly rebooting DUT does not fail the
        run. The outcome is cached per (host, username) for the process.

        Raises:
            SenderNotFoundError: The hostname does not resolve.
            SenderUnreachableError: TCP port 22 cannot be reached.
            SenderSshError: SSH connects but the test command fails.
        """
        if self._cache_key in _preflight_results:
            cached_error = _preflight_results[self._cache_key]
            if cached_error is not None:
                raise cached_error
            return

        last_error = None
        for attempt in range(1, PREFLIGHT_MAX_ATTEMPTS + 1):
            try:
                ip = self._check_dns()
                self._check_tcp(ip)
                self._check_ssh()
            except RemoteDeviceError as e:
                last_error = e
                logging.warning(
                    'Sender check attempt %d/%d failed for %s: %s',
                    attempt,
                    PREFLIGHT_MAX_ATTEMPTS,
                    self.host,
                    e.reason,
                )
                if attempt < PREFLIGHT_MAX_ATTEMPTS:
                    time.sleep(PREFLIGHT_RETRY_DELAY_SECS)
                continue

            logging.info('Sender %s (%s) reachable over SSH.', self.host, ip)
            _preflight_results[self._cache_key] = None
            return

        self._mark_unreachable(last_error)
        raise last_error

    def _check_dns(self):
        """Resolves the host and returns its first IP address."""
        try:
            addrinfo = socket.getaddrinfo(self.host, SSH_PORT)
        except socket.gaierror as e:
            reason = f'DNS lookup failed: {e}'
            raise SenderNotFoundError(
                f"Sender '{self.host}' does not resolve ({reason}). Check the "
                f"--sender hostname and the lab DHCP/DNS entry. "
                f"{INFRA_FAILURE_NOTE}",
                reason,
            ) from e
        # Each entry is (family, type, proto, canonname, sockaddr); sockaddr[0]
        # is the IP address for both IPv4 and IPv6.
        return addrinfo[0][4][0]

    def _check_tcp(self, ip):
        """Opens and immediately closes a TCP connection to port 22."""
        try:
            conn = socket.create_connection(
                (self.host, SSH_PORT), timeout=PREFLIGHT_TCP_TIMEOUT_SECS
            )
        except OSError as e:
            reason = _format_os_error(e)
            raise SenderUnreachableError(
                f"Sender '{self.host}' ({ip}) is not reachable on port "
                f"{SSH_PORT}: {reason}. Likely causes: device powered "
                "off/asleep/rebooting, network link or DHCP lease lost, or "
                f"sshd not running. {INFRA_FAILURE_NOTE}",
                reason,
            ) from e
        conn.close()

    def _check_ssh(self):
        """Runs a trivial command over SSH and verifies its output."""
        # `echo ok` behaves the same in cmd, PowerShell, and POSIX shells.
        # A ChromeOS DUT rejects the host key after every reflash, so when
        # the testing_rsa fallback is allowed that rejection is expected and
        # is not logged as an error.
        may_fall_back = self._allow_testing_rsa and not self.using_testing_rsa
        try:
            result = self.run('echo ok', log_connect_error=not may_fall_back)
        except subprocess.TimeoutExpired as e:
            reason = f"ssh timed out after {e.timeout}s running 'echo ok'"
            raise SenderSshError(
                f"SSH to {self._destination} failed: {reason}. "
                f"{INFRA_FAILURE_NOTE}",
                reason,
            ) from e

        stdout = (result.stdout or '').strip()
        if (
            may_fall_back
            and result.returncode == SSH_CONNECT_ERROR
            and 'Permission denied' in (result.stderr or '')
        ):
            logging.info(
                'SSH to %s rejected %s; trying ChromeOS testing_rsa.',
                self._destination,
                SSH_KEY_PATH,
            )
            self._use_testing_rsa = True
            try:
                fallback = self.run('echo ok')
                if (
                    fallback.returncode == 0
                    and (fallback.stdout or '').strip() == 'ok'
                ):
                    _testing_rsa_hosts.add(self._cache_key)
                    logging.info(
                        'SSH to %s fell back to ChromeOS testing_rsa.',
                        self._destination,
                    )
                    return
                result = fallback
                stdout = (result.stdout or '').strip()
            except (
                subprocess.TimeoutExpired,
                urllib.error.URLError,
                http.client.HTTPException,
                OSError,
                ValueError,
            ) as e:
                logging.warning(
                    'ChromeOS testing_rsa SSH fallback for %s failed: %s',
                    self._destination,
                    e,
                )
            self._use_testing_rsa = False

        if result.returncode != 0 or stdout != 'ok':
            stderr = (result.stderr or '').strip() or '<empty>'
            reason = f'rc={result.returncode}, stdout={stdout!r}: {stderr}'
            raise SenderSshError(
                f"SSH to {self._destination} failed (rc={result.returncode}, "
                f"stdout={stdout!r}). Check the SSH key, authorized_keys, and "
                f"host key on the sender. {INFRA_FAILURE_NOTE}\n"
                f"ssh stderr:\n{stderr}",
                reason,
            )

        # Keep the process-wide testing_rsa cache in sync when an existing
        # transport already switched keys and re-verifies after a cache reset.
        if self.using_testing_rsa:
            _testing_rsa_hosts.add(self._cache_key)


def _format_os_error(error):
    """Formats an OSError with its errno when present."""
    # socket.timeout has no errno/strerror, so fall back to str(error).
    if error.errno is not None:
        return f'[Errno {error.errno}] {error.strerror or error}'
    return str(error) or type(error).__name__


def _parse_host_port(address, default_port):
    """Splits 'host:port', '[ipv6]:port', or bare host/IP into (host, port)."""
    if address.startswith('['):
        host, sep, port_str = address[1:].partition(']')
        if sep and port_str.startswith(':') and port_str[1:].isdigit():
            return host, int(port_str[1:])
        if sep and not port_str:
            return host, default_port
    if address.count(':') == 1:
        host, _, port_str = address.partition(':')
        if host and port_str.isdigit():
            return host, int(port_str)
    return address, default_port


def _check_receiver_tcp(receiver_addr, host, port):
    """Opens and immediately closes a TCP connection to the ADB port."""
    try:
        conn = socket.create_connection(
            (host, port), timeout=PREFLIGHT_TCP_TIMEOUT_SECS
        )
    except OSError as e:
        reason = _format_os_error(e)
        raise ReceiverUnreachableError(
            f"Receiver '{receiver_addr}' is not reachable on port {port}: "
            f"{reason}. Likely causes: Chromecast powered "
            "off/asleep/rebooting, network link lost, or ADB debugging "
            f"disabled. {INFRA_FAILURE_NOTE}",
            reason,
        ) from e
    conn.close()


def _check_receiver_adb(receiver_addr, adb_path):
    """Connects over ADB and verifies a trivial shell command succeeds."""
    try:
        connect_res = subprocess.run(
            [adb_path, 'connect', receiver_addr],
            capture_output=True,
            text=True,
            timeout=ADB_CONNECT_TIMEOUT_SECS,
            check=False,
        )
    except subprocess.TimeoutExpired as e:
        reason = f'adb connect timed out after {e.timeout}s'
        raise ReceiverAdbError(
            f"ADB to receiver '{receiver_addr}' failed: {reason}. "
            f"{INFRA_FAILURE_NOTE}",
            reason,
        ) from e
    except OSError as e:
        reason = f'could not execute {adb_path!r}: {e}'
        raise ReceiverAdbError(
            f"ADB to receiver '{receiver_addr}' failed ({reason}). "
            f"{INFRA_FAILURE_NOTE}",
            reason,
        ) from e

    try:
        shell_res = subprocess.run(
            [adb_path, '-s', receiver_addr, 'shell', 'echo ok'],
            capture_output=True,
            text=True,
            timeout=ADB_COMMAND_TIMEOUT_SECS,
            check=False,
        )
    except subprocess.TimeoutExpired as e:
        reason = f"adb timed out after {e.timeout}s running 'echo ok'"
        raise ReceiverAdbError(
            f"ADB to receiver '{receiver_addr}' failed: {reason}. "
            f"{INFRA_FAILURE_NOTE}",
            reason,
        ) from e

    stdout = (shell_res.stdout or '').strip()
    if shell_res.returncode == 0 and stdout == 'ok':
        return

    # Drop any stale/offline transport so the next attempt reconnects cleanly.
    try:
        subprocess.run(
            [adb_path, 'disconnect', receiver_addr],
            capture_output=True,
            text=True,
            timeout=ADB_COMMAND_TIMEOUT_SECS,
            check=False,
        )
    except (subprocess.SubprocessError, OSError) as e:
        logging.debug('adb disconnect %s failed: %s', receiver_addr, e)
    connect_out = (
        (connect_res.stdout or '') + '\n' + (connect_res.stderr or '')
    ).strip() or '<empty>'
    shell_err = (shell_res.stderr or '').strip() or '<empty>'
    reason = (
        f'rc={shell_res.returncode}, stdout={stdout!r}, '
        f'stderr={shell_err}, connect={connect_out!r}'
    )
    raise ReceiverAdbError(
        f"ADB to receiver '{receiver_addr}' failed "
        f"(rc={shell_res.returncode}, stdout={stdout!r}). Check that the "
        f"Chromecast has ADB debugging enabled and authorized for this host. "
        f"{INFRA_FAILURE_NOTE}\n"
        f"adb connect output: {connect_out}\n"
        f"adb shell stderr: {shell_err}",
        reason,
    )


def verify_receiver_connectivity(receiver_addr, adb_path='adb'):
    """Fails fast if the ADB receiver (Chromecast) is unreachable.

    Checks, in order, that the receiver accepts TCP connections on its ADB
    port, that `adb connect` runs, and that `adb -s <addr> shell echo ok`
    succeeds. Retries up to PREFLIGHT_MAX_ATTEMPTS times so a briefly
    rebooting receiver does not fail the run. The outcome is cached per
    receiver_addr for the process.

    Raises:
        ReceiverUnreachableError: The receiver ADB port cannot be reached.
        ReceiverAdbError: TCP connects, but ADB connect or shell fails.
    """
    cache_key = ('adb', receiver_addr)
    if cache_key in _preflight_results:
        cached_error = _preflight_results[cache_key]
        if cached_error is not None:
            raise cached_error
        return

    host, port = _parse_host_port(receiver_addr, ADB_DEFAULT_PORT)
    last_error = None
    for attempt in range(1, PREFLIGHT_MAX_ATTEMPTS + 1):
        try:
            _check_receiver_tcp(receiver_addr, host, port)
            _check_receiver_adb(receiver_addr, adb_path)
        except RemoteDeviceError as e:
            last_error = e
            logging.warning(
                'Receiver check attempt %d/%d failed for %s: %s',
                attempt,
                PREFLIGHT_MAX_ATTEMPTS,
                receiver_addr,
                e.reason,
            )
            if attempt < PREFLIGHT_MAX_ATTEMPTS:
                time.sleep(PREFLIGHT_RETRY_DELAY_SECS)
            continue

        logging.info('Receiver %s reachable over ADB.', receiver_addr)
        _preflight_results[cache_key] = None
        return

    _preflight_results[cache_key] = last_error
    raise last_error


def make_transport(host, username, allow_testing_rsa=False):
    """Returns a LocalTransport for local senders, else an SshTransport."""
    if host in LOCAL_SENDERS:
        return LocalTransport(host, username)
    return SshTransport(host, username, allow_testing_rsa=allow_testing_rsa)


def reset_connectivity_cache():
    """Forgets earlier connectivity check results, so the next check reruns.

    Tests use this for isolation. Production code has no need to call it.
    """
    _preflight_results.clear()
    _testing_rsa_hosts.clear()
