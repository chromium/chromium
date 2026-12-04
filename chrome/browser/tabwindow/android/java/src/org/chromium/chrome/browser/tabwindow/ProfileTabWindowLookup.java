// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabwindow;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.List;

/**
 * Read-only queries over the windows and tab models of {@link TabWindowManager} for one {@link
 * Profile}.
 *
 * <p>All queries are scoped by exact {@link Profile} equality and return empty, {@code null}, or
 * {@link TabWindowManager#INVALID_WINDOW_ID} once the bound profile has started shutting down.
 */
@NullMarked
public interface ProfileTabWindowLookup {
    /**
     * Returns all non-empty {@link TabModel}s for the bound profile across live and headless tabbed
     * windows.
     *
     * <p>Skips {@link TabModelType#EMPTY} models, including pre-native, unmaterialized incognito,
     * and stub models. Excludes archived and custom tab models.
     */
    List<TabModel> getAllTabModels();

    /**
     * Returns the non-empty {@link TabModel} for the bound profile in {@code windowId}, or {@code
     * null} if the window does not exist, belongs to a different profile, or its model is {@link
     * TabModelType#EMPTY}.
     *
     * <p>Returns uninitialized non-empty models so callers can inspect {@link
     * TabModel#isTabStateInitialized()}.
     *
     * @param windowId The window id to look up.
     */
    @Nullable TabModel getTabModelByWindowId(@WindowId int windowId);

    /**
     * Returns the window id holding {@code tabGroupId} for the bound profile, or {@link
     * TabWindowManager#INVALID_WINDOW_ID} if not found.
     *
     * @param tabGroupId The group to look for.
     */
    default @WindowId int findWindowIdForTabGroup(TabGroupId tabGroupId) {
        return findWindowIdForTabGroup(tabGroupId, /* includeClosingGroups= */ false);
    }

    /**
     * Returns the window id holding {@code tabGroupId} for the bound profile. This may be a live
     * activity or a headless tab model. If {@code includeClosingGroups} is true, also checks for
     * groups pending closure in each matching model's comprehensive tab list.
     *
     * <p>Skips windows whose tab state is not initialized. Off-the-record profiles only find groups
     * when {@code CROSS_WINDOW_TAB_GROUP_OPERATIONS} is enabled.
     *
     * @param tabGroupId The group to look for.
     * @param includeClosingGroups Whether to include groups pending closure.
     * @return The window id that holds the given tab group, or {@link
     *     TabWindowManager#INVALID_WINDOW_ID} if not found.
     */
    @WindowId
    int findWindowIdForTabGroup(TabGroupId tabGroupId, boolean includeClosingGroups);

    /**
     * Finds a {@link Tab} by ID for the bound profile across all tab sources (tabbed windows,
     * custom tabs, async tab params, and archived tabs). Prefer {@link #getTabById(int, int)} when
     * the window ID is known for a more efficient lookup.
     *
     * @param tabId The ID of the tab in question.
     * @return Specified {@link Tab} or {@code null} if the {@link Tab} is not found.
     */
    @Nullable Tab getTabById(@TabId int tabId);

    /**
     * Finds a {@link Tab} by ID in the specified window for the bound profile.
     *
     * @param tabId The ID of the tab in question.
     * @param windowId The ID of the window that holds the tab.
     * @return Specified {@link Tab} or {@code null} if the {@link Tab} is not found.
     */
    @Nullable Tab getTabById(@TabId int tabId, @WindowId int windowId);
}
