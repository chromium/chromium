// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.url.GURL;

import java.util.Collection;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/**
 * Utility class providing static helper methods for next-tab selection heuristics when tabs are
 * closed or tab groups are collapsed.
 */
@NullMarked
public class NextTabSelectionUtil {

    private NextTabSelectionUtil() {}

    /**
     * Returns the next tab to select after closing the given tabs.
     *
     * @param model The {@link TabModel} to act on.
     * @param modelDelegate The {@link TabModelDelegate} to check other models, or null.
     * @param closingTabs The list of tabs that are closing.
     * @param uponExit Whether the app is closing as a result of this tab closure.
     * @return The next tab to select after closing the given tabs or null if no tab could be found.
     */
    public static @Nullable Tab getNextTabIfClosed(
            TabModel model,
            @Nullable TabModelDelegate modelDelegate,
            List<Tab> closingTabs,
            boolean uponExit) {
        return getNextTabIfClosed(
                model,
                modelDelegate,
                closingTabs,
                uponExit,
                closingTabs.size() == 1 ? TabCloseType.SINGLE : TabCloseType.MULTIPLE);
    }

    /**
     * Returns the next tab to select after closing the given tabs.
     *
     * <p>Selection order heuristics:
     *
     * <ol>
     *   <li>If closing a tab in a non-active model, return current tab of active model.
     *   <li>If the current tab is not closing, stay on the current tab.
     *   <li>If closing upon exit, return the most recent active tab.
     *   <li>If the closing current tab is in a Split View, prefer a non-closing tab in the same
     *       Split View.
     *   <li>If hierarchical next tab policy is active, prefer the hierarchical next tab.
     *   <li>Prefer a non-closing tab in the same expanded tab group as the closing tab.
     *   <li>Fall back to finding the nearest expanded non-closing tab (or collapsed if no expanded
     *       tab exists).
     * </ol>
     *
     * @param model The {@link TabModel} to act on.
     * @param modelDelegate The {@link TabModelDelegate} to check other models, or null.
     * @param closingTabs The list of tabs that are closing.
     * @param uponExit Whether the app is closing as a result of this tab closure.
     * @param tabCloseType The type of tab closure.
     * @return The next tab to select after closing the given tabs or null if no tab could be found.
     */
    public static @Nullable Tab getNextTabIfClosed(
            TabModel model,
            @Nullable TabModelDelegate modelDelegate,
            List<Tab> closingTabs,
            boolean uponExit,
            @TabCloseType int tabCloseType) {
        // If closing a tab in the non-active model, select the current tab in the active model.
        if (!model.isActiveModel() && modelDelegate != null) {
            Tab otherModelTab = TabModelUtils.getCurrentTab(modelDelegate.getCurrentModel());
            return otherModelTab != null && !otherModelTab.isClosing() ? otherModelTab : null;
        }

        // If the current tab is not closing, return it.
        Tab currentTab = model.getCurrentTabSupplier().get();
        if (validNextTab(currentTab) && !closingTabs.contains(currentTab)) {
            return currentTab;
        }

        // If uponExit, select the next most recent tab.
        if (uponExit) {
            Tab nextMostRecentTab = TabModelUtils.getMostRecentTab(model, closingTabs);
            if (validNextTab(nextMostRecentTab)) {
                return nextMostRecentTab;
            }
        }

        // At this point, the current tab is closing. If it is in a Split View, select the other tab
        // in the same Split View.
        if (tabCloseType != TabCloseType.ALL) {
            Tab tabInSameSplitView = findNotClosingTabInSameSplit(model, currentTab, closingTabs);
            if (tabInSameSplitView != null) {
                return tabInSameSplitView;
            }
        }

        // Select the hierarchical next tab if policy is active.
        if (closingTabs.size() == 1
                && NextTabPolicy.HIERARCHICAL == model.getNextTabPolicySupplier().get()) {
            Tab hierarchicalNextTab = model.getHierarchicalNextTab(closingTabs.get(0), closingTabs);
            if (hierarchicalNextTab != null) {
                return hierarchicalNextTab;
            }
        }

        // Select a nearby tab if one exists.
        if (tabCloseType != TabCloseType.ALL) {
            int anchorIndex = findAnchorIndex(model, currentTab, closingTabs);

            // Prefer a tab in the same tab group as the anchor tab.
            Tab sameGroupTab = findNotClosingTabInSameGroup(model, anchorIndex, closingTabs);
            if (validNextTab(sameGroupTab)) {
                return sameGroupTab;
            }

            Tab nearbyTab = findNearbyNotClosingTab(model, anchorIndex, closingTabs);
            if (validNextTab(nearbyTab)) {
                return nearbyTab;
            }
        }

        // If closing the last off-the-record tab, select the current normal tab.
        if (modelDelegate != null && model.isOffTheRecord()) {
            Tab regularCurrentTab = TabModelUtils.getCurrentTab(modelDelegate.getModel(false));
            if (validNextTab(regularCurrentTab)) {
                return regularCurrentTab;
            }
        }

        return null;
    }

