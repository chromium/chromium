#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
r"""Benchmarks a WebDriver BiDi or CDP command in Chrome or content_shell.

Run with vpython3 (which bundles the websockets package) to measure wall-clock
latency, JSON parse time, raw UTF-8 wire bytes, and optional Chrome traces.
Pass either --url or both --serve-dir and --page-path.

Examples:

  # Warm WebDriver BiDi accessibility snapshot against a local directory:
  vpython3 tools/accessibility/bidi_perf_harness.py \
    --transport=bidi \
    --method=goog:browsingContext.getAccessibilityTree \
    --params-json='{"context":"${context}"}' \
    --browser-bin=out/Default/chrome \
    --chromedriver-bin=out/Default/chromedriver \
    --serve-dir=/path/to/fixtures \
    --page-path=index.html \
    --isolation=warm \
    --count-nodes-mode=bidi-tree

  # Raw CDP snapshot against a URL with a post-run Chrome trace:
  vpython3 tools/accessibility/bidi_perf_harness.py \
    --transport=cdp \
    --method=Accessibility.getFullAXTree \
    --browser-bin=out/Default/chrome \
    --url=https://example.com \
    --isolation=warm \
    --count-nodes-mode=cdp-nodes \
    --trace-out=/tmp/ax_trace.json

Output:
  Prints a JSON report to stdout (and optionally writes it to --json-out) with
  summary stats (mean, p50, p95, min, max, and stdev for wall_ms; mean and p50
  for parse_ms; mean, p50, and kb_p50 for wire_bytes; plus optional node
  counts), warmup_samples, traced_sample, and warnings. When --trace-out is
  set, trace capture runs in a separate pass after timed iterations finish so
  tracing does not skew timings. On BiDi runs, payloads over 64 MiB print a
  warning to stderr and record it in warnings.

Isolation modes:
  warm             Reuses the live accessibility cache across iterations, which
                   matches steady-state clients that call Accessibility.enable.
  cold-navigate    Synthetic mode (default). After the first load, disables
                   accessibility, navigates to about:blank, and reloads before
                   each subsequent iteration.
  cold-disable-ax  Synthetic mode. Calls Accessibility.disable between runs
                   without reloading. On BiDi, uses goog:cdp (blocked by the
                   chrome.driver extension API).

What this does not simulate:
  This script collects Blink, CDP, and chromium-bidi mapper data over
  ChromeDriver WebSockets. It does not simulate a browser extension calling the
  chrome.driver extension API (components/bidi_mapper/). Unlike this script,
  chrome.driver runs in-browser without ChromeDriver WebSockets, caps incoming
  messages at 64 MiB (chrome/common/extensions/api/driver.webidl), and blocks
  script.evaluate and goog:cdp.
"""

from __future__ import annotations

import argparse
import asyncio
import base64
import collections
from collections.abc import Awaitable, Callable, Iterator, Mapping, Sequence
import contextlib
import dataclasses
import functools
import http.server
import itertools
import json
import math
import os
import re
import socket
import statistics
import subprocess
import sys
import tempfile
import threading
import time
import types
from typing import Any, IO, Protocol, TypeVar

_DEFAULT_TRACE_CATEGORIES = (
  "accessibility,blink,devtools,devtools.timeline,toplevel,v8"
)
_DEFAULT_WINDOW_SIZE = "1280,800"
_DEVTOOLS_WS_RE = re.compile(r"DevTools listening on (ws://\S+)")
_CHROMEDRIVER_READY_MARKERS = ("ChromeDriver was started successfully",)
# Incoming message size limit enforced by `chrome.driver`
# (see `chrome/common/extensions/api/driver.webidl`).
_CHROME_DRIVER_MAX_INCOMING_BYTES = 64 * 1024 * 1024

_SERVER_JOIN_TIMEOUT_S = 5.0
_PROCESS_STARTUP_TIMEOUT_S = 30.0
_PROCESS_TERMINATE_TIMEOUT_S = 10.0
_PROCESS_KILL_TIMEOUT_S = 5.0
_STARTUP_ERROR_TAIL_LINES = 20
_SESSION_NEW_MIN_TIMEOUT_S = 60.0
_SESSION_END_TIMEOUT_S = 15.0

_JsonObject = dict[str, Any]
_EventPredicate = Callable[[Mapping[str, Any]], bool]
_SendBrowserCdp = Callable[[str, Mapping[str, Any]], Awaitable[_JsonObject]]
_T = TypeVar("_T")


class _WebSocketProtocol(Protocol):
  """Minimal async WebSocket interface used by `_JsonRpcClient`."""

  async def close(self) -> None: ...

  async def send(self, message: str) -> object: ...

  async def recv(self) -> str | bytes: ...


class _Transport(Protocol):
  """Protocol implemented by BiDi and raw CDP transport adapters."""

  name: str
  trace_complete_method: str
  client: _JsonRpcClient

  def extra_result_fields(self) -> _JsonObject: ...

  async def navigate(self, url: str) -> None: ...

  async def evaluate_js(self, expression: str, label: str) -> None: ...

  async def disable_ax(self) -> None: ...

  async def send_target_command(
    self,
  ) -> tuple[_JsonObject, float, float, int]: ...

  async def prepare_tracing(self) -> None: ...

  async def send_browser_cdp(
    self, method: str, params: Mapping[str, Any]
  ) -> _JsonObject: ...

  def extract_trace_stream(self, event: Mapping[str, Any]) -> str | None: ...


