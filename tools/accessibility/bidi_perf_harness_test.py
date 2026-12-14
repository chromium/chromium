#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Unit tests for bidi_perf_harness.py."""

import asyncio
import base64
import contextlib
import inspect
import io
import json
import os
import shlex
import subprocess
import tempfile
import time
import unittest
from unittest import mock
import urllib.request

import bidi_perf_harness as harness


def _make_fake_proc():
  return mock.create_autospec(subprocess.Popen, instance=True)


class _FakeWebSocket:
  """In-memory async WebSocket stub matching `websockets` protocol objects."""

  def __init__(self, responses):
    self.sent = []
    self.closed = False
    self._responses = list(responses)

  async def close(self):
    self.closed = True

  async def send(self, message):
    if self.closed:
      raise RuntimeError("WebSocket is already closed")
    self.sent.append(json.loads(message))

  async def recv(self):
    if self.closed:
      raise RuntimeError("WebSocket is already closed")
    if not self._responses:
      await asyncio.Event().wait()
    item = self._responses.pop(0)
    if callable(item):
      item = await item()
    return item


class _FakeConnect:
  """Stub matching `websockets.connect`: awaitable and async context manager."""

  def __init__(self, connect_impl, url):
    self._connect_impl = connect_impl
    self._url = url
    self._ws = None

  async def _open(self):
    result = self._connect_impl(self._url)
    if inspect.isawaitable(result):
      result = await result
    self._ws = result
    return result

  def __await__(self):
    return self._open().__await__()

  async def __aenter__(self):
    return await self

  async def __aexit__(self, exc_type, exc, tb):
    del exc_type, exc, tb
    if self._ws is not None:
      await self._ws.close()


class _FakeWebsocketsModule:
  """Minimal stub for the lazy-imported `websockets` package."""

  def __init__(self, connect_impl):
    self._connect_impl = connect_impl
    self.calls = []

  def connect(self, url, *, max_size=None, ping_interval=None):
    self.calls.append((url, max_size, ping_interval))
    return _FakeConnect(self._connect_impl, url)


