// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_ui.undo_tab_close_snackbar;

import android.content.Context;
import android.util.SparseIntArray;

import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab_ui.R;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;

/** Shared helper that executes tab-closure undo against a {@link TabModel}. */
@NullMarked
public final class UndoClosureRestorer {
    private UndoClosureRestorer() {}

    /**
     * Restores the closed tabs captured in {@code snapshot} via {@code tabModel}, recording user
     * actions and running any post-restore callback on success, or showing a failure notification
     * snackbar when no tabs could be restored.
     *
     * @param tabModel The {@link TabModel} to restore closed tabs into.
     * @param snapshot The closure snapshot captured when the tabs were closed.
     * @param reselect Whether to reselect a tab that was selected prior to closure.
     * @param context The {@link Context} used to resolve snackbar strings.
     * @param snackbarManager Optional {@link SnackbarManager} used to show a failure notification.
     * @param tabGroupUiActionHandler Optional {@link TabGroupUiActionHandler} used to reopen hidden
     *     synced tab groups during undo.
     * @return {@code true} if at least one tab was restored, {@code false} otherwise.
     */
    public static boolean restoreClosure(
            TabModel tabModel,
            UndoClosureSnapshot snapshot,
            boolean reselect,
            Context context,
            @Nullable SnackbarManager snackbarManager,
            @Nullable TabGroupUiActionHandler tabGroupUiActionHandler) {
        int[] restoredTabIds =
                tabModel.restoreClosedTabsForUndo(snapshot, reselect, tabGroupUiActionHandler);
        boolean anyRestored = false;
        for (int tabId : restoredTabIds) {
            if (tabId != Tab.INVALID_TAB_ID) {
                anyRestored = true;
                break;
            }
        }

        if (anyRestored) {
            recordUndoCloseMetrics(snapshot);
            if (snapshot.undoCallback != null) {
                snapshot.undoCallback.onUndo(buildOldToNewTabIds(snapshot, restoredTabIds));
            }
            return true;
        }

        if (snackbarManager != null) {
            int messageResId =
                    snapshot.tabs.size() == 1
                            ? R.string.undo_tab_restore_failed_message
                            : R.string.undo_tabs_restore_failed_message;
            snackbarManager.showSnackbar(
                    Snackbar.make(
                            context.getString(messageResId),
                            /* controller= */ null,
                            Snackbar.TYPE_NOTIFICATION,
                            Snackbar.UMA_TAB_CLOSE_UNDO));
        }
        return false;
    }

    private static void recordUndoCloseMetrics(UndoClosureSnapshot snapshot) {
        switch (snapshot.closingSource) {
            case TabClosingSource.TABLET_TAB_STRIP:
                RecordUserAction.record("TabletTabStrip.UndoCloseTab");
                return;
            case TabClosingSource.BOTTOM_TAB_GROUP_STRIP:
                if (!snapshot.isAllTabs && snapshot.tabs.size() == 1) {
                    RecordUserAction.record("TabStrip.UndoCloseTab");
                }
                return;
            case TabClosingSource.GRID_TAB_SWITCHER:
                if (snapshot.isAllTabs) return;
                if (isSingleWholeTabGroup(snapshot)) {
                    RecordUserAction.record("GridTabSwitcher.UndoCloseTabGroup");
                } else if (snapshot.tabs.size() == 1) {
                    RecordUserAction.record("GridTabSwitch.UndoCloseTab");
                }
                return;
            case TabClosingSource.VERTICAL_TAB_STRIP:
                if (snapshot.isAllTabs) return;
                if (isSingleWholeTabGroup(snapshot)) {
                    RecordUserAction.record("Android.VerticalTabs.UndoCloseTabGroup");
                } else if (snapshot.tabs.size() == 1) {
                    RecordUserAction.record("Android.VerticalTabs.UndoCloseTab");
                }
                return;
            default:
                return;
        }
    }

    private static boolean isSingleWholeTabGroup(UndoClosureSnapshot snapshot) {
        if (snapshot.tabs.isEmpty() || snapshot.groups.size() != 1) return false;
        UndoClosureSnapshot.GroupData groupData = snapshot.groups.values().iterator().next();
        if (groupData.survivesInModel) return false;
        for (UndoClosureSnapshot.ClosedTab tab : snapshot.tabs) {
            if (tab.groupId == null) return false;
        }
        return true;
    }

    private static SparseIntArray buildOldToNewTabIds(
            UndoClosureSnapshot snapshot, int[] restoredTabIds) {
        int count = Math.min(snapshot.tabs.size(), restoredTabIds.length);
        SparseIntArray oldToNewTabIds = new SparseIntArray(count);
        for (int i = 0; i < count; i++) {
            @TabId int newTabId = restoredTabIds[i];
            if (newTabId != Tab.INVALID_TAB_ID) {
                oldToNewTabIds.put(snapshot.tabs.get(i).id, newTabId);
            }
        }
        return oldToNewTabIds;
    }
}