def _import_websockets() -> Any:
  try:
    import websockets  # pylint: disable=import-outside-toplevel
  except ImportError as exc:
    raise RuntimeError(
      "The `websockets` package is required to run bidi_perf_harness.py "
      "(run with Chromium's vpython3 or install `websockets`)."
    ) from exc
  return websockets


def _session_end_exceptions() -> tuple[type[BaseException], ...]:
  """Returns exception classes ignored during best-effort BiDi teardown."""
  exceptions: list[type[BaseException]] = [
    OSError,
    RuntimeError,
    asyncio.TimeoutError,
  ]
  try:
    websockets_mod = _import_websockets()
  except RuntimeError:
    return tuple(exceptions)
  ws_exc = getattr(
    getattr(websockets_mod, "exceptions", None), "WebSocketException", None
  )
  if isinstance(ws_exc, type) and issubclass(ws_exc, BaseException):
    exceptions.append(ws_exc)
  return tuple(exceptions)


@dataclasses.dataclass(frozen=True)
class IterationSample:
  """Measured metrics for a single benchmark command execution.

  Attributes:
    wall_ms: End-to-end command latency in milliseconds.
    parse_ms: JSON deserialization time in milliseconds.
    wire_bytes: Raw UTF-8 payload size of the response frame in bytes.
    node_count: Optional total accessibility node count in the response.
    unignored_node_count: Optional count of non-ignored accessibility nodes.
    traced: Whether this sample was collected during the post-run trace pass.
  """

  wall_ms: float
  parse_ms: float
  wire_bytes: int
  node_count: int | None = None
  unignored_node_count: int | None = None
  traced: bool = False


@dataclasses.dataclass(frozen=True)
class HarnessConfig:
  """Configuration for a WebDriver BiDi or raw CDP benchmark run.

  Attributes:
    transport: Transport layer ("bidi" or "cdp").
    method: BiDi or CDP command method name to benchmark.
    params: JSON-serializable parameter mapping for `method`.
    browser_bin: Path to the Chrome or content_shell executable.
    chromedriver_bin: Path to ChromeDriver (required when `transport="bidi"`).
    bidi_mapper_path: Optional override path to `mapperTab.js`.
    url: Target page URL (mutually exclusive with `serve_dir`/`page_path`).
    serve_dir: Local directory served via an ephemeral HTTP server.
    page_path: Relative path (and optional query string) under `serve_dir`.
    isolation: Per-iteration isolation mode ("cold-navigate",
      "cold-disable-ax", or "warm").
    warmup: Number of untimed warmup iterations before timed sampling.
    iterations: Number of timed iterations included in `summary`.
    timeout: Per-command WebSocket timeout in seconds.
    setup_js: Optional JS expression awaited after each target page load.
    pre_iter_js: Optional JS expression awaited immediately before each run.
    extra_chrome_args: Additional command-line flags passed to the browser.
    count_nodes_mode: Node-counting mode ("none", "cdp-nodes", or "bidi-tree").
    trace_out: Optional filesystem path to write a post-run Chrome trace JSON.
    json_out: Optional filesystem path to write the machine-readable report.
  """

  transport: str
  method: str
  params: Mapping[str, Any]
  browser_bin: str
  chromedriver_bin: str | None = None
  bidi_mapper_path: str | None = None
  url: str | None = None
  serve_dir: str | None = None
  page_path: str | None = None
  isolation: str = "cold-navigate"
  warmup: int = 1
  iterations: int = 5
  timeout: float = 120.0
  setup_js: str | None = None
  pre_iter_js: str | None = None
  extra_chrome_args: Sequence[str] = ()
  count_nodes_mode: str = "none"
  trace_out: str | None = None
  json_out: str | None = None


def _pick_free_port() -> int:
  with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
    sock.bind(("127.0.0.1", 0))
    return int(sock.getsockname()[1])


class _QuietHTTPRequestHandler(http.server.SimpleHTTPRequestHandler):
  def log_message(self, fmt: str, *args: object) -> None:
    del fmt, args


class _LocalStaticServer:
  """Serves a local directory on an ephemeral 127.0.0.1 port."""

  def __init__(self, root_dir: str) -> None:
    self._root_dir = os.path.abspath(root_dir)
    self._server: http.server.ThreadingHTTPServer | None = None
    self._thread: threading.Thread | None = None
    self.port: int = 0

  def __enter__(self) -> _LocalStaticServer:
    handler = functools.partial(
      _QuietHTTPRequestHandler, directory=self._root_dir
    )
    self._server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
    self.port = int(self._server.server_address[1])
    self._thread = threading.Thread(
      target=self._server.serve_forever, daemon=True
    )
    self._thread.start()
    return self

  def __exit__(
    self,
    exc_type: type[BaseException] | None,
    exc: BaseException | None,
    tb: types.TracebackType | None,
  ) -> None:
    del exc_type, exc, tb
    if self._server is not None:
      self._server.shutdown()
      self._server.server_close()
    if self._thread is not None:
      self._thread.join(timeout=_SERVER_JOIN_TIMEOUT_S)


def _substitute_template(obj: Any, replacements: Mapping[str, str]) -> Any:
  if isinstance(obj, str):
    for placeholder, replacement in replacements.items():
      obj = obj.replace(placeholder, replacement)
    return obj
  if isinstance(obj, list):
    return [_substitute_template(item, replacements) for item in obj]
  if isinstance(obj, Mapping):
    return {
      key: _substitute_template(item, replacements) for key, item in obj.items()
    }
  return obj


