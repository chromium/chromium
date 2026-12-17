# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
import http.server

class Handler(http.server.SimpleHTTPRequestHandler):
    def end_headers(self)
        self.send_header('Cache-Control', 'no-store')
        super().end_headers()

http.server.ThreadingHTTPServer(('127.0.0.1', 8000), Handler).serve_forever()
