// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import android.view.KeyEvent;

import org.chromium.base.Callback;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.Arrays;
import java.util.HashSet;
import java.util.LinkedHashSet;
import java.util.Set;

/**
 * Helper class for coordinating tab multi-selection logic across the Horizontal Tab Strip and
 * Vertical Tabs.
 *
 * <p>This centralizes the algorithms for modifier click handling (Ctrl/Meta+Click toggle,
 * Shift+Click range selection, active tab handover, and anchor management), ensuring identical
 * selection semantics across all desktop and tablet tab strip implementations.
 */
@NullMarked
public class TabMultiSelectHelper {
    private final Callback<Integer> mSelectTabCallback;
    private int mAnchorTabId = Tab.INVALID_TAB_ID;

    /**
     * Constructs a new {@link TabMultiSelectHelper}.
     *
     * @param selectTabCallback Callback to invoke when a tab should be made active.
     */
    public TabMultiSelectHelper(Callback<Integer> selectTabCallback) {
        mSelectTabCallback = selectTabCallback;
    }

    /**
     * Returns whether the tab model currently has multiple tabs selected.
     *
     * @param tabModel The {@link TabModel} to inspect.
     * @return true if more than one tab is currently selected in the model, false otherwise.
     */
    public static boolean hasMultipleTabsSelected(@Nullable TabModel tabModel) {
        return tabModel != null && tabModel.getMultiSelectedTabsCount() > 1;
    }

    /**
     * Handles a tab click event with modifier keys.
     *
     * @param tabModel The {@link TabModel} that holds the clicked tab.
     * @param clickedTabId The ID of the tab that was clicked.
     * @param modifiers The active keyboard modifiers from the {@link
     *     android.view.MotionEvent#getMetaState()}.
     * @return true if the click was handled as a multi-selection modifier click (Shift or Ctrl), or
     *     false if it was a normal click (meaning selection was cleared and caller should proceed
     *     with standard single-tab selection).
     */
    public boolean handleTabClick(@Nullable TabModel tabModel, int clickedTabId, int modifiers) {
        // Force flags are required for testing on an emulator, as key presses don't seem to be
        // propagated to the app.
        boolean isShiftPressed = (modifiers & KeyEvent.META_SHIFT_ON) != 0;
        boolean isCtrlPressed = (modifiers & (KeyEvent.META_CTRL_ON | KeyEvent.META_META_ON)) != 0;

        if (isShiftPressed && isCtrlPressed) {
            handleShiftClick(tabModel, clickedTabId, /* isDestructive= */ false);
            return true;
        } else if (isShiftPressed) {
            handleShiftClick(tabModel, clickedTabId, /* isDestructive= */ true);
            return true;
        } else if (isCtrlPressed) {
            handleCtrlClick(tabModel, clickedTabId);
            return true;
        } else {
            // Clear multi-selection and anchor tab.
            clearMultiSelection(tabModel, /* clearAnchor= */ true, /* notifyObservers= */ true);
            return false;
        }
    }

    /**
     * Handles a Ctrl+Click event, which toggles the selection state of a single tab. If the tab is
     * already in the multi-selection set, it is removed; otherwise, it is added. If the tab is
     * added to the selection, it is also set as the active tab.
     *
     * @param tabModel The {@link TabModel} that holds the clicked tab.
     * @param clickedTabId The ID of the tab that was clicked.
     */
    private void handleCtrlClick(@Nullable TabModel tabModel, int clickedTabId) {
        tabModel = getValidTabModel(tabModel, clickedTabId);
        if (tabModel == null) return;

        RecordUserAction.record("TabMultiSelect_ToggleSelected");
        if (toggleTabMultiSelection(tabModel, clickedTabId)) {
            // Select clicked tab.
            mSelectTabCallback.onResult(clickedTabId);
            // Clear anchor tab.
            mAnchorTabId = Tab.INVALID_TAB_ID;
        }
    }