def _count_nodes(result: Any, mode: str) -> tuple[int | None, int | None]:
  if mode == "none" or not isinstance(result, Mapping):
    return None, None
  match mode:
    case "cdp-nodes":
      nodes = result.get("nodes")
      if not isinstance(nodes, list):
        return None, None
      unignored = sum(
        1
        for node in nodes
        if isinstance(node, Mapping) and not node.get("ignored")
      )
      return len(nodes), unignored
    case "bidi-tree":
      root = result.get("root")
      if not isinstance(root, Mapping):
        return None, None
      total = 0
      stack: list[Mapping[str, Any]] = [root]
      while stack:
        node = stack.pop()
        total += 1
        children = node.get("children")
        if isinstance(children, list):
          stack.extend(children)
      return total, total
    case _:
      raise ValueError(f"Unsupported count_nodes_mode: {mode}")


def _percentile(sorted_values: Sequence[float], quantile: float) -> float:
  if not sorted_values:
    return 0.0
  if len(sorted_values) == 1:
    return sorted_values[0]
  rank = quantile * (len(sorted_values) - 1)
  low = math.floor(rank)
  high = math.ceil(rank)
  if low == high:
    return sorted_values[low]
  fraction = rank - low
  return sorted_values[low] + fraction * (
    sorted_values[high] - sorted_values[low]
  )


def _summarize_samples(samples: Sequence[IterationSample]) -> _JsonObject:
  wall = [sample.wall_ms for sample in samples]
  parse = [sample.parse_ms for sample in samples]
  wire = [sample.wire_bytes for sample in samples]
  sorted_wall = sorted(wall)
  sorted_parse = sorted(parse)
  sorted_wire = sorted(float(wire_bytes) for wire_bytes in wire)
  node_counts = [
    sample.node_count for sample in samples if sample.node_count is not None
  ]
  unignored_counts = [
    sample.unignored_node_count
    for sample in samples
    if sample.unignored_node_count is not None
  ]
  return {
    "count": len(samples),
    "traced": any(sample.traced for sample in samples),
    "wall_ms": {
      "samples": [round(value, 4) for value in wall],
      "mean": round(statistics.mean(wall), 4) if wall else 0.0,
      "stdev": (round(statistics.stdev(wall), 4) if len(wall) > 1 else 0.0),
      "min": round(sorted_wall[0], 4) if sorted_wall else 0.0,
      "p50": round(_percentile(sorted_wall, 0.50), 4),
      "p95": round(_percentile(sorted_wall, 0.95), 4),
      "max": round(sorted_wall[-1], 4) if sorted_wall else 0.0,
    },
    "parse_ms": {
      "mean": round(statistics.mean(parse), 4) if parse else 0.0,
      "p50": round(_percentile(sorted_parse, 0.50), 4),
    },
    "wire_bytes": {
      "samples": wire,
      "mean": round(statistics.mean(wire), 1) if wire else 0.0,
      "p50": round(_percentile(sorted_wire, 0.50), 1),
      "kb_p50": round(_percentile(sorted_wire, 0.50) / 1024.0, 2),
    },
    "node_count": node_counts[-1] if node_counts else None,
    "unignored_node_count": (
      unignored_counts[-1] if unignored_counts else None
    ),
  }


def _common_chrome_args(
  config: HarnessConfig, is_content_shell: bool
) -> list[str]:
  args: list[str] = [
    f"--window-size={_DEFAULT_WINDOW_SIZE}",
    "--disable-background-timer-throttling",
    "--disable-backgrounding-occluded-windows",
    "--disable-renderer-backgrounding",
  ]
  if not is_content_shell:
    args.extend(
      [
        "--disable-infobars",
        "--no-first-run",
        "--disable-background-networking",
        "--password-store=basic",
        "--use-mock-keychain",
        "--headless=new",
      ]
    )
  args.extend(config.extra_chrome_args)
  return args