    /**
     * Returns the tab that is closest to the given index, if any. Prioritizes expanded tabs over
     * collapsed tabs.
     *
     * @param tabIterable The iterable of tabs to act on.
     * @param closingIndex The index of the tab that is closing.
     * @param closingTabs The list of tabs that are closing. This is used to avoid returning a tab
     *     that is closing.
     * @return The closest tab or null if no tab could be found.
     */
    public static @Nullable Tab findNearbyNotClosingTab(
            Iterable<Tab> tabIterable, int closingIndex, List<Tab> closingTabs) {
        TabModel model = (tabIterable instanceof TabModel tabModel) ? tabModel : null;

        Tab expandedLeftCandidate = null;
        Tab expandedRightCandidate = null;
        Tab collapsedLeftCandidate = null;
        Tab collapsedRightCandidate = null;

        Set<Tab> closingTabSet =
                closingTabs instanceof Set ? (Set<Tab>) closingTabs : new HashSet<>(closingTabs);

        int currentIndex = 0;

        for (Tab tab : tabIterable) {
            if (validNextTab(tab, closingTabSet)) {
                boolean isCollapsed = model != null && isTabGroupCollapsed(model, tab);
                if (currentIndex < closingIndex) {
                    if (!isCollapsed) {
                        expandedLeftCandidate = tab;
                    }
                    collapsedLeftCandidate = tab;
                } else if (currentIndex > closingIndex) {
                    if (!isCollapsed && expandedRightCandidate == null) {
                        expandedRightCandidate = tab;
                    }
                    if (collapsedRightCandidate == null) {
                        collapsedRightCandidate = tab;
                    }
                }
            }
            currentIndex++;
        }

        if (expandedRightCandidate != null) return expandedRightCandidate;
        if (expandedLeftCandidate != null) return expandedLeftCandidate;
        if (collapsedRightCandidate != null) return collapsedRightCandidate;
        return collapsedLeftCandidate;
    }

    /**
     * Returns the index that nearby tab selection is anchored on: the current tab if it is closing
     * and is not a blank new tab, else the first closing tab that is not a blank new tab, else the
     * current tab, else the first closing tab.
     *
     * <p>The current tab is preferred because its selection is the one being replaced, so staying
     * near it is less disruptive than moving to wherever an unrelated closing tab happened to be.
     *
     * @param model The {@link TabModel} to act on.
     * @param currentTab The currently selected tab, or null if there is none.
     * @param closingTabs The list of tabs that are closing.
     * @return The index to anchor selection on.
     */
    private static int findAnchorIndex(
            TabModel model, @Nullable Tab currentTab, List<Tab> closingTabs) {
        // Prefer the current tab, as its selection is the one being replaced.
        if (currentTab != null && isNotNewTab(currentTab) && closingTabs.contains(currentTab)) {
            int currentIndex = model.indexOf(currentTab);
            if (currentIndex != TabModel.INVALID_TAB_INDEX) return currentIndex;
        }

        // Search for the first closing tab that is not a new tab.
        for (Tab tab : closingTabs) {
            if (isNotNewTab(tab)) {
                int index = model.indexOf(tab);
                if (index != TabModel.INVALID_TAB_INDEX) return index;
            }
        }

        // Fallback to the active tab if all closing tabs were blank new tabs.
        if (currentTab != null) {
            int currentIndex = model.indexOf(currentTab);
            if (currentIndex != TabModel.INVALID_TAB_INDEX) return currentIndex;
        }

        // Ultimate fallback to the first closing tab if all else fails.
        return model.indexOf(closingTabs.get(0));
    }

