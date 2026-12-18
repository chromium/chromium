// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management.vertical_tabs;

import android.view.KeyEvent;
import android.view.View;

import androidx.annotation.VisibleForTesting;
import androidx.recyclerview.widget.RecyclerView;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tasks.tab_management.NestedTabReorderUtils;
import org.chromium.chrome.browser.tasks.tab_management.TabKeyEventHandler;
import org.chromium.chrome.browser.tasks.tab_management.TabListModel;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabListDataProvider;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;

/** Handles physical keyboard events and tab reordering for Vertical Tabs. */
@NullMarked
class VerticalTabKeyboardHandler implements VerticalTabRailLayout.KeyEventListener {
    // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
    private final TabModelSelector mTabModelSelector;
    private final TabListModel mModelList;
    private final TabListModel mPinnedTabsModelList;
    private final RecyclerView mRecyclerView;
    private final RecyclerView mPinnedTabsRecyclerView;
    private final VerticalTabItemHoverController mItemHoverController;
    private final @Nullable TabListDataProvider mDataProvider;

    /**
     * Constructs a {@link VerticalTabKeyboardHandler}.
     *
     * @param tabModelSelector The {@link TabModelSelector} for accessing tab models.
     * @param modelList The {@link TabListModel} for unpinned tabs.
     * @param pinnedTabsModelList The {@link TabListModel} for pinned tabs.
     * @param recyclerView The {@link RecyclerView} displaying unpinned tabs.
     * @param pinnedTabsRecyclerView The {@link RecyclerView} displaying pinned tabs.
     * @param itemHoverController The {@link VerticalTabItemHoverController} for hover state.
     * @param dataProvider The {@link TabListDataProvider} for tab and group lookups, or null to
     *     fall back to {@link TabModelSelector}.
     */
    VerticalTabKeyboardHandler(
            // TODO(crbug.com/562590772): Remove once all surfaces use TabListDataProvider.
            TabModelSelector tabModelSelector,
            TabListModel modelList,
            TabListModel pinnedTabsModelList,
            RecyclerView recyclerView,
            RecyclerView pinnedTabsRecyclerView,
            VerticalTabItemHoverController itemHoverController,
            @Nullable TabListDataProvider dataProvider) {
        mTabModelSelector = tabModelSelector;
        mModelList = modelList;
        mPinnedTabsModelList = pinnedTabsModelList;
        mRecyclerView = recyclerView;
        mPinnedTabsRecyclerView = pinnedTabsRecyclerView;
        mItemHoverController = itemHoverController;
        mDataProvider = dataProvider;
    }

    @Override
    public boolean onKeyEvent(KeyEvent event) {
        if (event.getKeyCode() == KeyEvent.KEYCODE_ESCAPE && event.hasNoModifiers()) {
            if (mItemHoverController.isHoverCardShowing()) {
                if (event.getAction() == KeyEvent.ACTION_DOWN) {
                    mItemHoverController.hideHoverCard();
                }
                return true;
            }
        }
        if (TabKeyEventHandler.isCtrlDpadReorderEvent(event)) {
            if (!mRecyclerView.hasFocus() && !mPinnedTabsRecyclerView.hasFocus()) {
                return false;
            }
            if (event.getAction() == KeyEvent.ACTION_DOWN) {
                return reorderKeyboardFocusedItem(TabKeyEventHandler.isMovePrevious(event));
            } else if (event.getAction() == KeyEvent.ACTION_UP) {
                return true;
            }
        }
        return false;
    }

    /**
     * Reorders the currently keyboard-focused item in Vertical Tabs.
     *
     * @param toPrevious Whether the item should be reordered to previous (up) or next (down).
     * @return Whether the item was successfully reordered.
     */
    @VisibleForTesting
    boolean reorderKeyboardFocusedItem(boolean toPrevious) {
        if (mPinnedTabsRecyclerView.hasFocus()) {
            return reorderFocusedChild(mPinnedTabsRecyclerView, mPinnedTabsModelList, toPrevious);
        }
        if (mRecyclerView.hasFocus()) {
            return reorderFocusedChild(mRecyclerView, mModelList, toPrevious);
        }
        return false;
    }

    private boolean reorderFocusedChild(
            RecyclerView recyclerView, TabListModel modelList, boolean toPrevious) {
        View focus = recyclerView.findFocus();
        if (focus == null) return false;
        View focusedChild = recyclerView.findContainingItemView(focus);
        if (focusedChild == null) return false;
        int pos = recyclerView.getChildAdapterPosition(focusedChild);
        if (pos == RecyclerView.NO_POSITION || pos >= modelList.size()) return false;
        if (toPrevious && pos == 0) return false;

        TabModel tabModel = getTabModelForItem(modelList.get(pos));
        if (tabModel == null) return false;

        return NestedTabReorderUtils.reorderItemInDirection(tabModel, modelList, pos, toPrevious);
    }

    private @Nullable TabModel getTabModelForItem(ListItem item) {
        if (mDataProvider == null) return mTabModelSelector.getCurrentModel();
        if (item.type == TabProperties.UiType.TAB_GROUP
                || TabProperties.isTabGroupHeader(item.model)) {
            TabGroupId groupId = NestedTabReorderUtils.getTabGroupId(item.model);
            return groupId != null ? mDataProvider.getTabModelForTabGroupId(groupId) : null;
        }
        return mDataProvider.getTabModelForTabId(TabProperties.getTabId(item.model));
    }

    /** Returns the data provider for testing. */
    @Nullable TabListDataProvider getDataProviderForTesting() {
        return mDataProvider;
    }
}