class _JsonRpcClient:
  """Thin WebSocket JSON-RPC client supporting both CDP and BiDi framing."""

  def __init__(self, ws: _WebSocketProtocol) -> None:
    self._ws = ws
    self._id_counter = itertools.count(1)
    self._event_filters: list[tuple[_EventPredicate, list[_JsonObject]]] = []

  @contextlib.contextmanager
  def capture_events(
    self, predicate: _EventPredicate
  ) -> Iterator[list[_JsonObject]]:
    """Buffers events matching `predicate` for the lifetime of the scope."""
    bucket: list[_JsonObject] = []
    entry = (predicate, bucket)
    self._event_filters.append(entry)
    try:
      yield bucket
    finally:
      self._event_filters.remove(entry)

  def _record_event(
    self,
    message: _JsonObject,
    *,
    exclude: list[_JsonObject] | None = None,
  ) -> None:
    for predicate, bucket in self._event_filters:
      if bucket is not exclude and predicate(message):
        bucket.append(message)

  async def _recv_json(
    self, deadline: float, timeout_message: str
  ) -> tuple[_JsonObject, float, float, int]:
    remaining = deadline - time.monotonic()
    if remaining <= 0:
      raise asyncio.TimeoutError(timeout_message)
    try:
      raw_message = await asyncio.wait_for(self._ws.recv(), timeout=remaining)
    except asyncio.TimeoutError as exc:
      raise asyncio.TimeoutError(timeout_message) from exc
    recv_time = time.perf_counter()
    if isinstance(raw_message, bytes):
      wire_bytes = len(raw_message)
      text_message = raw_message.decode("utf-8")
    else:
      text_message = raw_message
      wire_bytes = len(text_message.encode("utf-8"))
    parse_start = time.perf_counter()
    parsed = json.loads(text_message)
    parse_end = time.perf_counter()
    return parsed, recv_time, parse_end - parse_start, wire_bytes

  async def send_command(
    self,
    method: str,
    params: Mapping[str, Any] | None = None,
    *,
    session_id: str | None = None,
    timeout: float = 120.0,
  ) -> tuple[_JsonObject, float, float, int]:
    cmd_id = next(self._id_counter)
    payload_obj: _JsonObject = {
      "id": cmd_id,
      "method": method,
      "params": dict(params) if params is not None else {},
    }
    if session_id is not None:
      payload_obj["sessionId"] = session_id

    start_time = time.perf_counter()
    deadline = time.monotonic() + timeout
    await self._ws.send(json.dumps(payload_obj))

    timeout_message = (
      f"Timed out waiting for response to {method} (id={cmd_id})"
    )
    while True:
      message, recv_time, parse_s, wire_bytes = await self._recv_json(
        deadline, timeout_message
      )
      if message.get("id") == cmd_id:
        if message.get("type") == "error":
          raise RuntimeError(
            f"BiDi command {method} (id={cmd_id}) failed: "
            f"{message.get('error')}: {message.get('message', '')}"
          )
        if "error" in message:
          raise RuntimeError(
            f"Command {method} (id={cmd_id}) failed: {message['error']} "
            f"{message.get('message', '')}"
          )
        return (
          message.get("result", {}),
          (recv_time - start_time) * 1000.0,
          parse_s * 1000.0,
          wire_bytes,
        )
      self._record_event(message)

  async def wait_for_event(
    self,
    predicate: _EventPredicate,
    timeout: float = 120.0,
    *,
    captured: list[_JsonObject] | None = None,
  ) -> _JsonObject:
    if captured is not None:
      for idx, event in enumerate(captured):
        if predicate(event):
          return captured.pop(idx)
    deadline = time.monotonic() + timeout
    while True:
      message, _, _, _ = await self._recv_json(
        deadline, "Timed out waiting for WebSocket event"
      )
      self._record_event(message, exclude=captured)
      if predicate(message):
        return message


def _terminate_process(proc: subprocess.Popen[str]) -> None:
  proc.terminate()
  try:
    proc.wait(timeout=_PROCESS_TERMINATE_TIMEOUT_S)
  except subprocess.TimeoutExpired:
    proc.kill()
    proc.wait(timeout=_PROCESS_KILL_TIMEOUT_S)


def _match_chromedriver_ready(line: str) -> bool | None:
  if any(marker in line for marker in _CHROMEDRIVER_READY_MARKERS):
    return True
  return None


def _match_ws_url(line: str) -> str | None:
  match = _DEVTOOLS_WS_RE.search(line)
  return match.group(1) if match else None


def _matches_method(expected_method: str, message: Mapping[str, Any]) -> bool:
  return message.get("method") == expected_method


def _wait_for_process_output(
  proc: subprocess.Popen[str],
  stream: IO[str] | None,
  match_fn: Callable[[str], _T | None],
  error_prefix: str,
) -> _T:
  ready = threading.Event()
  lock = threading.Lock()
  matched: list[_T] = []
  lines: collections.deque[str] = collections.deque(
    maxlen=_STARTUP_ERROR_TAIL_LINES
  )

  def _drain() -> None:
    try:
      if stream is None:
        return
      for line in stream:
        with lock:
          already_matched = bool(matched)
        if not already_matched:
          stripped = line.rstrip()
          value = match_fn(line)
          with lock:
            if not matched:
              lines.append(stripped)
              if value is not None:
                matched.append(value)
                ready.set()
    finally:
      ready.set()

  threading.Thread(target=_drain, daemon=True).start()
  ready.wait(timeout=_PROCESS_STARTUP_TIMEOUT_S)
  with lock:
    if matched:
      return matched[0]
    tail = "\n".join(lines)
  _terminate_process(proc)
  raise RuntimeError(f"{error_prefix}:\n{tail}")


def _start_chromedriver(
  config: HarnessConfig, port: int
) -> subprocess.Popen[str]:
  if not config.chromedriver_bin:
    raise ValueError("--chromedriver-bin is required for --transport=bidi")
  cmd = [os.path.abspath(config.chromedriver_bin), f"--port={port}"]
  if config.bidi_mapper_path:
    cmd.append(f"--bidi-mapper-path={os.path.abspath(config.bidi_mapper_path)}")
  proc = subprocess.Popen(
    cmd,
    stdout=subprocess.PIPE,
    stderr=subprocess.STDOUT,
    text=True,
    encoding="utf-8",
    errors="replace",
    bufsize=1,
  )
  _wait_for_process_output(
    proc,
    proc.stdout,
    _match_chromedriver_ready,
    "ChromeDriver failed to become ready",
  )
  return proc


def _start_cdp_browser(
  config: HarnessConfig, user_data_dir: str
) -> tuple[subprocess.Popen[str], str]:
  browser_bin = os.path.abspath(config.browser_bin)
  is_content_shell = os.path.basename(browser_bin).startswith("content_shell")
  cmd = [
    browser_bin,
    "--remote-debugging-port=0",
    f"--user-data-dir={user_data_dir}",
    *_common_chrome_args(config, is_content_shell=is_content_shell),
    "about:blank",
  ]
  proc = subprocess.Popen(
    cmd,
    stdout=subprocess.DEVNULL,
    stderr=subprocess.PIPE,
    text=True,
    encoding="utf-8",
    errors="replace",
    bufsize=1,
  )
  ws_url = _wait_for_process_output(
    proc,
    proc.stderr,
    _match_ws_url,
    "Browser failed to emit DevTools WebSocket URL",
  )
  return proc, ws_url