    /**
     * Handles a Shift+Click event, which selects a range of tabs from an anchor tab to the clicked
     * tab.
     *
     * @param tabModel The {@link TabModel} that holds the clicked tab.
     * @param clickedTabId The ID of the tab that was clicked, representing the endpoint of the
     *     range.
     * @param isDestructive If true, any existing multi-selection is cleared before the new range is
     *     selected. If false, the new range is added to the existing selection.
     */
    private void handleShiftClick(
            @Nullable TabModel tabModel, int clickedTabId, boolean isDestructive) {
        tabModel = getValidTabModel(tabModel, clickedTabId);
        if (tabModel == null) return;

        if (isDestructive) {
            RecordUserAction.record("TabMultiSelect_ExtendSelectionTo");
        } else {
            RecordUserAction.record("TabMultiSelect_AddSelectionFromAnchorTo");
        }

        // Validate mAnchorTabId before clearing multi-selection on destructive Shift+Click. If an
        // external activation cleared the previous selection or the anchor tab was closed, the old
        // anchor is no longer selected and should re-anchor to the currently active tab.
        @Nullable Tab anchorTab =
                mAnchorTabId == Tab.INVALID_TAB_ID || !tabModel.isTabMultiSelected(mAnchorTabId)
                        ? null
                        : tabModel.getTabById(mAnchorTabId);
        if (anchorTab == null) {
            mAnchorTabId = TabModelUtils.getCurrentTabId(tabModel);
            anchorTab =
                    mAnchorTabId == Tab.INVALID_TAB_ID ? null : tabModel.getTabById(mAnchorTabId);
        }

        if (isDestructive) {
            clearMultiSelection(tabModel, /* clearAnchor= */ false, /* notifyObservers= */ false);
        }

        int anchorIndex =
                anchorTab == null ? TabModel.INVALID_TAB_INDEX : tabModel.indexOf(anchorTab);
        int clickedIndex = tabModel.indexOf(tabModel.getTabById(clickedTabId));

        int startIndex = Math.min(anchorIndex, clickedIndex);
        int endIndex = Math.max(anchorIndex, clickedIndex);

        Set<Integer> selectedTabIds = new LinkedHashSet<>();
        Set<TabGroupId> tabGroupIds = new HashSet<>();
        if (startIndex != -1 && endIndex != -1) {
            for (int i = startIndex; i <= endIndex; i++) {
                Tab tab = tabModel.getTabAt(i);
                if (tab == null) continue;
                int tabId = tab.getId();
                selectedTabIds.add(tabId);
                // If part of a tab group, expand the tab group.
                TabGroupId tabGroupId = tab.getTabGroupId();
                if (tabGroupId != null && !tabGroupIds.contains(tabGroupId)) {
                    tabModel.setTabGroupCollapsed(
                            tabGroupId, /* isCollapsed= */ false, /* animate= */ true);
                    tabGroupIds.add(tabGroupId);
                }
            }
        }
        if (isDestructive) {
            // Destructive ranges clear any previous selection above, so activate clickedTabId
            // before populating the new range.
            mSelectTabCallback.onResult(clickedTabId);
            tabModel.setTabsMultiSelected(/* tabIds= */ selectedTabIds, /* isSelected= */ true);
        } else {
            // Include the currently active tab before calling setTabsMultiSelected() so the
            // active-tab-in-set invariant holds even if an external switch left it outside the
            // range. Add the range before activating clickedTabId so setIndex() preserves existing
            // multi-selected tabs.
            if (!selectedTabIds.isEmpty()) {
                int oldSelectedTabId = TabModelUtils.getCurrentTabId(tabModel);
                if (oldSelectedTabId != Tab.INVALID_TAB_ID) {
                    selectedTabIds.add(oldSelectedTabId);
                }
            }
            tabModel.setTabsMultiSelected(/* tabIds= */ selectedTabIds, /* isSelected= */ true);
            mSelectTabCallback.onResult(clickedTabId);
        }
    }

    /**
     * Clears the entire set of multi-selected tabs.
     *
     * @param tabModel The {@link TabModel} whose multi-selection to clear.
     * @param clearAnchor If true, the anchor tab for Shift+Click range selection is also reset.
     * @param notifyObservers Whether to notify observers of the selection clear.
     */
    public void clearMultiSelection(
            @Nullable TabModel tabModel, boolean clearAnchor, boolean notifyObservers) {
        if (clearAnchor) {
            // Clear anchor tab.
            mAnchorTabId = Tab.INVALID_TAB_ID;
        }
        if (tabModel == null) return;
        tabModel.clearMultiSelection(/* notifyObservers= */ notifyObservers);
    }