    /**
     * Returns a non-closing tab that shares a Split View with {@code tab}.
     *
     * @param model The {@link TabModel} to act on.
     * @param tab The {@link Tab} whose Split View to search.
     * @param closingTabs The list of tabs that are closing.
     * @return A non-closing partner tab in the same Split View, or null if {@code tab} is not in a
     *     Split View or all tabs in the Split View are closing.
     */
    private static @Nullable Tab findNotClosingTabInSameSplit(
            TabModel model, @Nullable Tab tab, List<Tab> closingTabs) {
        if (tab == null) return null;

        SplitTabId splitTabId = tab.getSplitTabId();
        if (splitTabId == null) return null;

        SplitTabData splitTabData = model.getSplitTabData(splitTabId);
        if (splitTabData == null) return null;

        for (Tab splitTab : splitTabData.tabs) {
            if (splitTab != tab && validNextTab(splitTab, closingTabs)) {
                return splitTab;
            }
        }
        return null;
    }

    /**
     * Returns the nearest non-closing tab that shares a tab group with the tab at {@code
     * anchorIndex}. This mirrors the desktop behavior in {@code
     * TabStripModel::DetermineNewSelectedIndex}, which prefers a tab in the closing tab's parent
     * collection before falling back to the nearest tab overall.
     *
     * @param model The {@link TabModel} to act on.
     * @param anchorIndex The index that selection is anchored on.
     * @param closingTabs The list of tabs that are closing.
     * @return The nearest non-closing tab in the same tab group, or null if the anchor tab is not
     *     grouped, its group is collapsed, or every tab in the group is closing.
     */
    private static @Nullable Tab findNotClosingTabInSameGroup(
            TabModel model, int anchorIndex, List<Tab> closingTabs) {
        if (anchorIndex == TabModel.INVALID_TAB_INDEX) return null;

        Tab anchorTab = model.getTabAt(anchorIndex);
        if (anchorTab == null) return null;

        // Don't keep selection inside a collapsed tab group.
        TabGroupId groupId = anchorTab.getTabGroupId();
        if (groupId == null || model.getTabGroupCollapsed(groupId)) {
            return null;
        }

        List<Tab> tabsInGroup = model.getTabsInGroup(groupId);
        int indexInGroup = tabsInGroup.indexOf(anchorTab);
        if (indexInGroup == -1) return null;

        return findNearbyNotClosingTab(tabsInGroup, indexInGroup, closingTabs);
    }

    private static boolean isTabGroupCollapsed(TabModel model, Tab tab) {
        TabGroupId groupId = tab.getTabGroupId();
        return groupId != null && model.getTabGroupCollapsed(groupId);
    }

    private static boolean validNextTab(@Nullable Tab tab, Collection<Tab> closingTabs) {
        return tab != null && !tab.isClosing() && !closingTabs.contains(tab);
    }

    private static boolean validNextTab(@Nullable Tab tab) {
        return tab != null && !tab.isClosing();
    }

    private static boolean isNotNewTab(@Nullable Tab tab) {
        if (tab == null || tab.isClosing()) return false;
        GURL url = tab.getUrl();
        if (url == null) return false;

        return !UrlUtilities.isNtpUrl(url);
    }
}
