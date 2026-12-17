#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Unit tests for cros_setup.DevToolsTrace."""

import base64
import io
import json
import os
import tempfile
import unittest
from unittest import mock

import cros_setup

_BROWSER_WS = 'ws://127.0.0.1:43909/devtools/browser/abc'


class _FakeWebSocket:
    """Answers CDP calls in order and queues events before replies."""

    def __init__(self, trace_chunks):
        self.sent = []
        self.closed = False
        self._inbox = []
        self._chunks = list(trace_chunks)

    def send(self, text):
        message = json.loads(text)
        self.sent.append(message)
        method = message['method']
        result = {}
        if method == 'Tracing.end':
            self._inbox.append(
                {'method': 'Tracing.tracingComplete', 'params': {'stream': '7'}}
            )
        elif method == 'IO.read':
            data = self._chunks.pop(0)
            result = {
                'base64Encoded': True,
                'data': base64.b64encode(data).decode(),
                'eof': not self._chunks,
            }
        self._inbox.append({'id': message['id'], 'result': result})

    def recv(self):
        return json.dumps(self._inbox.pop(0))

    def close(self):
        self.closed = True

    def methods(self):
        return [m['method'] for m in self.sent]


class DevToolsTraceTest(unittest.TestCase):
    def setUp(self):
        self.platform = mock.MagicMock()
        self.platform.cat.return_value = '43909\n/devtools/browser/abc\n'
        self.platform.ports.forward.return_value = 51000
        self.ws = _FakeWebSocket([b'perfetto-', b'bytes'])
        self.connected_urls = []

        def fake_connect(url):
            self.connected_urls.append(url)
            return self.ws

        self.connect = fake_connect
        urlopen = mock.patch.object(
            cros_setup.urllib.request,
            'urlopen',
            return_value=io.BytesIO(
                json.dumps({'webSocketDebuggerUrl': _BROWSER_WS}).encode()
            ),
        )
        self.urlopen = urlopen.start()
        self.addCleanup(urlopen.stop)

    def _trace(self):
        return cros_setup.DevToolsTrace(
            self.platform, ['openscreen', 'media'], connect=self.connect
        )

    def test_start_forwards_devtools_port_and_starts_tracing(self):
        self._trace().start()

        self.platform.cat.assert_called_once_with(
            '/home/chronos/DevToolsActivePort'
        )
        self.platform.ports.forward.assert_called_once_with(0, 43909)
        self.assertEqual(
            self.urlopen.call_args.args[0],
            'http://127.0.0.1:51000/json/version',
        )
        # The browser URL names the DUT port; connect through the forward.
        self.assertEqual(
            self.connected_urls,
            ['ws://127.0.0.1:51000/devtools/browser/abc'],
        )
        start = self.ws.sent[0]
        self.assertEqual(start['method'], 'Tracing.start')
        self.assertEqual(start['params']['transferMode'], 'ReturnAsStream')
        self.assertEqual(start['params']['streamFormat'], 'proto')
        self.assertEqual(
            start['params']['traceConfig']['includedCategories'],
            ['openscreen', 'media'],
        )

    def test_stop_writes_stream_and_releases_port(self):
        trace = self._trace()
        trace.start()
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, 'sender.perfetto-trace')
            with self.assertLogs(level='INFO'):
                trace.stop(path)
            with open(path, 'rb') as f:
                self.assertEqual(f.read(), b'perfetto-bytes')

        self.assertEqual(
            self.ws.methods(),
            ['Tracing.start', 'Tracing.end', 'IO.read', 'IO.read', 'IO.close'],
        )
        self.assertTrue(self.ws.closed)
        self.platform.ports.stop_forward.assert_called_once_with(51000)

    def test_start_failure_releases_port(self):
        def refuse(url):
            del url
            raise ConnectionRefusedError('refused')

        trace = cros_setup.DevToolsTrace(
            self.platform, ['media'], connect=refuse
        )
        with self.assertRaises(ConnectionRefusedError):
            trace.start()
        self.platform.ports.stop_forward.assert_called_once_with(51000)

    def test_cdp_error_raises(self):
        self.ws.send = lambda text: self.ws._inbox.append(  # pylint: disable=protected-access
            {
                'id': json.loads(text)['id'],
                'error': {'message': 'Tracing is already started'},
            }
        )
        with self.assertRaisesRegex(RuntimeError, 'already started'):
            self._trace().start()
        self.assertTrue(self.ws.closed)

    def test_close_without_stop_releases_port_and_is_idempotent(self):
        trace = self._trace()
        trace.start()
        trace.close()
        trace.close()
        self.assertTrue(self.ws.closed)
        self.platform.ports.stop_forward.assert_called_once_with(51000)

    def test_close_logs_errors_and_still_releases_port(self):
        def fail_close():
            raise OSError('socket already gone')

        self.ws.close = fail_close
        self.platform.ports.stop_forward.side_effect = RuntimeError('adb gone')
        trace = self._trace()
        trace.start()
        with self.assertLogs(level='WARNING') as logs:
            trace.close()
        self.platform.ports.stop_forward.assert_called_once_with(51000)
        self.assertEqual(len(logs.records), 2)
        trace.close()
        self.platform.ports.stop_forward.assert_called_once_with(51000)

    def test_default_connection_suppresses_origin_header(self):
        # Chrome answers 403 to DevTools websockets that send an Origin.
        fake_websocket = mock.MagicMock()
        with mock.patch.dict('sys.modules', {'websocket': fake_websocket}):
            cros_setup._connect_websocket('ws://127.0.0.1:1/x')  # pylint: disable=protected-access
        self.assertTrue(
            fake_websocket.create_connection.call_args.kwargs['suppress_origin']
        )


if __name__ == '__main__':
    unittest.main()