    /**
     * Toggles multiSelection on the keyboard focused tab.
     *
     * @param tabModel The {@link TabModel} that holds the tab.
     * @param tabId The ID of the tab that currently has keyboard focus.
     */
    public void multiselectKeyboardFocusedItem(@Nullable TabModel tabModel, int tabId) {
        tabModel = getValidTabModel(tabModel, tabId);
        if (tabModel == null) return;

        RecordUserAction.record("TabMultiSelect_KeyboardToggleSelected");
        toggleTabMultiSelection(tabModel, tabId);
    }

    /**
     * Toggles the multi-selection state of a single tab. If the tab is already selected, it is
     * deselected (handing off active status if it is the current tab). Otherwise, it is added to
     * the multi-selection alongside the currently active tab.
     *
     * @param tabModel The {@link TabModel} that holds the tab.
     * @param tabId The ID of the tab to toggle.
     * @return True if the tab was newly added to the multi-selection, false otherwise.
     */
    private boolean toggleTabMultiSelection(TabModel tabModel, @TabId int tabId) {
        // If the tab is already multi-selected, unselect it.
        if (tabModel.isTabMultiSelected(tabId)) {
            if (tabId == TabModelUtils.getCurrentTabId(tabModel)) {
                deselectActiveTab(tabModel, tabId);
                return false;
            }
            tabModel.setTabsMultiSelected(Set.of(tabId), /* isSelected= */ false);
            return false;
        }

        int activeTabId = TabModelUtils.getCurrentTabId(tabModel);
        // Add the active tab alongside tabId before activating or completing the toggle so
        // setIndex() preserves the multi-selection and maintains the active-tab-in-set invariant.
        if (activeTabId != Tab.INVALID_TAB_ID && activeTabId != tabId) {
            tabModel.setTabsMultiSelected(
                    new LinkedHashSet<>(Arrays.asList(activeTabId, tabId)), /* isSelected= */ true);
        } else {
            tabModel.setTabsMultiSelected(Set.of(tabId), /* isSelected= */ true);
        }
        return true;
    }

    /**
     * Deselects the currently active tab (via Ctrl+Click or keyboard toggle) and transfers the
     * active status to another tab within the existing multi-selection. The new active tab will be
     * the earliest index tab in the current selection. If the active tab is the only one selected,
     * this method does nothing to prevent a state with no active tab.
     *
     * @param tabModel The {@link TabModel} that holds the tab.
     * @param tabId The ID of the currently active tab being deselected.
     */
    private void deselectActiveTab(TabModel tabModel, @TabId int tabId) {
        if (tabModel.getMultiSelectedTabsCount() <= 1 || tabModel.getCount() <= 1) {
            // Can't deselect the only tab.
            return;
        }

        // Find and select the new active tab, which will be the earliest index tab
        // in the selection that isn't the one being deselected.
        for (int i = 0; i < tabModel.getCount(); i++) {
            Tab tab = tabModel.getTabAt(i);
            if (tab != null && tab.getId() != tabId && tabModel.isTabMultiSelected(tab.getId())) {
                mSelectTabCallback.onResult(tab.getId());
                tabModel.setTabsMultiSelected(Set.of(tabId), /* isSelected= */ false);
                break;
            }
        }
    }

    /** Returns {@code tabModel} if it is non-null and contains {@code tabId}, or null otherwise. */
    private @Nullable TabModel getValidTabModel(@Nullable TabModel tabModel, @TabId int tabId) {
        if (tabModel == null || tabId == Tab.INVALID_TAB_ID || tabModel.getTabById(tabId) == null) {
            return null;
        }
        return tabModel;
    }

    /** Returns the current anchor tab ID for Shift+Click range selection. */
    public int getAnchorTabIdForTesting() {
        return mAnchorTabId;
    }

    /** Sets the anchor tab ID for testing Shift+Click range selection. */
    void setAnchorTabIdForTesting(int anchorTabId) {
        mAnchorTabId = anchorTabId;
    }
}
