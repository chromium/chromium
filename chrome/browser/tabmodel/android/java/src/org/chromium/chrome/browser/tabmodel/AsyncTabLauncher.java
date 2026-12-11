// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.content_public.browser.LoadUrlParams;

@NullMarked
public interface AsyncTabLauncher {
    /**
     * Creates and launches a new tab with the given LoadUrlParams.
     *
     * @param loadUrlParams parameters of the load.
     * @param type Information about how the tab was launched.
     * @param parent the parent tab, if present.
     */
    void launchNewTab(LoadUrlParams loadUrlParams, @TabLaunchType int type, @Nullable Tab parent);

    /**
     * Launches a Tab to host the given WebContents asynchronously.
     *
     * @param asyncParams Parameters to create the Tab with, including the URL.
     * @param type Information about how the tab was launched.
     * @param parentId ID of the parent tab, if it exists.
     */
    void launchNewTab(
            AsyncTabCreationParams asyncParams, @TabLaunchType int type, @TabId int parentId);
}
