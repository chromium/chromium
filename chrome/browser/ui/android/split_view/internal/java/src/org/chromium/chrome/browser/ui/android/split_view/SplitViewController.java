// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.android.split_view;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.graphics.Rect;

import androidx.annotation.VisibleForTesting;
import androidx.window.layout.WindowMetricsCalculator;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.SplitTabData;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabLayout;
import org.chromium.components.split_tabs.SplitTabVisualData;
import org.chromium.content_public.browser.LoadUrlParams;

import java.util.List;

/** Per-window controller in the Split View feature layer coordinating Split View user journeys. */
@NullMarked
final class SplitViewController {
    private static final int SPLIT_PANE_COUNT = 2;

    private final Activity mActivity;

    SplitViewController(Activity activity) {
        mActivity = activity;
    }

    /**
     * Opens {@code loadUrlParams} in Split View relative to {@code sourceTab} (for example, from
     * the "Open in split view" link context menu action).
     *
     * <p>Supported flows:
     *
     * <ul>
     *   <li>When {@code sourceTab} is not in a Split View, creates a new foreground tab and pairs
     *       it with {@code sourceTab} using the default window-orientation layout.
     *   <li>When {@code sourceTab} is already in a Split View, navigates its existing partner tab
     *       in-place without creating a new split.
     * </ul>
     *
     * @param sourceTab The tab initiating the Split View action.
     * @param tabModel The {@link TabModel} owning {@code sourceTab}.
     * @param loadUrlParams The navigation parameters for the URL to load.
     * @return {@code true} if the navigation was started in Split View, or {@code false} if
     *     rejected or split creation failed.
     */
    boolean openUrlInSplitView(Tab sourceTab, TabModel tabModel, LoadUrlParams loadUrlParams) {
        if (sourceTab.isClosing()
                || sourceTab.isDestroyed()
                || tabModel.indexOf(sourceTab) == TabList.INVALID_TAB_INDEX) {
            loadUrlParams.destroyAdditionalNavigationParams();
            return false;
        }

        SplitTabId existingSplitId = sourceTab.getSplitTabId();
        if (existingSplitId != null) {
            Tab partner = getSplitPartner(tabModel, sourceTab, existingSplitId);
            if (partner.isClosing() || partner.isDestroyed()) {
                loadUrlParams.destroyAdditionalNavigationParams();
                return false;
            }
            partner.loadUrl(loadUrlParams);
            return true;
        }

        Tab newTab =
                tabModel.getTabCreator()
                        .createNewTab(loadUrlParams, TabLaunchType.FROM_LINK, sourceTab);
        if (newTab == null) {
            loadUrlParams.destroyAdditionalNavigationParams();
            return false;
        }

        SplitTabVisualData visualData =
                new SplitTabVisualData(
                        computeDefaultLayout(), SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        if (tabModel.createSplit(List.of(sourceTab, newTab), visualData) == null) {
            tabModel.getTabRemover()
                    .closeTabs(
                            TabClosureParams.closeTab(newTab)
                                    .allowUndo(false)
                                    .recommendedNextTab(sourceTab)
                                    .build(),
                            /* allowDialog= */ false);
            return false;
        }
        return true;
    }

    /**
     * Separates the Split View identified by {@code splitId}, keeping both tabs open as individual
     * tabs.
     *
     * @param tabModel The {@link TabModel} owning the Split View.
     * @param splitId The {@link SplitTabId} to separate.
     * @return {@code true} if the Split View was separated, or {@code false} if not found.
     */
    boolean separateViews(TabModel tabModel, SplitTabId splitId) {
        if (tabModel.getSplitTabData(splitId) == null) {
            return false;
        }

        tabModel.unsplit(splitId);
        return true;
    }

    /**
     * Closes the tab at {@code paneIndex} in the Split View identified by {@code splitId} with undo
     * support, leaving the partner tab open as an individual tab.
     *
     * @param tabModel The {@link TabModel} owning the Split View.
     * @param splitId The {@link SplitTabId} of the Split View.
     * @param paneIndex Zero-based logical index of the pane to close (0 for start/top, 1 for
     *     end/bottom).
     * @return {@code true} if pane closure was initiated, or {@code false} if {@code splitId} was
     *     not found, {@code paneIndex} was invalid, or the target tab was already closing or
     *     destroyed.
     */
    boolean closePane(TabModel tabModel, SplitTabId splitId, int paneIndex) {
        if (paneIndex < 0 || paneIndex >= SPLIT_PANE_COUNT) {
            return false;
        }

        SplitTabData splitData = tabModel.getSplitTabData(splitId);
        if (splitData == null) {
            return false;
        }
        if (splitData.tabs.size() != SPLIT_PANE_COUNT) {
            throw new IllegalStateException(
                    "Split "
                            + splitId
                            + " expected "
                            + SPLIT_PANE_COUNT
                            + " tabs, found "
                            + splitData.tabs.size()
                            + ".");
        }

        Tab targetTab = splitData.tabs.get(paneIndex);
        if (targetTab.isClosing() || targetTab.isDestroyed()) {
            return false;
        }

        tabModel.getTabRemover()
                .closeTabs(
                        TabClosureParams.closeTab(targetTab).allowUndo(true).build(),
                        /* allowDialog= */ true);
        return true;
    }

    /**
     * Toggles the Split View identified by {@code splitId} between {@link
     * SplitTabLayout#SIDE_BY_SIDE} and {@link SplitTabLayout#STACKED}, resetting the split ratio to
     * {@link SplitTabVisualData#DEFAULT_SPLIT_RATIO}.
     *
     * @param tabModel The {@link TabModel} owning the Split View.
     * @param splitId The {@link SplitTabId} whose layout should be toggled.
     * @return The updated {@link SplitTabVisualData}, or {@code null} if {@code splitId} was not
     *     found.
     */
    @Nullable SplitTabVisualData toggleLayout(TabModel tabModel, SplitTabId splitId) {
        SplitTabData splitData = tabModel.getSplitTabData(splitId);
        if (splitData == null) {
            return null;
        }

        @SplitTabLayout
        int toggledLayout =
                splitData.visualData.getSplitLayout() == SplitTabLayout.SIDE_BY_SIDE
                        ? SplitTabLayout.STACKED
                        : SplitTabLayout.SIDE_BY_SIDE;
        SplitTabVisualData updatedVisualData =
                new SplitTabVisualData(toggledLayout, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        tabModel.setSplitTabVisualData(splitId, updatedVisualData);
        return updatedVisualData;
    }

    @VisibleForTesting
    @SplitTabLayout
    int computeDefaultLayout() {
        Rect bounds =
                WindowMetricsCalculator.getOrCreate()
                        .computeCurrentWindowMetrics(mActivity)
                        .getBounds();
        return bounds.width() < bounds.height()
                ? SplitTabLayout.STACKED
                : SplitTabLayout.SIDE_BY_SIDE;
    }

    private static Tab getSplitPartner(TabModel tabModel, Tab tab, SplitTabId splitId) {
        SplitTabData splitData = assumeNonNull(tabModel.getSplitTabData(splitId));
        for (Tab candidate : splitData.tabs) {
            if (candidate.getId() != tab.getId()) {
                return candidate;
            }
        }
        throw new IllegalStateException(
                "Split tab " + tab.getId() + " has no partner in SplitTabData.");
    }
}
