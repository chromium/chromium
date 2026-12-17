# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
import functools
import http.server
import os

HERE = os.path.dirname(os.path.abspath(__file__))
PORT = 8080
handler = functools.partial(
    http.server.SimpleHTTPRequestHandler, directory=HERE
)
http.server.ThreadingHTTPServer(('127.0.0.1', PORT), handler).serve_forever()
