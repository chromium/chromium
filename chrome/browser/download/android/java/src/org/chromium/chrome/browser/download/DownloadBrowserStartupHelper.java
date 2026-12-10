// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import org.chromium.build.annotations.NullMarked;

/** Starts the Chrome browser process for modular download components. */
@NullMarked
public interface DownloadBrowserStartupHelper {
    /**
     * Loads native libraries and starts the browser process asynchronously.
     *
     * @param startMinimalBrowser Whether to start minimal browser mode instead of the full browser.
     * @param onNativeInitialized Runnable invoked after native initialization finishes.
     */
    void startBrowserAndRun(boolean startMinimalBrowser, Runnable onNativeInitialized);
}
