// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.recent_tabs;

import android.text.TextUtils;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSession;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSessionTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.components.tab_group_sync.OpeningSource;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;

import java.util.ArrayList;
import java.util.List;
import java.util.Set;

/**
 * Restores selected foreign session tabs and matched saved tab groups in source session order.
 *
 * <p>Contiguous ungrouped runs are batch-restored in the background via {@link
 * ForeignSessionHelper#openForeignSessionTabsInBackground}, preserving any existing active tab and
 * selecting index 0 if the model had no active tab. Matched saved groups are re-validated at accept
 * time, skipping already-open groups and falling back to ungrouped restore otherwise.
 */
@NullMarked
public final class RestoreTabsGroupRestorer {
    /** An item chosen for restore in source session order: either a loose tab or a group. */
    public static final class RestoreItem {
        public final @Nullable String groupSyncId;
        public final List<ForeignSessionTab> tabs;

        private RestoreItem(@Nullable String groupSyncId, List<ForeignSessionTab> tabs) {
            this.groupSyncId = groupSyncId;
            this.tabs = tabs;
        }

        /** Creates a restore item for a single ungrouped foreign tab. */
        public static RestoreItem forTab(ForeignSessionTab tab) {
            return new RestoreItem(/* groupSyncId= */ null, List.of(tab));
        }

        /** Creates a restore item for a matched saved tab group and its fallback foreign tabs. */
        public static RestoreItem forGroup(
                String groupSyncId, List<ForeignSessionTab> foreignTabs) {
            assert !TextUtils.isEmpty(groupSyncId);
            assert !foreignTabs.isEmpty();
            return new RestoreItem(groupSyncId, List.copyOf(foreignTabs));
        }
    }

    /** Counts of restored groups and tabs from a single restore invocation. */
    public static final class Result {
        public final int openedGroupCount;
        public final int skippedAlreadyOpenGroupCount;
        public final int fallbackGroupCount;
        public final int restoredUngroupedTabCount;

        Result(int opened, int skippedAlreadyOpen, int fallback, int restoredUngrouped) {
            openedGroupCount = opened;
            skippedAlreadyOpenGroupCount = skippedAlreadyOpen;
            fallbackGroupCount = fallback;
            restoredUngroupedTabCount = restoredUngrouped;
        }
    }

    private final ForeignSessionHelper mForeignSessionHelper;
    private final TabModel mRegularTabModel;
    private final @Nullable TabGroupSyncService mTabGroupSyncService;
    private final @Nullable TabGroupUiActionHandler mTabGroupUiActionHandler;

    /**
     * Creates a restorer bound to the regular tab model and Tab Group Sync services.
     *
     * @param foreignSessionHelper Helper used to batch-restore ungrouped foreign tabs.
     * @param regularTabModel Non-incognito tab model that receives restored tabs.
     * @param tabGroupSyncService Service used to re-validate saved groups at accept time, or null
     *     when Tab Group Sync is unavailable.
     * @param tabGroupUiActionHandler Handler used to open closed saved tab groups, or null when
     *     unavailable.
     */
    public RestoreTabsGroupRestorer(
            ForeignSessionHelper foreignSessionHelper,
            TabModel regularTabModel,
            @Nullable TabGroupSyncService tabGroupSyncService,
            @Nullable TabGroupUiActionHandler tabGroupUiActionHandler) {
        assert !regularTabModel.isOffTheRecord();
        mForeignSessionHelper = foreignSessionHelper;
        mRegularTabModel = regularTabModel;
        mTabGroupSyncService = tabGroupSyncService;
        mTabGroupUiActionHandler = tabGroupUiActionHandler;
    }

    /** Restores {@code items} from {@code session} in source session order. */
    public Result restore(ForeignSession session, List<RestoreItem> items) {
        int opened = 0;
        int skipped = 0;
        int fallback = 0;
        int restoredUngrouped = 0;
        @Nullable Set<String> exposedIds = null;
        List<ForeignSessionTab> pending = new ArrayList<>();
        for (RestoreItem item : items) {
            String groupSyncId = item.groupSyncId;
            if (groupSyncId == null) {
                pending.addAll(item.tabs);
                continue;
            }

            if (mTabGroupSyncService == null || mTabGroupUiActionHandler == null) {
                fallback++;
                pending.addAll(item.tabs);
                continue;
            }

            // Snapshot exposed IDs once to exclude hidden or migrating groups.
            if (exposedIds == null) {
                exposedIds = Set.of(mTabGroupSyncService.getAllGroupIds());
            }

            SavedTabGroup group =
                    exposedIds.contains(groupSyncId)
                            ? mTabGroupSyncService.getGroup(groupSyncId)
                            : null;

            // Skip groups that are already open to avoid duplicates.
            if (group != null && group.localId != null) {
                skipped++;
                continue;
            }

            // Fall back to ungrouped restore for hidden, deleted, archived, shared, or empty
            // groups.
            if (!isEligibleClosedGroup(group)) {
                fallback++;
                pending.addAll(item.tabs);
                continue;
            }

            // Flush preceding loose tabs before opening the group to keep session order.
            restoredUngrouped += flushUngrouped(session, pending);

            // Open the synced group, or queue its tabs for ungrouped fallback if opening fails.
            if (mTabGroupUiActionHandler.openTabGroup(
                    groupSyncId, OpeningSource.OPENED_FROM_RESTORE_TABS_PROMO)) {
                opened++;
            } else {
                fallback++;
                pending.addAll(item.tabs);
            }
        }

        // Flush any trailing loose or fallback tabs.
        restoredUngrouped += flushUngrouped(session, pending);

        // Background launches leave an empty active model without a selected tab. Select index 0 so
        // callers such as Hub navigation and window moves always see a valid active tab.
        if (mRegularTabModel.getCount() > 0
                && mRegularTabModel.index() == TabList.INVALID_TAB_INDEX) {
            mRegularTabModel.setIndex(0, TabSelectionType.FROM_NEW);
        }

        return new Result(opened, skipped, fallback, restoredUngrouped);
    }

    private static boolean isEligibleClosedGroup(@Nullable SavedTabGroup group) {
        return group != null
                && group.archivalTimeMs == null
                && TextUtils.isEmpty(group.collaborationId)
                && !group.savedTabs.isEmpty();
    }

    private int flushUngrouped(ForeignSession session, List<ForeignSessionTab> pending) {
        if (pending.isEmpty()) return 0;

        int restoredCount = 0;
        @TabId
        int[] restoredTabIds =
                mForeignSessionHelper.openForeignSessionTabsInBackground(
                        pending, session, mRegularTabModel);
        for (@TabId int tabId : restoredTabIds) {
            if (tabId != Tab.INVALID_TAB_ID) restoredCount++;
        }
        pending.clear();
        return restoredCount;
    }
}
