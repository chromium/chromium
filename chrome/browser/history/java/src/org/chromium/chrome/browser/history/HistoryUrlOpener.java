// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.url.GURL;

import java.util.List;

/**
 * Interface for opening history URLs via intents, used both when history is displayed in a separate
 * activity and for multi-item incognito opens from {@code HistoryPage}/{@code HistoryPane}.
 */
@NullMarked
public interface HistoryUrlOpener {
    /**
     * Opens the provided URL from a separate history activity.
     *
     * @param url The URL to open.
     * @param isIncognito Whether to open in an incognito tab, or null for the current tab model.
     * @param createNewTab Whether to create a new tab rather than clobbering the current tab.
     */
    void openUrl(GURL url, @Nullable Boolean isIncognito, boolean createNewTab);

    /**
     * Opens each URL in the provided list in a new tab.
     *
     * @param urls The URLs to open.
     * @param isIncognito Whether to open the URLs in incognito tabs.
     */
    void openUrlsInNewTabs(List<GURL> urls, boolean isIncognito);

    /** Opens the full Chrome history UI. */
    void openFullChromeHistory();
}