class BidiPerfHarnessTest(unittest.TestCase):
  def test_substitute_template_recurses(self):
    template = {
      "context": "${context}",
      "nested": ["prefix-${context}", 42, {"key": "${context}"}],
    }
    actual = harness._substitute_template(template, {"${context}": "ctx-1"})
    self.assertEqual(
      actual,
      {
        "context": "ctx-1",
        "nested": ["prefix-ctx-1", 42, {"key": "ctx-1"}],
      },
    )

  def test_count_nodes_modes(self):
    self.assertEqual(harness._count_nodes({"nodes": []}, "none"), (None, None))
    cdp_res = {
      "nodes": [
        {"nodeId": "1", "ignored": False},
        {"nodeId": "2", "ignored": True},
        {"nodeId": "3"},
      ]
    }
    self.assertEqual(harness._count_nodes(cdp_res, "cdp-nodes"), (3, 2))
    bidi_res = {
      "root": {
        "role": "RootWebArea",
        "children": [
          {"role": "button"},
          {"role": "group", "children": [{"role": "link"}]},
        ],
      }
    }
    self.assertEqual(harness._count_nodes(bidi_res, "bidi-tree"), (4, 4))
    with self.assertRaisesRegex(ValueError, "Unsupported count_nodes_mode"):
      harness._count_nodes({}, "unknown")

  def test_percentile_and_summarize_samples(self):
    self.assertEqual(harness._percentile([], 0.5), 0.0)
    self.assertEqual(harness._percentile([7.5], 0.95), 7.5)
    self.assertAlmostEqual(
      harness._percentile([10.0, 20.0, 30.0, 40.0], 0.5), 25.0
    )

    samples = [
      harness.IterationSample(
        wall_ms=10.0,
        parse_ms=1.0,
        wire_bytes=2048,
        node_count=10,
        unignored_node_count=6,
        traced=False,
      ),
      harness.IterationSample(
        wall_ms=30.0,
        parse_ms=3.0,
        wire_bytes=4096,
        node_count=12,
        unignored_node_count=8,
        traced=False,
      ),
    ]
    summary = harness._summarize_samples(samples)
    self.assertEqual(summary["count"], 2)
    self.assertFalse(summary["traced"])
    self.assertEqual(summary["wall_ms"]["p50"], 20.0)
    self.assertEqual(summary["wire_bytes"]["kb_p50"], 3.0)
    self.assertEqual(summary["node_count"], 12)
    self.assertEqual(summary["unignored_node_count"], 8)

  def test_common_chrome_args(self):
    cfg = harness.HarnessConfig(
      transport="cdp",
      method="Accessibility.getFullAXTree",
      params={},
      browser_bin="/tmp/chrome",
      extra_chrome_args=("--enable-features=Foo",),
    )
    chrome_args = harness._common_chrome_args(cfg, is_content_shell=False)
    self.assertIn("--headless=new", chrome_args)
    self.assertIn("--window-size=1280,800", chrome_args)
    self.assertNotIn("--js-flags=--expose_gc", chrome_args)
    self.assertIn("--enable-features=Foo", chrome_args)

    shell_args = harness._common_chrome_args(cfg, is_content_shell=True)
    self.assertNotIn("--headless=new", shell_args)
    self.assertNotIn("--no-first-run", shell_args)
    self.assertNotIn("--js-flags=--expose_gc", shell_args)
    self.assertIn("--window-size=1280,800", shell_args)
    self.assertIn("--enable-features=Foo", shell_args)

  def test_local_static_server_serves_file(self):
    with tempfile.TemporaryDirectory() as tmpdir:
      index_path = os.path.join(tmpdir, "index.html")
      with open(index_path, "w", encoding="utf-8") as handle:
        handle.write("<h1>hello</h1>")
      with harness._LocalStaticServer(tmpdir) as server:
        url = f"http://127.0.0.1:{server.port}/index.html"
        with urllib.request.urlopen(url, timeout=5) as resp:
          body = resp.read().decode("utf-8")
      self.assertEqual(body, "<h1>hello</h1>")

  def test_json_rpc_client_drops_unsolicited_events(self):
    noise = [
      json.dumps({"method": "Accessibility.nodesUpdated", "params": {"i": idx}})
      for idx in range(50)
    ]
    reply_text = json.dumps({"id": 1, "result": {"label": "caf\u00e9"}})
    ws = _FakeWebSocket(noise + [reply_text])
    client = harness._JsonRpcClient(ws)

    result, wall_ms, parse_ms, wire_bytes = asyncio.run(
      client.send_command("Test.echo", {"x": 1}, session_id="s1")
    )
    self.assertEqual(result, {"label": "caf\u00e9"})
    self.assertGreaterEqual(wall_ms, 0.0)
    self.assertGreaterEqual(parse_ms, 0.0)
    self.assertEqual(wire_bytes, len(reply_text.encode("utf-8")))
    self.assertEqual(ws.sent[0]["sessionId"], "s1")
    self.assertEqual(client._event_filters, [])

    def is_nodes_updated(event):
      return event.get("method") == "Accessibility.nodesUpdated"

    with self.assertRaisesRegex(asyncio.TimeoutError, "WebSocket event"):
      asyncio.run(client.wait_for_event(is_nodes_updated, timeout=0.02))

  def test_json_rpc_client_captures_event_arriving_before_wait(self):
    ws = _FakeWebSocket(
      [
        json.dumps({"method": "Accessibility.nodesUpdated", "params": {}}),
        json.dumps({"method": "Page.loadEventFired", "params": {"seq": 1}}),
        json.dumps({"method": "Runtime.executionContextCreated", "params": {}}),
        json.dumps({"id": 1, "result": {}}),
      ]
    )
    client = harness._JsonRpcClient(ws)

    def is_load(event):
      return event.get("method") == "Page.loadEventFired"

    async def run_early():
      with client.capture_events(is_load) as captured:
        await client.send_command("Page.navigate", {"url": "https://a/"})
        self.assertEqual(len(captured), 1)
        event = await client.wait_for_event(is_load, captured=captured)
        self.assertEqual(captured, [])
      return event

    received = asyncio.run(run_early())
    self.assertEqual(received["params"], {"seq": 1})
    self.assertEqual(client._event_filters, [])

  def test_json_rpc_client_delivers_event_arriving_during_wait(self):
    ws = _FakeWebSocket(
      [
        json.dumps({"id": 1, "result": {}}),
        json.dumps({"method": "Accessibility.nodesUpdated", "params": {}}),
        json.dumps({"method": "Tracing.tracingComplete", "params": {"s": "9"}}),
      ]
    )
    client = harness._JsonRpcClient(ws)

    def is_trace_done(event):
      return event.get("method") == "Tracing.tracingComplete"

    async def run_late():
      with client.capture_events(is_trace_done) as captured:
        await client.send_command("Tracing.end", {})
        self.assertEqual(captured, [])
        event = await client.wait_for_event(is_trace_done, captured=captured)
        self.assertEqual(captured, [])
      return event

    received = asyncio.run(run_late())
    self.assertEqual(received["params"], {"s": "9"})
    self.assertEqual(client._event_filters, [])

  def test_json_rpc_client_errors_and_bounded_timeout(self):
    cdp_err_ws = _FakeWebSocket(
      [json.dumps({"id": 1, "error": {"code": -32000, "message": "boom"}})]
    )
    with self.assertRaisesRegex(RuntimeError, "boom"):
      asyncio.run(harness._JsonRpcClient(cdp_err_ws).send_command("CDP.fail"))

    bidi_err_ws = _FakeWebSocket(
      [
        json.dumps(
          {
            "id": 1,
            "type": "error",
            "error": "unknown error",
            "message": "bad ctx",
          }
        )
      ]
    )
    with self.assertRaisesRegex(RuntimeError, "bad ctx"):
      asyncio.run(harness._JsonRpcClient(bidi_err_ws).send_command("BiDi.fail"))

    async def slow_event():
      await asyncio.sleep(0.03)
      return json.dumps({"method": "Noise.event"})

    timeout_ws = _FakeWebSocket([slow_event] * 10)
    with self.assertRaisesRegex(asyncio.TimeoutError, "Slow.cmd"):
      asyncio.run(
        harness._JsonRpcClient(timeout_ws).send_command(
          "Slow.cmd", timeout=0.05
        )
      )

  def test_wait_for_process_output_match_eof_timeout_and_bounded_tail(self):
    fake_proc = _make_fake_proc()
    stream = io.StringIO("boot\nDevTools listening on ws://127.0.0.1:9/b\nmore")
    ws_url = harness._wait_for_process_output(
      fake_proc, stream, harness._match_ws_url, "err"
    )
    self.assertEqual(ws_url, "ws://127.0.0.1:9/b")
    fake_proc.terminate.assert_not_called()

    # Early EOF must fail fast (not wait 30s) and keep only the last N lines.
    eof_proc = _make_fake_proc()
    many_lines = "".join(f"line-{idx}\n" for idx in range(50))
    start = time.monotonic()
    with mock.patch.object(
      harness, "_terminate_process", autospec=True
    ) as mock_term:
      with self.assertRaisesRegex(
        RuntimeError, r"(?s)startup failed:\nline-30\n.*line-49$"
      ) as ctx:
        harness._wait_for_process_output(
          eof_proc,
          io.StringIO(many_lines),
          harness._match_ws_url,
          "startup failed",
        )
      elapsed = time.monotonic() - start
      self.assertLess(elapsed, 2.0)
      self.assertNotIn("line-29", str(ctx.exception))
      mock_term.assert_called_once_with(eof_proc)

    # Stalled pipe triggers startup timeout and terminates child.
    r_fd, w_fd = os.pipe()
    timeout_proc = _make_fake_proc()
    with os.fdopen(r_fd, "r", encoding="utf-8") as read_pipe:
      try:
        with (
          mock.patch.object(harness, "_PROCESS_STARTUP_TIMEOUT_S", 0.05),
          mock.patch.object(
            harness, "_terminate_process", autospec=True
          ) as mock_term,
        ):
          with self.assertRaisesRegex(RuntimeError, "timed out"):
            harness._wait_for_process_output(
              timeout_proc, read_pipe, harness._match_ws_url, "timed out"
            )
          mock_term.assert_called_once_with(timeout_proc)
      finally:
        # Close write end first so the background drain thread receives EOF
        # before `read_pipe.close()` acquires the file lock on context exit.
        os.close(w_fd)

  def test_terminate_process_graceful_and_kill_fallback(self):
    graceful_proc = _make_fake_proc()
    harness._terminate_process(graceful_proc)
    graceful_proc.terminate.assert_called_once_with()
    graceful_proc.wait.assert_called_once_with(
      timeout=harness._PROCESS_TERMINATE_TIMEOUT_S
    )
    graceful_proc.kill.assert_not_called()

    stubborn_proc = _make_fake_proc()
    stubborn_proc.wait.side_effect = [
      subprocess.TimeoutExpired(cmd="chrome", timeout=10),
      0,
    ]
    harness._terminate_process(stubborn_proc)
    stubborn_proc.terminate.assert_called_once_with()
    stubborn_proc.kill.assert_called_once_with()
    self.assertEqual(
      stubborn_proc.wait.call_args_list,
      [
        mock.call(timeout=harness._PROCESS_TERMINATE_TIMEOUT_S),
        mock.call(timeout=harness._PROCESS_KILL_TIMEOUT_S),
      ],
    )

  def test_start_chromedriver_validates_and_forwards_mapper(self):
    missing_cfg = harness.HarnessConfig(
      transport="bidi",
      method="goog:browsingContext.getAccessibilityTree",
      params={},
      browser_bin="/tmp/chrome",
      chromedriver_bin=None,
    )
    with self.assertRaisesRegex(ValueError, "--chromedriver-bin"):
      harness._start_chromedriver(missing_cfg, 9515)

    fake_proc = _make_fake_proc()
    fake_proc.stdout = io.StringIO("ChromeDriver was started successfully.\n")
    cfg = harness.HarnessConfig(
      transport="bidi",
      method="goog:browsingContext.getAccessibilityTree",
      params={},
      browser_bin="/tmp/chrome",
      chromedriver_bin="/tmp/chromedriver",
      bidi_mapper_path="/tmp/mapperTab.js",
    )
    with mock.patch.object(
      subprocess, "Popen", autospec=True, return_value=fake_proc
    ) as mock_popen:
      proc = harness._start_chromedriver(cfg, 9515)
    self.assertIs(proc, fake_proc)
    launched_cmd = mock_popen.call_args.args[0]
    self.assertIn("--port=9515", launched_cmd)
    self.assertIn(
      f"--bidi-mapper-path={os.path.abspath('/tmp/mapperTab.js')}",
      launched_cmd,
    )

  def test_start_cdp_browser_content_shell_and_ws_url(self):
    fake_proc = _make_fake_proc()
    fake_proc.stderr = io.StringIO(
      "DevTools listening on ws://127.0.0.1:4321/devtools/browser/abc\n"
    )
    cfg = harness.HarnessConfig(
      transport="cdp",
      method="Accessibility.getFullAXTree",
      params={},
      browser_bin="/tmp/content_shell",
    )
    with mock.patch.object(
      subprocess, "Popen", autospec=True, return_value=fake_proc
    ) as mock_popen:
      proc, ws_url = harness._start_cdp_browser(cfg, "/tmp/profile")
    self.assertIs(proc, fake_proc)
    self.assertEqual(ws_url, "ws://127.0.0.1:4321/devtools/browser/abc")
    launched_cmd = mock_popen.call_args.args[0]
    self.assertNotIn("--headless=new", launched_cmd)
    self.assertIn("--remote-debugging-port=0", launched_cmd)

  def test_connect_websocket_with_retry(self):
    with self.assertRaisesRegex(ValueError, "attempts must be >= 1"):
      asyncio.run(
        harness._connect_websocket_with_retry("ws://127.0.0.1:1", attempts=0)
      )

    fake_ws = _FakeWebSocket([])
    calls = {"count": 0}

    async def flaky_connect(_url):
      calls["count"] += 1
      if calls["count"] < 2:
        raise OSError("connection refused")
      return fake_ws

    fake_mod = _FakeWebsocketsModule(flaky_connect)
    with mock.patch.object(
      harness, "_import_websockets", autospec=True, return_value=fake_mod
    ):
      ws = asyncio.run(
        harness._connect_websocket_with_retry(
          "ws://127.0.0.1:1", attempts=3, delay_s=0.001
        )
      )
    self.assertIs(ws, fake_ws)
    self.assertEqual(calls["count"], 2)

    async def always_fail(_url):
      raise OSError("still refused")

    fail_mod = _FakeWebsocketsModule(always_fail)
    with mock.patch.object(
      harness, "_import_websockets", autospec=True, return_value=fail_mod
    ):
      with self.assertRaisesRegex(OSError, "still refused"):
        asyncio.run(
          harness._connect_websocket_with_retry(
            "ws://127.0.0.1:1", attempts=2, delay_s=0.001
          )
        )

  def test_write_trace_stream_closes_handle_on_read_error(self):
    calls = []

    async def failing_send(method, params):
      calls.append((method, dict(params)))
      if method == "IO.read":
        raise RuntimeError("io read failed")
      return {}

    with tempfile.TemporaryDirectory() as tmpdir:
      out_path = os.path.join(tmpdir, "trace.json")
      with self.assertRaisesRegex(RuntimeError, "io read failed"):
        asyncio.run(harness._write_trace_stream(failing_send, "h-1", out_path))
    self.assertEqual(
      calls,
      [("IO.read", {"handle": "h-1"}), ("IO.close", {"handle": "h-1"})],
    )

  def test_cdp_navigate_raises_on_error_text(self):
    ws = _FakeWebSocket(
      [
        json.dumps(
          {"id": 1, "result": {"errorText": "net::ERR_NAME_NOT_RESOLVED"}}
        )
      ]
    )
    cfg = harness.HarnessConfig(
      transport="cdp",
      method="Accessibility.getFullAXTree",
      params={},
      browser_bin="/tmp/chrome",
    )
    transport = harness._CdpTransport(harness._JsonRpcClient(ws), cfg, "sess-1")
    with self.assertRaisesRegex(
      RuntimeError, "Page.navigate.*ERR_NAME_NOT_RESOLVED"
    ):
      asyncio.run(transport.navigate("https://bad.invalid/"))

  def test_run_bidi_raises_on_empty_contexts(self):
    fake_ws = _FakeWebSocket(
      [
        json.dumps({"id": 1, "type": "success", "result": {}}),
        json.dumps({"id": 2, "type": "success", "result": {"contexts": []}}),
        json.dumps({"id": 3, "type": "success", "result": {}}),
      ]
    )
    fake_proc = _make_fake_proc()

    async def fake_connect(_url, attempts=20, delay_s=0.1):
      del attempts, delay_s
      return fake_ws

    cfg = harness.HarnessConfig(
      transport="bidi",
      method="goog:browsingContext.getAccessibilityTree",
      params={"context": "${context}"},
      browser_bin="/tmp/chrome",
      chromedriver_bin="/tmp/chromedriver",
      url="http://127.0.0.1/test.html",
    )
    with (
      mock.patch.object(
        harness, "_start_chromedriver", autospec=True, return_value=fake_proc
      ),
      mock.patch.object(
        harness,
        "_connect_websocket_with_retry",
        autospec=True,
        side_effect=fake_connect,
      ),
      mock.patch.object(
        harness, "_terminate_process", autospec=True
      ) as mock_term,
    ):
      with self.assertRaisesRegex(RuntimeError, "returned no contexts"):
        asyncio.run(harness._run_bidi(cfg, "http://127.0.0.1/test.html"))
      mock_term.assert_called_once_with(fake_proc)
    self.assertTrue(fake_ws.closed)
    self.assertEqual(fake_ws.sent[-1]["method"], "session.end")

  def test_run_bidi_closes_socket_when_session_new_fails(self):
    fake_ws = _FakeWebSocket(
      [
        json.dumps(
          {
            "id": 1,
            "type": "error",
            "error": "session not created",
            "message": "failed to start",
          }
        )
      ]
    )
    fake_proc = _make_fake_proc()
    fake_websockets = _FakeWebsocketsModule(lambda _url: fake_ws)
    cfg = harness.HarnessConfig(
      transport="bidi",
      method="goog:browsingContext.getAccessibilityTree",
      params={"context": "${context}"},
      browser_bin="/tmp/chrome",
      chromedriver_bin="/tmp/chromedriver",
      url="http://127.0.0.1/test.html",
    )
    with (
      mock.patch.object(
        harness,
        "_import_websockets",
        autospec=True,
        return_value=fake_websockets,
      ),
      mock.patch.object(
        harness, "_start_chromedriver", autospec=True, return_value=fake_proc
      ),
      mock.patch.object(
        harness, "_terminate_process", autospec=True
      ) as mock_term,
    ):
      with self.assertRaisesRegex(RuntimeError, "failed to start"):
        asyncio.run(harness._run_bidi(cfg, "http://127.0.0.1/test.html"))
      mock_term.assert_called_once_with(fake_proc)
    self.assertTrue(fake_ws.closed)
    self.assertEqual([msg["method"] for msg in fake_ws.sent], ["session.new"])

  def test_run_bidi_raises_on_setup_js_exception(self):
    fake_ws = _FakeWebSocket(
      [
        json.dumps({"id": 1, "type": "success", "result": {}}),
        json.dumps(
          {
            "id": 2,
            "type": "success",
            "result": {"contexts": [{"context": "ctx-1"}]},
          }
        ),
        json.dumps({"id": 3, "type": "success", "result": {}}),
        json.dumps(
          {
            "id": 4,
            "type": "success",
            "result": {
              "type": "exception",
              "exceptionDetails": {"text": "ReferenceError"},
            },
          }
        ),
        json.dumps({"id": 5, "type": "success", "result": {}}),
      ]
    )
    fake_proc = _make_fake_proc()

    async def fake_connect(_url, attempts=20, delay_s=0.1):
      del attempts, delay_s
      return fake_ws

    cfg = harness.HarnessConfig(
      transport="bidi",
      method="goog:browsingContext.getAccessibilityTree",
      params={"context": "${context}"},
      browser_bin="/tmp/chrome",
      chromedriver_bin="/tmp/chromedriver",
      url="http://127.0.0.1/test.html",
      setup_js="missingFn()",
      warmup=0,
      iterations=1,
    )
    with (
      mock.patch.object(
        harness, "_start_chromedriver", autospec=True, return_value=fake_proc
      ),
      mock.patch.object(
        harness,
        "_connect_websocket_with_retry",
        autospec=True,
        side_effect=fake_connect,
      ),
      mock.patch.object(
        harness, "_terminate_process", autospec=True
      ) as mock_term,
    ):
      with self.assertRaisesRegex(RuntimeError, "setup_js threw"):
        asyncio.run(harness._run_bidi(cfg, "http://127.0.0.1/test.html"))
      mock_term.assert_called_once_with(fake_proc)
    self.assertTrue(fake_ws.closed)
    self.assertEqual(fake_ws.sent[-1]["method"], "session.end")

  def test_run_bidi_full_flow_with_warmup_isolation_and_trace(self):
    bidi_tree = {
      "root": {"role": "RootWebArea", "children": [{"role": "main"}]}
    }
    b64_chunk = base64.b64encode(b'{"traceEvents":[]}').decode("ascii")
    responses = [
      json.dumps({"id": 1, "type": "success", "result": {}}),
      json.dumps(
        {
          "id": 2,
          "type": "success",
          "result": {"contexts": [{"context": "ctx-9"}]},
        }
      ),
      json.dumps({"id": 3, "type": "success", "result": {}}),
      json.dumps({"id": 4, "type": "success", "result": {"type": "success"}}),
      json.dumps({"id": 5, "type": "success", "result": {"type": "success"}}),
      json.dumps(
        {"method": "goog:cdp.Accessibility.nodesUpdated", "params": {}}
      ),
      json.dumps({"id": 6, "type": "success", "result": bidi_tree}),
      json.dumps({"id": 7, "type": "success", "result": {"session": "cdp-1"}}),
      json.dumps({"id": 8, "type": "success", "result": {}}),
      json.dumps({"id": 9, "type": "success", "result": {"type": "success"}}),
      json.dumps({"id": 10, "type": "success", "result": bidi_tree}),
      json.dumps({"id": 11, "type": "success", "result": {"session": "cdp-1"}}),
      json.dumps({"id": 12, "type": "success", "result": {}}),
      json.dumps({"id": 13, "type": "success", "result": {"type": "success"}}),
      json.dumps({"id": 14, "type": "success", "result": bidi_tree}),
      json.dumps({"id": 15, "type": "success", "result": {"session": "cdp-1"}}),
      json.dumps({"id": 16, "type": "success", "result": {}}),
      json.dumps({"id": 17, "type": "success", "result": {"type": "success"}}),
      json.dumps({"id": 18, "type": "success", "result": {}}),
      json.dumps({"id": 19, "type": "success", "result": {}}),
      json.dumps({"id": 20, "type": "success", "result": bidi_tree}),
      json.dumps(
        {
          "method": "goog:cdp.Tracing.tracingComplete",
          "params": {"params": {"stream": "stream-7"}},
        }
      ),
      json.dumps({"id": 21, "type": "success", "result": {}}),
      json.dumps(
        {
          "id": 22,
          "type": "success",
          "result": {
            "result": {
              "data": b64_chunk,
              "base64Encoded": True,
              "eof": True,
            }
          },
        }
      ),
      json.dumps({"id": 23, "type": "success", "result": {"result": {}}}),
      json.dumps({"id": 24, "type": "success", "result": {}}),
    ]
    fake_ws = _FakeWebSocket(responses)
    fake_proc = _make_fake_proc()

    async def fake_connect(_url, attempts=20, delay_s=0.1):
      del attempts, delay_s
      return fake_ws

    with tempfile.TemporaryDirectory() as tmpdir:
      trace_path = os.path.join(tmpdir, "bidi_trace.json")
      cfg = harness.HarnessConfig(
        transport="bidi",
        method="goog:browsingContext.getAccessibilityTree",
        params={"context": "${context}"},
        browser_bin="/tmp/chrome",
        chromedriver_bin="/tmp/chromedriver",
        bidi_mapper_path="/tmp/mapperTab.js",
        url="http://127.0.0.1/test.html",
        isolation="cold-disable-ax",
        warmup=1,
        iterations=2,
        setup_js="window.__setup = 1",
        pre_iter_js="window.__step = 1",
        count_nodes_mode="bidi-tree",
        trace_out=trace_path,
      )
      with (
        mock.patch.object(
          harness, "_start_chromedriver", autospec=True, return_value=fake_proc
        ),
        mock.patch.object(
          harness,
          "_connect_websocket_with_retry",
          autospec=True,
          side_effect=fake_connect,
        ),
        mock.patch.object(
          harness, "_terminate_process", autospec=True
        ) as mock_term,
      ):
        result = asyncio.run(
          harness._run_bidi(cfg, "http://127.0.0.1/test.html")
        )
        mock_term.assert_called_once_with(fake_proc)

      with open(trace_path, "r", encoding="utf-8") as handle:
        self.assertEqual(handle.read(), '{"traceEvents":[]}')

    self.assertEqual(
      list(result.keys()),
      [
        "transport",
        "method",
        "isolation",
        "url",
        "browser_bin",
        "chromedriver_bin",
        "bidi_mapper_path",
        "warmup",
        "iterations",
        "trace_out",
        "warmup_samples",
        "traced_sample",
        "summary",
        "warnings",
      ],
    )
    self.assertEqual(result["warnings"], [])
    self.assertEqual(result["transport"], "bidi")
    self.assertEqual(len(result["warmup_samples"]), 1)
    self.assertEqual(result["summary"]["count"], 2)
    self.assertFalse(result["summary"]["traced"])
    self.assertEqual(result["summary"]["node_count"], 2)
    self.assertTrue(result["traced_sample"]["traced"])
    self.assertEqual(result["traced_sample"]["node_count"], 2)
    target_params = [
      message["params"]
      for message in fake_ws.sent
      if message["method"] == "goog:browsingContext.getAccessibilityTree"
    ]
    self.assertEqual(target_params, [{"context": "ctx-9"}] * 4)
    self.assertTrue(fake_ws.closed)
    self.assertEqual(fake_ws.sent[-1]["method"], "session.end")

  def test_run_cdp_full_flow_with_cold_navigate_and_trace(self):
    cdp_nodes = {
      "nodes": [
        {"nodeId": "1", "ignored": False},
        {"nodeId": "2", "ignored": True},
        {"nodeId": "3", "ignored": False},
      ]
    }
    responses = [
      json.dumps(
        {
          "id": 1,
          "result": {"targetInfos": [{"type": "page", "targetId": "t-1"}]},
        }
      ),
      json.dumps({"id": 2, "result": {"sessionId": "sess-1"}}),
      json.dumps({"id": 3, "result": {}}),
      json.dumps({"id": 4, "result": {}}),
      json.dumps({"method": "Page.loadEventFired", "sessionId": "sess-1"}),
      json.dumps({"id": 5, "result": {}}),
      json.dumps({"id": 6, "result": {}}),
      json.dumps({"id": 7, "result": {}}),
      json.dumps(
        {"method": "Accessibility.nodesUpdated", "sessionId": "sess-1"}
      ),
      json.dumps({"id": 8, "result": cdp_nodes}),
      json.dumps({"id": 9, "result": {}}),
      json.dumps({"id": 10, "result": {}}),
      json.dumps({"method": "Page.loadEventFired", "sessionId": "sess-1"}),
      json.dumps({"id": 11, "result": {}}),
      json.dumps({"method": "Page.loadEventFired", "sessionId": "sess-1"}),
      json.dumps({"id": 12, "result": {}}),
      json.dumps({"id": 13, "result": {}}),
      json.dumps({"id": 14, "result": cdp_nodes}),
      json.dumps({"id": 15, "result": {}}),
      json.dumps({"id": 16, "result": {}}),
      json.dumps({"method": "Page.loadEventFired", "sessionId": "sess-1"}),
      json.dumps({"id": 17, "result": {}}),
      json.dumps({"method": "Page.loadEventFired", "sessionId": "sess-1"}),
      json.dumps({"id": 18, "result": {}}),
      json.dumps({"id": 19, "result": {}}),
      json.dumps({"id": 20, "result": {}}),
      json.dumps({"id": 21, "result": cdp_nodes}),
      json.dumps({"id": 22, "result": {}}),
      json.dumps(
        {"method": "Tracing.tracingComplete", "params": {"stream": "s"}}
      ),
      json.dumps({"id": 23, "result": {"data": "trace-body", "eof": True}}),
      json.dumps({"id": 24, "result": {}}),
    ]
    fake_ws = _FakeWebSocket(responses)
    fake_proc = _make_fake_proc()
    fake_websockets = _FakeWebsocketsModule(lambda _url: fake_ws)

    with tempfile.TemporaryDirectory() as tmpdir:
      trace_path = os.path.join(tmpdir, "cdp_trace.json")
      cfg = harness.HarnessConfig(
        transport="cdp",
        method="Accessibility.getFullAXTree",
        params={},
        browser_bin="/tmp/chrome",
        url="http://127.0.0.1/page.html",
        isolation="cold-navigate",
        warmup=1,
        iterations=1,
        setup_js="init()",
        pre_iter_js="step()",
        count_nodes_mode="cdp-nodes",
        trace_out=trace_path,
      )
      with (
        mock.patch.object(
          harness,
          "_import_websockets",
          autospec=True,
          return_value=fake_websockets,
        ),
        mock.patch.object(
          harness,
          "_start_cdp_browser",
          autospec=True,
          return_value=(fake_proc, "ws://127.0.0.1:9999/devtools/browser/1"),
        ),
        mock.patch.object(
          harness, "_terminate_process", autospec=True
        ) as mock_term,
      ):
        result = asyncio.run(
          harness._run_cdp(cfg, "http://127.0.0.1/page.html")
        )
        mock_term.assert_called_once_with(fake_proc)

      with open(trace_path, "r", encoding="utf-8") as handle:
        self.assertEqual(handle.read(), "trace-body")

    self.assertEqual(
      list(result.keys()),
      [
        "transport",
        "method",
        "isolation",
        "url",
        "browser_bin",
        "warmup",
        "iterations",
        "trace_out",
        "warmup_samples",
        "traced_sample",
        "summary",
        "warnings",
      ],
    )
    self.assertEqual(result["warnings"], [])
    self.assertEqual(result["transport"], "cdp")
    self.assertEqual(len(result["warmup_samples"]), 1)
    self.assertEqual(result["summary"]["count"], 1)
    self.assertFalse(result["summary"]["traced"])
    self.assertEqual(result["summary"]["node_count"], 3)
    self.assertEqual(result["summary"]["unignored_node_count"], 2)
    self.assertTrue(result["traced_sample"]["traced"])
    evals = [
      message["params"]["expression"]
      for message in fake_ws.sent
      if message["method"] == "Runtime.evaluate"
    ]
    self.assertEqual(evals.count("init()"), 3)
    self.assertEqual(evals.count("step()"), 3)
    self.assertTrue(fake_ws.closed)

  def test_run_cdp_creates_target_when_no_page_target_exists(self):
    responses = [
      json.dumps({"id": 1, "result": {"targetInfos": [{"type": "worker"}]}}),
      json.dumps({"id": 2, "result": {"targetId": "created-page"}}),
      json.dumps({"id": 3, "result": {"sessionId": "sess-new"}}),
      json.dumps({"id": 4, "result": {}}),
      json.dumps({"id": 5, "result": {}}),
      json.dumps({"id": 6, "result": {}}),
      json.dumps({"method": "Page.loadEventFired", "sessionId": "sess-new"}),
      json.dumps({"id": 7, "result": {"nodes": []}}),
    ]
    fake_ws = _FakeWebSocket(responses)
    fake_proc = _make_fake_proc()
    fake_websockets = _FakeWebsocketsModule(lambda _url: fake_ws)
    cfg = harness.HarnessConfig(
      transport="cdp",
      method="Accessibility.getFullAXTree",
      params={},
      browser_bin="/tmp/chrome",
      url="http://127.0.0.1/page.html",
      isolation="warm",
      warmup=0,
      iterations=1,
    )
    with (
      mock.patch.object(
        harness,
        "_import_websockets",
        autospec=True,
        return_value=fake_websockets,
      ),
      mock.patch.object(
        harness,
        "_start_cdp_browser",
        autospec=True,
        return_value=(fake_proc, "ws://127.0.0.1:9999/devtools/browser/1"),
      ),
      mock.patch.object(harness, "_terminate_process", autospec=True),
    ):
      result = asyncio.run(harness._run_cdp(cfg, "http://127.0.0.1/page.html"))
    self.assertEqual(result["summary"]["count"], 1)
    methods = [message["method"] for message in fake_ws.sent]
    self.assertIn("Target.createTarget", methods)
    self.assertTrue(fake_ws.closed)

  def test_run_session_warm_isolation_navigates_once(self):
    responses = [
      json.dumps({"id": 1, "result": {}}),
      json.dumps({"id": 2, "result": {}}),
      json.dumps({"id": 3, "result": {}}),
      json.dumps({"id": 4, "result": {}}),
      json.dumps({"id": 5, "result": {}}),
      json.dumps({"id": 6, "result": {}}),
      json.dumps({"id": 7, "result": {}}),
      json.dumps({"id": 8, "result": {}}),
    ]
    fake_ws = _FakeWebSocket(responses)
    client = harness._JsonRpcClient(fake_ws)
    cfg = harness.HarnessConfig(
      transport="bidi",
      method="goog:browsingContext.getAccessibilityTree",
      params={"context": "${context}"},
      browser_bin="/tmp/chrome",
      chromedriver_bin="/tmp/chromedriver",
      url="http://127.0.0.1/warm.html",
      isolation="warm",
      warmup=1,
      iterations=2,
      setup_js="init()",
      pre_iter_js="mutate()",
    )
    transport = harness._BidiTransport(client, cfg, "ctx-warm")
    result = asyncio.run(
      harness._run_session(transport, cfg, "http://127.0.0.1/warm.html")
    )
    methods = [message["method"] for message in fake_ws.sent]
    self.assertEqual(methods.count("browsingContext.navigate"), 1)
    self.assertNotIn("goog:cdp.getSession", methods)
    self.assertEqual(len(result["warmup_samples"]), 1)
    self.assertEqual(result["summary"]["count"], 2)
    self.assertIsNone(result["traced_sample"])
    self.assertEqual(result["warnings"], [])

  def _run_single_bidi_payload(self, target_reply, limit_bytes):
    ws = _FakeWebSocket([json.dumps({"id": 1, "result": {}}), target_reply])
    cfg = harness.HarnessConfig(
      transport="bidi",
      method="goog:browsingContext.getAccessibilityTree",
      params={"context": "${context}"},
      browser_bin="/tmp/chrome",
      chromedriver_bin="/tmp/chromedriver",
      url="http://127.0.0.1/size.html",
      isolation="warm",
      warmup=0,
      iterations=1,
    )
    transport = harness._BidiTransport(
      harness._JsonRpcClient(ws), cfg, "ctx-size"
    )
    stderr_buf = io.StringIO()
    with (
      mock.patch.object(
        harness, "_CHROME_DRIVER_MAX_INCOMING_BYTES", limit_bytes
      ),
      contextlib.redirect_stderr(stderr_buf),
    ):
      res = asyncio.run(
        harness._run_session(transport, cfg, "http://127.0.0.1/size.html")
      )
    return res, stderr_buf.getvalue()

  def test_bidi_payload_warning_silent_at_exact_limit(self):
    self.assertEqual(
      harness._CHROME_DRIVER_MAX_INCOMING_BYTES, 64 * 1024 * 1024
    )
    target_reply = json.dumps({"id": 2, "result": {"payload": "x" * 40}})
    reply_bytes = len(target_reply.encode("utf-8"))
    res, err = self._run_single_bidi_payload(target_reply, reply_bytes)
    self.assertEqual(res["warnings"], [])
    self.assertEqual(err, "")

  def test_bidi_payload_warning_triggers_above_limit(self):
    target_reply = json.dumps({"id": 2, "result": {"payload": "x" * 40}})
    reply_bytes = len(target_reply.encode("utf-8"))
    res, err = self._run_single_bidi_payload(target_reply, reply_bytes - 1)
    self.assertEqual(len(res["warnings"]), 1)
    self.assertIn("chrome.driver", res["warnings"][0])
    self.assertIn("64 MiB", res["warnings"][0])
    self.assertIn(res["warnings"][0], err)

  def test_bidi_payload_warning_checks_warmup_and_traced_samples(self):
    big_warmup = json.dumps({"id": 2, "result": {"payload": "w" * 80}})
    small_timed = json.dumps({"id": 3, "result": {}})
    ws_warmup = _FakeWebSocket(
      [json.dumps({"id": 1, "result": {}}), big_warmup, small_timed]
    )
    cfg_warmup = harness.HarnessConfig(
      transport="bidi",
      method="goog:browsingContext.getAccessibilityTree",
      params={"context": "${context}"},
      browser_bin="/tmp/chrome",
      chromedriver_bin="/tmp/chromedriver",
      url="http://127.0.0.1/size.html",
      isolation="warm",
      warmup=1,
      iterations=1,
    )
    stderr_warmup = io.StringIO()
    with (
      mock.patch.object(
        harness,
        "_CHROME_DRIVER_MAX_INCOMING_BYTES",
        len(small_timed.encode("utf-8")) + 5,
      ),
      contextlib.redirect_stderr(stderr_warmup),
    ):
      res_warmup = asyncio.run(
        harness._run_session(
          harness._BidiTransport(
            harness._JsonRpcClient(ws_warmup), cfg_warmup, "ctx-w"
          ),
          cfg_warmup,
          "http://127.0.0.1/size.html",
        )
      )
    self.assertEqual(len(res_warmup["warnings"]), 1)
    self.assertIn("WARNING:", stderr_warmup.getvalue())

    with tempfile.TemporaryDirectory() as tmpdir:
      trace_path = os.path.join(tmpdir, "t.json")
      small_iter = json.dumps({"id": 2, "result": {}})
      big_traced = json.dumps({"id": 5, "result": {"payload": "t" * 80}})
      ws_traced = _FakeWebSocket(
        [
          json.dumps({"id": 1, "result": {}}),
          small_iter,
          json.dumps({"id": 3, "result": {}}),
          json.dumps({"id": 4, "result": {}}),
          big_traced,
          json.dumps({"id": 6, "result": {}}),
          json.dumps(
            {
              "method": "goog:cdp.Tracing.tracingComplete",
              "params": {"params": {"stream": "stream-warn"}},
            }
          ),
          json.dumps(
            {
              "id": 7,
              "result": {
                "result": {"data": "{}", "base64Encoded": False, "eof": True}
              },
            }
          ),
          json.dumps({"id": 8, "result": {"result": {}}}),
        ]
      )
      cfg_traced = harness.HarnessConfig(
        transport="bidi",
        method="goog:browsingContext.getAccessibilityTree",
        params={"context": "${context}"},
        browser_bin="/tmp/chrome",
        chromedriver_bin="/tmp/chromedriver",
        url="http://127.0.0.1/size.html",
        isolation="warm",
        warmup=0,
        iterations=1,
        trace_out=trace_path,
      )
      stderr_traced = io.StringIO()
      with (
        mock.patch.object(
          harness,
          "_CHROME_DRIVER_MAX_INCOMING_BYTES",
          len(small_iter.encode("utf-8")) + 5,
        ),
        contextlib.redirect_stderr(stderr_traced),
      ):
        res_traced = asyncio.run(
          harness._run_session(
            harness._BidiTransport(
              harness._JsonRpcClient(ws_traced), cfg_traced, "ctx-t"
            ),
            cfg_traced,
            "http://127.0.0.1/size.html",
          )
        )
      self.assertEqual(len(res_traced["warnings"]), 1)
      self.assertIn("WARNING:", stderr_traced.getvalue())
      self.assertTrue(os.path.exists(trace_path))

  def test_json_rpc_client_formats_bidi_error_before_generic_error(self):
    ws = _FakeWebSocket(
      [
        json.dumps(
          {
            "id": 1,
            "type": "error",
            "error": "invalid argument",
            "message": "bad context",
          }
        )
      ]
    )
    client = harness._JsonRpcClient(ws)
    with self.assertRaisesRegex(
      RuntimeError,
      r"BiDi command browsingContext\.navigate \(id=1\) failed: "
      r"invalid argument: bad context",
    ):
      asyncio.run(client.send_command("browsingContext.navigate", {}))

  def test_bidi_disable_ax_raises_on_missing_page_session(self):
    for label, session_payload in (
      ("missing_key", {}),
      ("empty_string", {"session": ""}),
    ):
      with self.subTest(label=label):
        ws = _FakeWebSocket([json.dumps({"id": 1, "result": session_payload})])
        cfg = harness.HarnessConfig(
          transport="bidi",
          method="goog:browsingContext.getAccessibilityTree",
          params={"context": "${context}"},
          browser_bin="/tmp/chrome",
          chromedriver_bin="/tmp/chromedriver",
          url="http://127.0.0.1/",
        )
        transport = harness._BidiTransport(
          harness._JsonRpcClient(ws), cfg, "ctx-missing"
        )
        with self.assertRaisesRegex(
          RuntimeError, "did not return a page CDP session"
        ):
          asyncio.run(transport.disable_ax())

  def test_warmup_samples_round_wall_and_parse_ms_on_serialization(self):
    ws = _FakeWebSocket(
      [
        json.dumps({"id": 1, "result": {}}),
        json.dumps({"id": 2, "result": {}}),
        json.dumps({"id": 3, "result": {}}),
      ]
    )
    cfg = harness.HarnessConfig(
      transport="bidi",
      method="goog:browsingContext.getAccessibilityTree",
      params={"context": "${context}"},
      browser_bin="/tmp/chrome",
      chromedriver_bin="/tmp/chromedriver",
      url="http://127.0.0.1/",
      isolation="warm",
      warmup=1,
      iterations=1,
    )
    transport = harness._BidiTransport(
      harness._JsonRpcClient(ws), cfg, "ctx-round"
    )
    with mock.patch.object(
      transport,
      "send_target_command",
      side_effect=[
        ({}, 12.3456789, 1.2345678, 100),
        ({}, 23.4567891, 2.3456789, 100),
      ],
    ):
      res = asyncio.run(
        harness._run_session(transport, cfg, "http://127.0.0.1/")
      )
    self.assertEqual(res["warmup_samples"][0]["wall_ms"], 12.3457)
    self.assertEqual(res["warmup_samples"][0]["parse_ms"], 1.2346)

  def test_capture_trace_raises_when_stream_handle_missing(self):
    with tempfile.TemporaryDirectory() as tmpdir:
      trace_path = os.path.join(tmpdir, "missing_stream.json")
      ws = _FakeWebSocket(
        [
          json.dumps({"id": 1, "result": {}}),
          json.dumps({"id": 2, "result": {}}),
          json.dumps({"id": 3, "result": {}}),
          json.dumps({"id": 4, "result": {}}),
          json.dumps({"id": 5, "result": {}}),
          json.dumps(
            {
              "method": "goog:cdp.Tracing.tracingComplete",
              "params": {"params": {}},
            }
          ),
        ]
      )
      cfg = harness.HarnessConfig(
        transport="bidi",
        method="goog:browsingContext.getAccessibilityTree",
        params={"context": "${context}"},
        browser_bin="/tmp/chrome",
        chromedriver_bin="/tmp/chromedriver",
        url="http://127.0.0.1/",
        isolation="warm",
        warmup=0,
        iterations=0,
        timeout=2.0,
        trace_out=trace_path,
      )
      transport = harness._BidiTransport(
        harness._JsonRpcClient(ws), cfg, "ctx-no-stream"
      )
      with self.assertRaisesRegex(
        RuntimeError, "did not include a trace stream handle"
      ):
        asyncio.run(harness._run_session(transport, cfg, "http://127.0.0.1/"))
      self.assertFalse(os.path.exists(trace_path))

  def test_cdp_exempt_from_chrome_driver_payload_warning(self):
    target_reply = json.dumps({"id": 2, "result": {"payload": "x" * 40}})
    reply_bytes = len(target_reply.encode("utf-8"))
    cdp_ws = _FakeWebSocket(
      [
        json.dumps({"id": 1, "result": {}}),
        json.dumps({"method": "Page.loadEventFired", "sessionId": "s1"}),
        target_reply,
      ]
    )
    cdp_cfg = harness.HarnessConfig(
      transport="cdp",
      method="Accessibility.getFullAXTree",
      params={},
      browser_bin="/tmp/chrome",
      url="http://127.0.0.1/size.html",
      isolation="warm",
      warmup=0,
      iterations=1,
    )
    cdp_stderr = io.StringIO()
    with (
      mock.patch.object(
        harness, "_CHROME_DRIVER_MAX_INCOMING_BYTES", reply_bytes - 1
      ),
      contextlib.redirect_stderr(cdp_stderr),
    ):
      cdp_res = asyncio.run(
        harness._run_session(
          harness._CdpTransport(harness._JsonRpcClient(cdp_ws), cdp_cfg, "s1"),
          cdp_cfg,
          "http://127.0.0.1/size.html",
        )
      )
    self.assertEqual(cdp_res["warnings"], [])
    self.assertEqual(cdp_stderr.getvalue(), "")

  def test_run_benchmark_url_serve_dir_json_out_and_errors(self):
    with tempfile.TemporaryDirectory() as tmpdir:
      with open(
        os.path.join(tmpdir, "fixture.html"), "w", encoding="utf-8"
      ) as handle:
        handle.write("<p>hi</p>")
      json_path = os.path.join(tmpdir, "sub", "report.json")

      def fake_dispatch(_cfg, target_url):
        with urllib.request.urlopen(target_url, timeout=5) as resp:
          body = resp.read().decode("utf-8")
        return {"served_url": target_url, "body": body}

      serve_cfg = harness.HarnessConfig(
        transport="cdp",
        method="Accessibility.getFullAXTree",
        params={},
        browser_bin="/tmp/chrome",
        serve_dir=tmpdir,
        page_path="/fixture.html",
        json_out=json_path,
      )
      with mock.patch.object(
        harness, "_dispatch", autospec=True, side_effect=fake_dispatch
      ):
        res = harness.run_benchmark(serve_cfg)
      self.assertEqual(res["body"], "<p>hi</p>")
      self.assertTrue(res["served_url"].endswith("/fixture.html"))
      with open(json_path, "r", encoding="utf-8") as handle:
        self.assertEqual(json.load(handle), res)

    url_cfg = harness.HarnessConfig(
      transport="cdp",
      method="Accessibility.getFullAXTree",
      params={},
      browser_bin="/tmp/chrome",
      url="https://example.com/",
    )
    with mock.patch.object(
      harness, "_dispatch", autospec=True, return_value={"ok": True}
    ) as mock_dispatch:
      self.assertEqual(harness.run_benchmark(url_cfg), {"ok": True})
      mock_dispatch.assert_called_once_with(url_cfg, "https://example.com/")

    invalid_configs = [
      (
        "serve_dir_without_page_path",
        harness.HarnessConfig(
          transport="cdp",
          method="Accessibility.getFullAXTree",
          params={},
          browser_bin="/tmp/chrome",
          serve_dir="/tmp",
          page_path=None,
        ),
        "--page-path",
      ),
      (
        "page_path_without_serve_dir",
        harness.HarnessConfig(
          transport="cdp",
          method="Accessibility.getFullAXTree",
          params={},
          browser_bin="/tmp/chrome",
          page_path="index.html",
        ),
        "--serve-dir",
      ),
      (
        "url_and_serve_dir_mutually_exclusive",
        harness.HarnessConfig(
          transport="cdp",
          method="Accessibility.getFullAXTree",
          params={},
          browser_bin="/tmp/chrome",
          url="https://example.com/",
          serve_dir="/tmp",
          page_path="index.html",
        ),
        "mutually exclusive",
      ),
      (
        "url_and_page_path_mutually_exclusive",
        harness.HarnessConfig(
          transport="cdp",
          method="Accessibility.getFullAXTree",
          params={},
          browser_bin="/tmp/chrome",
          url="https://example.com/",
          page_path="index.html",
        ),
        "mutually exclusive",
      ),
      (
        "missing_url_and_serve_dir",
        harness.HarnessConfig(
          transport="cdp",
          method="Accessibility.getFullAXTree",
          params={},
          browser_bin="/tmp/chrome",
        ),
        "Either --url",
      ),
    ]
    for name, bad_cfg, expected_pattern in invalid_configs:
      with self.subTest(name=name):
        with self.assertRaisesRegex(ValueError, expected_pattern):
          harness.run_benchmark(bad_cfg)

  def test_parse_config_validation(self):
    base = [
      "--transport=cdp",
      "--method=Accessibility.getFullAXTree",
      "--browser-bin=/tmp/chrome",
      "--url=http://127.0.0.1/",
    ]
    cases = [
      ("non_dict_params", ["--params-json=[1,2]"], "JSON object"),
      ("negative_warmup", ["--warmup=-1"], "--warmup"),
      ("negative_iterations", ["--iterations=-1"], "--iterations"),
      ("non_positive_timeout", ["--timeout=0"], "--timeout"),
    ]
    for name, extra_args, pattern in cases:
      with self.subTest(name=name):
        with self.assertRaisesRegex(ValueError, pattern):
          harness._parse_config(base + extra_args)

  def test_module_docstring_examples_parse_and_help_renders(self):
    doc = harness.__doc__ or ""
    lines = doc.splitlines()
    examples = []
    idx = 0
    while idx < len(lines):
      stripped = lines[idx].strip()
      if stripped.startswith(
        "vpython3 tools/accessibility/bidi_perf_harness.py"
      ):
        cmd_parts = [stripped.rstrip("\\").strip()]
        while lines[idx].rstrip().endswith("\\") and idx + 1 < len(lines):
          idx += 1
          cmd_parts.append(lines[idx].strip().rstrip("\\").strip())
        examples.append(" ".join(cmd_parts))
      idx += 1

    self.assertGreaterEqual(len(examples), 2)
    parser = harness._build_arg_parser()
    non_help_flags = []
    for action in parser._actions:
      for opt in action.option_strings:
        if opt not in ("-h", "--help"):
          non_help_flags.append(opt)
    self.assertEqual(len(non_help_flags), 19)

    for example in examples:
      tokens = shlex.split(example)
      self.assertEqual(
        tokens[:2], ["vpython3", "tools/accessibility/bidi_perf_harness.py"]
      )
      args = parser.parse_args(tokens[2:])
      self.assertIsInstance(json.loads(args.params_json), dict)
      if args.transport == "bidi":
        self.assertTrue(args.chromedriver_bin)
      self.assertTrue(
        bool(args.url) or (bool(args.serve_dir) and bool(args.page_path))
      )

    with mock.patch.dict(os.environ, {"COLUMNS": "80"}):
      help_parser = harness._build_arg_parser()
      help_parser.prog = "bidi_perf_harness.py"
      help_text = help_parser.format_help()
    self.assertIn("Examples:", help_text)
    self.assertIn("What this does not simulate:", help_text)
    self.assertIn("Isolation modes:", help_text)
    for group in (
      "Transport and binaries:",
      "Target page:",
      "Loop and isolation:",
      "Output and tracing:",
    ):
      self.assertIn(group, help_text)
    over_80 = [
      (lineno, len(line), line)
      for lineno, line in enumerate(help_text.splitlines(), 1)
      if len(line) > 80
    ]
    self.assertEqual(over_80, [])


if __name__ == "__main__":
  unittest.main()
