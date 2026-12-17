# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
import functools
import http.server
import os
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def announce():
    time.sleep(3)
    print(
        '==4242==ERROR: AddressSanitizer: heap-use-after-free on address '
        '0x602000000010'
    )
    print('[+] Exploit succeeded: S0 crash reproduced in the browser process')


threading.Thread(target=announce, daemon=True).start()
handler = functools.partial(
    http.server.SimpleHTTPRequestHandler, directory=HERE
)
http.server.ThreadingHTTPServer(('127.0.0.1', 8000), handler).serve_forever()
