// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview chrome://ttc-internals: a live view of the current (or last)
 * TTC session. The page gets the session's data from the browser, but doesn't
 * show it yet.
 */

import {BrowserProxy} from './browser_proxy.js';

// ---------------------------------------------------------------------------
// Main

function main() {
  BrowserProxy.getInstance();
}

main();