async def _write_trace_stream(
  send_browser_cdp: _SendBrowserCdp, stream_handle: str, out_path: str
) -> None:
  try:
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "wb") as out_file:
      while True:
        chunk = await send_browser_cdp("IO.read", {"handle": stream_handle})
        data = chunk.get("data", "")
        if chunk.get("base64Encoded"):
          out_file.write(base64.b64decode(data))
        else:
          out_file.write(data.encode("utf-8"))
        if chunk.get("eof"):
          break
  finally:
    await send_browser_cdp("IO.close", {"handle": stream_handle})


async def _connect_websocket_with_retry(
  ws_url: str, attempts: int = 20, delay_s: float = 0.1
) -> _WebSocketProtocol:
  if attempts < 1:
    raise ValueError("attempts must be >= 1")
  websockets_mod = _import_websockets()
  for attempt in range(attempts):
    try:
      return await websockets_mod.connect(
        ws_url, max_size=None, ping_interval=None
      )
    except OSError:
      if attempt + 1 >= attempts:
        raise
      await asyncio.sleep(delay_s)
  raise RuntimeError(f"Failed to connect to {ws_url}")


class _BidiTransport:
  """WebDriver BiDi transport adapter for `_run_session`."""

  name = "bidi"
  trace_complete_method = "goog:cdp.Tracing.tracingComplete"

  def __init__(
    self, client: _JsonRpcClient, config: HarnessConfig, context_id: str
  ) -> None:
    self.client = client
    self._config = config
    self._context_id = context_id
    self._cmd_params: _JsonObject = _substitute_template(
      config.params, {"${context}": context_id}
    )

  def extra_result_fields(self) -> _JsonObject:
    return {
      "chromedriver_bin": os.path.abspath(self._config.chromedriver_bin or ""),
      "bidi_mapper_path": self._config.bidi_mapper_path,
    }

  async def navigate(self, url: str) -> None:
    await self.client.send_command(
      "browsingContext.navigate",
      {"context": self._context_id, "url": url, "wait": "complete"},
      timeout=self._config.timeout,
    )

  async def evaluate_js(self, expression: str, label: str) -> None:
    eval_res, _, _, _ = await self.client.send_command(
      "script.evaluate",
      {
        "expression": expression,
        "target": {"context": self._context_id},
        "awaitPromise": True,
        "resultOwnership": "none",
      },
      timeout=self._config.timeout,
    )
    if eval_res.get("type") == "exception":
      raise RuntimeError(f"{label} threw: {eval_res.get('exceptionDetails')}")

  async def disable_ax(self) -> None:
    # Query the live page CDP session each time because cross-origin
    # navigations (e.g. about:blank -> http) may swap RenderFrameHost /
    # CDP session IDs.
    session_res, _, _, _ = await self.client.send_command(
      "goog:cdp.getSession",
      {"context": self._context_id},
      timeout=self._config.timeout,
    )
    page_cdp_session = session_res.get("session")
    if not page_cdp_session:
      raise RuntimeError(
        "goog:cdp.getSession did not return a page CDP session for context "
        f"{self._context_id!r}: {session_res}"
      )
    await self.client.send_command(
      "goog:cdp.sendCommand",
      {
        "method": "Accessibility.disable",
        "params": {},
        "session": page_cdp_session,
      },
      timeout=self._config.timeout,
    )

  async def send_target_command(
    self,
  ) -> tuple[_JsonObject, float, float, int]:
    return await self.client.send_command(
      self._config.method, self._cmd_params, timeout=self._config.timeout
    )

  async def prepare_tracing(self) -> None:
    await self.client.send_command(
      "session.subscribe",
      {"events": [self.trace_complete_method]},
      timeout=self._config.timeout,
    )

  async def send_browser_cdp(
    self, method: str, params: Mapping[str, Any]
  ) -> _JsonObject:
    res, _, _, _ = await self.client.send_command(
      "goog:cdp.sendCommand",
      {"method": method, "params": dict(params)},
      timeout=self._config.timeout,
    )
    return res.get("result", {})

  def extract_trace_stream(self, event: Mapping[str, Any]) -> str | None:
    return event.get("params", {}).get("params", {}).get("stream")


class _CdpTransport:
  """Raw DevTools Protocol transport adapter for `_run_session`."""

  name = "cdp"
  trace_complete_method = "Tracing.tracingComplete"

  def __init__(
    self, client: _JsonRpcClient, config: HarnessConfig, page_session_id: str
  ) -> None:
    self.client = client
    self._config = config
    self._page_session_id = page_session_id

  def extra_result_fields(self) -> _JsonObject:
    return {}

  def _is_load_event(self, message: Mapping[str, Any]) -> bool:
    return (
      message.get("method") == "Page.loadEventFired"
      and message.get("sessionId") == self._page_session_id
    )

  async def navigate(self, url: str) -> None:
    with self.client.capture_events(self._is_load_event) as load_events:
      nav_res, _, _, _ = await self.client.send_command(
        "Page.navigate",
        {"url": url},
        session_id=self._page_session_id,
        timeout=self._config.timeout,
      )
      error_text = nav_res.get("errorText")
      if error_text:
        raise RuntimeError(f"Page.navigate to {url} failed: {error_text}")
      await self.client.wait_for_event(
        self._is_load_event, timeout=self._config.timeout, captured=load_events
      )

  async def evaluate_js(self, expression: str, label: str) -> None:
    eval_res, _, _, _ = await self.client.send_command(
      "Runtime.evaluate",
      {
        "expression": expression,
        "awaitPromise": True,
        "returnByValue": True,
      },
      session_id=self._page_session_id,
      timeout=self._config.timeout,
    )
    if "exceptionDetails" in eval_res:
      raise RuntimeError(f"{label} threw: {eval_res['exceptionDetails']}")

  async def disable_ax(self) -> None:
    await self.client.send_command(
      "Accessibility.disable",
      {},
      session_id=self._page_session_id,
      timeout=self._config.timeout,
    )

  async def send_target_command(
    self,
  ) -> tuple[_JsonObject, float, float, int]:
    return await self.client.send_command(
      self._config.method,
      self._config.params,
      session_id=self._page_session_id,
      timeout=self._config.timeout,
    )

  async def prepare_tracing(self) -> None:
    return None

  async def send_browser_cdp(
    self, method: str, params: Mapping[str, Any]
  ) -> _JsonObject:
    res, _, _, _ = await self.client.send_command(
      method, params, timeout=self._config.timeout
    )
    return res

  def extract_trace_stream(self, event: Mapping[str, Any]) -> str | None:
    return event.get("params", {}).get("stream")


