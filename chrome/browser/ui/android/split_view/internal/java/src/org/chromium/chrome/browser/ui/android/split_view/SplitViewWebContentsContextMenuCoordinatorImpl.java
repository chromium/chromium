// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.android.split_view;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.content_public.browser.LoadUrlParams;

/**
 * Implementation of {@link SplitViewWebContentsContextMenuCoordinator} delegating WebContents
 * context menu Split View entry flows to {@link SplitViewController}.
 */
@NullMarked
final class SplitViewWebContentsContextMenuCoordinatorImpl
        implements SplitViewWebContentsContextMenuCoordinator {
    private final SplitViewController mController;

    SplitViewWebContentsContextMenuCoordinatorImpl(SplitViewController controller) {
        mController = controller;
    }

    // SplitViewWebContentsContextMenuCoordinator implementation.
    @Override
    public boolean shouldShowOpenInSplitView(Tab currentTab) {
        return !currentTab.isClosing() && !currentTab.isDestroyed();
    }

    @Override
    public void openInSplitView(Tab sourceTab, TabModel tabModel, LoadUrlParams loadUrlParams) {
        mController.openUrlInSplitView(sourceTab, tabModel, loadUrlParams);
    }
}
