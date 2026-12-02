// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// The listener is registered as a lazy listener, so it is restored from the
// prefs when the extension is loaded at the next startup.
chrome.processes.onUpdated.addListener(() => {});
chrome.test.sendMessage('ready');