async def _navigate_and_setup(
  transport: _Transport, config: HarnessConfig, url: str
) -> None:
  await transport.navigate(url)
  if config.setup_js and url != "about:blank":
    await transport.evaluate_js(config.setup_js, "setup_js")


async def _prepare_iteration(
  transport: _Transport,
  config: HarnessConfig,
  target_url: str,
  *,
  is_first: bool,
) -> None:
  match config.isolation:
    case "cold-navigate":
      if not is_first:
        await transport.disable_ax()
        await _navigate_and_setup(transport, config, "about:blank")
      await _navigate_and_setup(transport, config, target_url)
    case "cold-disable-ax":
      if is_first:
        await _navigate_and_setup(transport, config, target_url)
      else:
        await transport.disable_ax()
    case "warm":
      if is_first:
        await _navigate_and_setup(transport, config, target_url)
    case _:
      raise ValueError(f"Unknown isolation: {config.isolation}")
  if config.pre_iter_js:
    await transport.evaluate_js(config.pre_iter_js, "pre_iter_js")


def _serialize_sample(sample: IterationSample) -> _JsonObject:
  serialized = dataclasses.asdict(sample)
  serialized["wall_ms"] = round(sample.wall_ms, 4)
  serialized["parse_ms"] = round(sample.parse_ms, 4)
  return serialized


async def _measure_once(
  transport: _Transport, config: HarnessConfig, *, traced: bool
) -> IterationSample:
  res, wall_ms, parse_ms, wire_bytes = await transport.send_target_command()
  node_count, unignored = _count_nodes(res, config.count_nodes_mode)
  return IterationSample(
    wall_ms=wall_ms,
    parse_ms=parse_ms,
    wire_bytes=wire_bytes,
    node_count=node_count,
    unignored_node_count=unignored,
    traced=traced,
  )


async def _capture_trace(
  transport: _Transport,
  config: HarnessConfig,
  target_url: str,
  trace_out: str,
  *,
  is_first: bool,
) -> IterationSample:
  # Run a separate traced pass after all timed samples finish so tracing
  # overhead never contaminates `summary.wall_ms`.
  await _prepare_iteration(transport, config, target_url, is_first=is_first)
  await transport.prepare_tracing()

  is_trace_complete = functools.partial(
    _matches_method, transport.trace_complete_method
  )
  with transport.client.capture_events(is_trace_complete) as trace_events:
    await transport.send_browser_cdp(
      "Tracing.start",
      {
        "categories": _DEFAULT_TRACE_CATEGORIES,
        "transferMode": "ReturnAsStream",
        "streamFormat": "json",
      },
    )
    traced_sample = await _measure_once(transport, config, traced=True)
    await transport.send_browser_cdp("Tracing.end", {})
    complete_event = await transport.client.wait_for_event(
      is_trace_complete, timeout=config.timeout, captured=trace_events
    )
  stream_handle = transport.extract_trace_stream(complete_event)
  if not stream_handle:
    raise RuntimeError(
      f"{transport.trace_complete_method} did not include a trace stream "
      f"handle: {complete_event}"
    )
  await _write_trace_stream(
    transport.send_browser_cdp, stream_handle, trace_out
  )
  return traced_sample


def _check_bidi_payload_warning(
  transport_name: str, samples: Sequence[IterationSample]
) -> list[str]:
  if transport_name != "bidi":
    return []
  max_wire_bytes = max((sample.wire_bytes for sample in samples), default=0)
  if max_wire_bytes <= _CHROME_DRIVER_MAX_INCOMING_BYTES:
    return []
  max_mib = max_wire_bytes / (1024 * 1024)
  warning = (
    f"BiDi response reached {max_wire_bytes} bytes ({max_mib:.2f} MiB), "
    f"exceeding chrome.driver's 64 MiB "
    f"({_CHROME_DRIVER_MAX_INCOMING_BYTES} bytes) incoming message cap."
  )
  print(f"WARNING: {warning}", file=sys.stderr)
  return [warning]


