// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.android.split_view;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.content_public.browser.LoadUrlParams;

/** Coordinator for the "Open link in split view" WebContents context menu option. */
@NullMarked
public interface SplitViewWebContentsContextMenuCoordinator {
    /**
     * Returns whether the "Open link in split view" option should be shown in the context menu for
     * the given tab.
     *
     * @param currentTab The {@link Tab} where the context menu is shown.
     * @return Whether "Open link in split view" should be shown.
     */
    boolean shouldShowOpenInSplitView(Tab currentTab);

    /**
     * Opens the given URL in Split View alongside the source tab.
     *
     * @param sourceTab The {@link Tab} from which the URL was opened.
     * @param tabModel The {@link TabModel} containing the source tab.
     * @param loadUrlParams The {@link LoadUrlParams} describing the URL to load.
     */
    void openInSplitView(Tab sourceTab, TabModel tabModel, LoadUrlParams loadUrlParams);
}
