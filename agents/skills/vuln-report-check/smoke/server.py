# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Starts the researcher's `server.py` for a short live test.

Used only with `--smoke`, after the researcher agrees. Runs `server.py` in a
temporary folder for up to 17 seconds, checks that it serves the test page,
then stops it. The researcher's code runs on the user's machine, outside any
sandbox.
"""

from collections.abc import Sequence
import http.client
import os
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request

from checks import common

# Port the researcher's server must listen on.
REQUIRED_PORT = 8000
# Total time the server gets to start and answer.
SMOKE_TIMEOUT_SECONDS = 17
# Time limit for one HTTP request, so a stuck server does not use up the
# whole budget on one URL.
PROBE_TIMEOUT_SECONDS = 2
# Only the end of the server's error output is read, to keep messages short.
STDERR_TAIL_BYTES = 4096
# The only pages automated reproduction opens, in the order it tries them
# (`docs/security/security-for-agents.md`). Other attached pages are never
# opened, so they are not tried either.
ENTRY_URLS = tuple(
    f'http://localhost:{REQUIRED_PORT}/{name}'
    for name in ('poc.html', 'index.html')
)


def _probe_html(url: str, timeout: float) -> tuple[bool, str]:
    """Requests one URL and checks that it returns an HTML page.

    The page counts only with HTTP status 200 and a `text/html` content
    type. Network errors are not caught here; the caller handles them.

    Args:
        url: The page to request.
        timeout: Seconds to wait for an answer.

    Returns:
        A pair (ok, message) describing what the server returned.
    """
    with urllib.request.urlopen(url, timeout=timeout) as response:
        status = response.getcode()
        content_type = response.headers.get('Content-Type', '')
        if status == 200 and 'text/html' in content_type.lower():
            return (
                True,
                (
                    f'Smoke test: GET {url} returned HTTP {status}'
                    f' ({content_type}).'
                ),
            )
        return (
            False,
            (
                f'GET {url} returned HTTP {status} with Content-Type'
                f' {content_type or "<missing>"}'
            ),
        )


def _read_stderr_tail(err_file) -> str:
    """Returns the last line the server wrote to its error output.

    Only the final `STDERR_TAIL_BYTES` bytes are read, so a server that
    prints a lot cannot make the report huge. The last line is usually the
    error that made it stop.

    Args:
        err_file: Binary file that holds the server's error output.

    Returns:
        The last non-empty line, or an empty string.
    """
    err_file.seek(0, os.SEEK_END)
    size = err_file.tell()
    err_file.seek(max(0, size - STDERR_TAIL_BYTES))
    raw = err_file.read(STDERR_TAIL_BYTES)
    lines = raw.decode(errors='replace').strip().splitlines()
    return lines[-1] if lines else ''


def run_smoke(
    server_path: str,
    server_name: str,
    attachment_paths: Sequence[str],
    *,
    timeout: float = SMOKE_TIMEOUT_SECONDS,
    max_attachment_bytes: int = common.MAX_FILE_BYTES,
) -> common.Check:
    """Runs the researcher's `server.py` and checks it serves an HTML page.

    Runs researcher code for real, outside any sandbox. To limit the risk,
    the server runs in a temporary folder with a minimal environment, for a
    short time, and its whole process group is killed at the end.

    Args:
        server_path: Path to the attached `server.py`.
        server_name: File name used to start the server.
        attachment_paths: Paths of the other attached files.
        timeout: Seconds the server gets to answer.
        max_attachment_bytes: Files larger than this are not copied.

    Returns:
        A PASS check when a page answered with HTTP 200 HTML, an UNKNOWN
        check when port 8000 is busy, or a FAIL check otherwise.
    """
    # If something already uses the port, a reply would come from that
    # program, not from the researcher's server, so skip the test.
    with socket.socket() as probe:
        if probe.connect_ex(('127.0.0.1', REQUIRED_PORT)) == 0:
            return common.Check(
                'py.server_contract',
                common.UNKNOWN,
                f'Smoke test skipped: port {REQUIRED_PORT} is already in use.',
                fix='Stop the process using port 8000 and retry --smoke.',
                axis=common.AXIS_REPRO,
            )

    with tempfile.TemporaryDirectory() as work, tempfile.TemporaryFile() as err:
        # Copy the server and attachments into the temp folder, skipping
        # files over the size limit.
        for path in [server_path, *attachment_paths]:
            if os.path.getsize(path) <= max_attachment_bytes:
                shutil.copy(path, os.path.join(work, os.path.basename(path)))
        os.makedirs(os.path.join(work, 'gen'), exist_ok=True)
        # `-E` ignores PYTHON* environment variables and `-s` skips the
        # user's site-packages. The environment keeps only PATH, and HOME
        # points at the temp folder. On POSIX, a new session lets the code
        # below kill the server and any child processes it starts.
        env = {'PATH': os.environ.get('PATH', ''), 'HOME': work}
        if sys.platform == 'win32':
            # Windows sockets and stdlib modules need SYSTEMROOT/WINDIR; keep
            # profile and temp folders inside `work`.
            for key in ('SYSTEMROOT', 'SYSTEMDRIVE', 'WINDIR'):
                if key in os.environ:
                    env[key] = os.environ[key]
            env.update({'USERPROFILE': work, 'TEMP': work, 'TMP': work})
        proc = subprocess.Popen(
            [sys.executable, '-E', '-s', server_name],
            cwd=work,
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL,
            stderr=err,
            start_new_session=hasattr(os, 'killpg'),
            env=env,
        )
        try:
            deadline = time.monotonic() + timeout
            last_diagnostics: list[str] = []

            while time.monotonic() < deadline:
                # A server that already exited has failed; show why.
                if proc.poll() is not None:
                    tail = _read_stderr_tail(err)
                    return common.Check(
                        'py.server_contract',
                        common.FAIL,
                        f'`python3 {server_name}` exited with code'
                        f' {proc.returncode}{": " + tail if tail else ""}.',
                        fix=(
                            'Keep serving HTTP on port 8000 with no required'
                            ' arguments.'
                        ),
                        axis=common.AXIS_REPRO,
                    )

                diagnostics: list[str] = []
                for url in ENTRY_URLS:
                    # Never wait past the overall deadline, but always give
                    # each request at least 0.1 seconds.
                    per_call = min(
                        PROBE_TIMEOUT_SECONDS,
                        max(0.1, deadline - time.monotonic()),
                    )
                    try:
                        ok, message = _probe_html(url, timeout=per_call)
                        if ok:
                            return common.Check(
                                'py.server_contract',
                                common.PASS,
                                message,
                                axis=common.AXIS_REPRO,
                            )
                        diagnostics.append(message)
                    except urllib.error.HTTPError as exc:
                        diagnostics.append(
                            f'GET {url} returned HTTP {exc.code}'
                        )
                    except (
                        urllib.error.URLError,
                        OSError,
                        ValueError,
                        http.client.HTTPException,
                    ):
                        # The server may still be starting; try again on
                        # the next round.
                        pass

                # Keep the last answers seen, to explain a failure later.
                if diagnostics:
                    last_diagnostics = diagnostics
                time.sleep(0.25)

            if last_diagnostics:
                joined = '; '.join(last_diagnostics)
                return common.Check(
                    'py.server_contract',
                    common.FAIL,
                    f'Smoke test: {joined} (expected HTTP 200 with'
                    ' Content-Type: text/html).',
                    fix=(
                        'Serve HTTP 200 with header Content-Type: text/html at'
                        ' /poc.html or /index.html.'
                    ),
                    axis=common.AXIS_REPRO,
                )

            return common.Check(
                'py.server_contract',
                common.FAIL,
                f'Smoke test: no answer on port {REQUIRED_PORT}'
                f' ({", ".join(ENTRY_URLS)}) within {timeout:g}s.',
                fix=f'Listen on port {REQUIRED_PORT} over plain HTTP.',
                axis=common.AXIS_REPRO,
            )
        finally:
            # Always stop the server. On POSIX, kill its whole process group
            # so child processes do not keep running; Windows has no
            # `os.killpg`, so fall back to killing the server process directly.
            killed_group = False
            if hasattr(os, 'killpg') and hasattr(signal, 'SIGKILL'):
                try:
                    os.killpg(proc.pid, signal.SIGKILL)
                    killed_group = True
                except OSError:
                    pass
            if not killed_group:
                try:
                    proc.kill()
                except OSError:
                    pass
            proc.wait()