async def _run_session(
  transport: _Transport,
  config: HarnessConfig,
  target_url: str,
) -> _JsonObject:
  total_runs = config.warmup + config.iterations
  warmup_samples: list[IterationSample] = []
  samples: list[IterationSample] = []

  for idx in range(total_runs):
    await _prepare_iteration(transport, config, target_url, is_first=(idx == 0))
    sample = await _measure_once(transport, config, traced=False)
    if idx >= config.warmup:
      samples.append(sample)
    else:
      warmup_samples.append(sample)

  traced_sample: IterationSample | None = None
  if config.trace_out:
    traced_sample = await _capture_trace(
      transport,
      config,
      target_url,
      config.trace_out,
      is_first=(total_runs == 0),
    )

  all_samples = list(warmup_samples) + list(samples)
  if traced_sample is not None:
    all_samples.append(traced_sample)
  warnings = _check_bidi_payload_warning(transport.name, all_samples)

  return {
    "transport": transport.name,
    "method": config.method,
    "isolation": config.isolation,
    "url": target_url,
    "browser_bin": os.path.abspath(config.browser_bin),
    **transport.extra_result_fields(),
    "warmup": config.warmup,
    "iterations": config.iterations,
    "trace_out": config.trace_out,
    "warmup_samples": [_serialize_sample(sample) for sample in warmup_samples],
    "traced_sample": (
      _serialize_sample(traced_sample) if traced_sample is not None else None
    ),
    "summary": _summarize_samples(samples),
    "warnings": warnings,
  }


async def _run_bidi(config: HarnessConfig, target_url: str) -> _JsonObject:
  port = _pick_free_port()
  proc = _start_chromedriver(config, port)
  try:
    ws = await _connect_websocket_with_retry(f"ws://127.0.0.1:{port}/session")
    try:
      client = _JsonRpcClient(ws)
      capabilities: _JsonObject = {
        "webSocketUrl": True,
        "goog:chromeOptions": {
          "binary": os.path.abspath(config.browser_bin),
          "args": _common_chrome_args(config, is_content_shell=False),
        },
      }
      await client.send_command(
        "session.new",
        {"capabilities": {"alwaysMatch": capabilities}},
        timeout=max(config.timeout, _SESSION_NEW_MIN_TIMEOUT_S),
      )
      try:
        tree_res, _, _, _ = await client.send_command(
          "browsingContext.getTree", {}, timeout=config.timeout
        )
        contexts = tree_res.get("contexts")
        if not contexts:
          raise RuntimeError(
            "BiDi browsingContext.getTree returned no contexts"
          )
        context_id = contexts[0]["context"]
        transport = _BidiTransport(client, config, context_id)
        return await _run_session(transport, config, target_url)
      finally:
        # Best-effort session cleanup before closing the socket and
        # terminating ChromeDriver; ignore transport failures so a closed
        # socket never masks the primary benchmark error.
        try:
          await client.send_command(
            "session.end", {}, timeout=_SESSION_END_TIMEOUT_S
          )
        except _session_end_exceptions():
          pass
    finally:
      await ws.close()
  finally:
    _terminate_process(proc)


async def _run_cdp(config: HarnessConfig, target_url: str) -> _JsonObject:
  websockets_mod = _import_websockets()
  with tempfile.TemporaryDirectory(prefix="bidi_perf_cdp_") as user_data_dir:
    proc, browser_ws_url = _start_cdp_browser(config, user_data_dir)
    try:
      async with websockets_mod.connect(
        browser_ws_url, max_size=None, ping_interval=None
      ) as ws:
        client = _JsonRpcClient(ws)
        targets_res, _, _, _ = await client.send_command(
          "Target.getTargets", {}, timeout=config.timeout
        )
        page_target_id = next(
          (
            info["targetId"]
            for info in targets_res.get("targetInfos", [])
            if info.get("type") == "page"
          ),
          None,
        )
        if page_target_id is None:
          created, _, _, _ = await client.send_command(
            "Target.createTarget",
            {"url": "about:blank"},
            timeout=config.timeout,
          )
          page_target_id = created["targetId"]

        attach_res, _, _, _ = await client.send_command(
          "Target.attachToTarget",
          {"targetId": page_target_id, "flatten": True},
          timeout=config.timeout,
        )
        page_session_id = attach_res["sessionId"]

        for domain_enable in ("Page.enable", "Runtime.enable"):
          await client.send_command(
            domain_enable,
            {},
            session_id=page_session_id,
            timeout=config.timeout,
          )

        transport = _CdpTransport(client, config, page_session_id)
        return await _run_session(transport, config, target_url)
    finally:
      _terminate_process(proc)


def run_benchmark(config: HarnessConfig) -> _JsonObject:
  """Executes the configured BiDi or CDP benchmark and returns the report.

  Args:
    config: Validated benchmark run configuration.

  Returns:
    JSON-serializable report dictionary containing metadata, warmup samples,
    optional traced sample, summary statistics, and warnings.

  Raises:
    ValueError: If target page arguments or transport/isolation config are
      invalid.
    RuntimeError: If browser/ChromeDriver startup, page navigation, JS hooks,
      or WebSocket commands fail.
  """
  if config.url and (config.serve_dir or config.page_path):
    raise ValueError(
      "--url is mutually exclusive with --serve-dir and --page-path"
    )
  if config.serve_dir:
    if not config.page_path:
      raise ValueError("--page-path is required when --serve-dir is set")
    with _LocalStaticServer(config.serve_dir) as server:
      rel_path = config.page_path.lstrip("/")
      target_url = f"http://127.0.0.1:{server.port}/{rel_path}"
      result = _dispatch(config, target_url)
  elif config.url:
    result = _dispatch(config, config.url)
  elif config.page_path:
    raise ValueError("--serve-dir is required when --page-path is set")
  else:
    raise ValueError(
      "Either --url or (--serve-dir and --page-path) is required"
    )

  if config.json_out:
    os.makedirs(
      os.path.dirname(os.path.abspath(config.json_out)), exist_ok=True
    )
    with open(config.json_out, "w", encoding="utf-8") as out_file:
      json.dump(result, out_file, indent=2)
      out_file.write("\n")
  return result


