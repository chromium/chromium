# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
from aiohttp import web
from exploit_helpers import build_payload


async def poc(request):
    return web.Response(text=build_payload(), content_type='text/html')


app = web.Application()
app.router.add_get('/poc.html', poc)
web.run_app(app, host='127.0.0.1', port=8000)
