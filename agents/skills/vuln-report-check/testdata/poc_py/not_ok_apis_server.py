# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
import http.server
import subprocess

subprocess.Popen(
    ['chrome', '--remote-debugging-port=9222', 'http://localhost:8000/poc.html']
)
http.server.serve_directory('.', port=8000, threaded=True)