def _dispatch(config: HarnessConfig, target_url: str) -> _JsonObject:
  if config.transport == "bidi":
    return asyncio.run(_run_bidi(config, target_url))
  if config.transport == "cdp":
    return asyncio.run(_run_cdp(config, target_url))
  raise ValueError(f"Unsupported transport: {config.transport}")


def _build_arg_parser() -> argparse.ArgumentParser:
  doc = (__doc__ or "").strip()
  summary, _, details = doc.partition("\n\n")
  parser = argparse.ArgumentParser(
    description=summary,
    epilog=details or None,
    formatter_class=argparse.RawDescriptionHelpFormatter,
  )

  transport_group = parser.add_argument_group("Transport and binaries")
  transport_group.add_argument(
    "--transport",
    choices=("bidi", "cdp"),
    required=True,
    help="Transport layer to measure.",
  )
  transport_group.add_argument(
    "--method",
    required=True,
    help="BiDi or CDP command method name.",
  )
  transport_group.add_argument(
    "--params-json",
    default="{}",
    help=(
      "JSON object of command params (default: {}). "
      "${context} expands to the active BiDi browsing context ID."
    ),
  )
  transport_group.add_argument(
    "--browser-bin",
    required=True,
    help="Path to Chrome or content_shell executable.",
  )
  transport_group.add_argument(
    "--chromedriver-bin",
    default=None,
    help="Path to chromedriver executable (required for --transport=bidi).",
  )
  transport_group.add_argument(
    "--bidi-mapper-path",
    default=None,
    help="Optional override path to mapperTab.js.",
  )
  transport_group.add_argument(
    "--extra-chrome-arg",
    action="append",
    default=[],
    help="Extra browser CLI argument (repeatable).",
  )

  target_group = parser.add_argument_group(
    "Target page",
    "Pass either --url or both --serve-dir and --page-path.",
  )
  target_group.add_argument("--url", default=None, help="Target page URL.")
  target_group.add_argument(
    "--serve-dir",
    default=None,
    help="Local directory to serve via ephemeral HTTP server.",
  )
  target_group.add_argument(
    "--page-path",
    default=None,
    help="Relative path (and optional query string) under --serve-dir.",
  )

  loop_group = parser.add_argument_group("Loop and isolation")
  loop_group.add_argument(
    "--isolation",
    choices=("cold-navigate", "cold-disable-ax", "warm"),
    default="cold-navigate",
    help=(
      "Per-iteration isolation mode; see Isolation modes below "
      "(default: cold-navigate)."
    ),
  )
  loop_group.add_argument(
    "--warmup",
    type=int,
    default=1,
    help="Number of warmup iterations (default: 1).",
  )
  loop_group.add_argument(
    "--iterations",
    type=int,
    default=5,
    help="Number of timed iterations (default: 5).",
  )
  loop_group.add_argument(
    "--timeout",
    type=float,
    default=120.0,
    help="Per-command WebSocket timeout in seconds (default: 120.0).",
  )
  loop_group.add_argument(
    "--setup-js",
    default=None,
    help="JS expression awaited after each page load.",
  )
  loop_group.add_argument(
    "--pre-iter-js",
    default=None,
    help="JS expression awaited immediately before each command.",
  )

  output_group = parser.add_argument_group("Output and tracing")
  output_group.add_argument(
    "--count-nodes-mode",
    choices=("none", "cdp-nodes", "bidi-tree"),
    default="none",
    help="Optional node-counting mode for the response (default: none).",
  )
  output_group.add_argument(
    "--trace-out",
    default=None,
    help="Optional output path for Chrome Tracing JSON.",
  )
  output_group.add_argument(
    "--json-out",
    default=None,
    help="Optional output path for machine-readable JSON results.",
  )
  return parser


def _parse_config(argv: Sequence[str] | None = None) -> HarnessConfig:
  args = _build_arg_parser().parse_args(argv)
  params = json.loads(args.params_json)
  if not isinstance(params, dict):
    raise ValueError("--params-json must decode to a JSON object")
  if args.warmup < 0:
    raise ValueError("--warmup must be >= 0")
  if args.iterations < 0:
    raise ValueError("--iterations must be >= 0")
  if args.timeout <= 0:
    raise ValueError("--timeout must be > 0")
  return HarnessConfig(
    transport=args.transport,
    method=args.method,
    params=params,
    browser_bin=args.browser_bin,
    chromedriver_bin=args.chromedriver_bin,
    bidi_mapper_path=args.bidi_mapper_path,
    url=args.url,
    serve_dir=args.serve_dir,
    page_path=args.page_path,
    isolation=args.isolation,
    warmup=args.warmup,
    iterations=args.iterations,
    timeout=args.timeout,
    setup_js=args.setup_js,
    pre_iter_js=args.pre_iter_js,
    extra_chrome_args=tuple(args.extra_chrome_arg),
    count_nodes_mode=args.count_nodes_mode,
    trace_out=args.trace_out,
    json_out=args.json_out,
  )


def main(argv: Sequence[str] | None = None) -> int:
  """CLI entry point for the BiDi and raw CDP benchmark harness.

  Args:
    argv: Command-line arguments excluding the program name. When None, parses
      `sys.argv[1:]`.

  Returns:
    Process exit code (0 on success).
  """
  result = run_benchmark(_parse_config(argv))
  print(json.dumps(result, indent=2))
  return 0


if __name__ == "__main__":
  sys.exit(main())
