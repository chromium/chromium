// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_group_sync;

import static org.chromium.build.NullUtil.assertNonNull;

import android.text.TextUtils;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;

import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * Matches the open tabs of a foreign session to saved tab groups by the saved tab GUID that each
 * session tab carries. The class has no service dependencies so the Restore Tabs promo can call it
 * with a snapshot of both inputs.
 *
 * <p>Rules:
 *
 * <ul>
 *   <li>Archived, empty, and shared groups never match.
 *   <li>Pinned session tabs never join a group.
 *   <li>An unpinned foreign tab joins a group when its saved tab GUID matches a tab in that group,
 *       in ascending session order. Foreign tabs with an absent or stale saved tab GUID do not
 *       match and remain loose tabs.
 * </ul>
 */
@NullMarked
public final class TabGroupRestoreMatcher {
    /** A foreign session tab, in visual order. */
    public static final class SessionTabRef {
        public final boolean pinned;
        public final @Nullable String savedTabGuid;

        /**
         * Creates a reference to a foreign tab.
         *
         * @param pinned Whether the tab is pinned on the source device.
         * @param savedTabGuid The saved tab GUID ({@code SavedTabGroupTab.syncId}) the tab
         *     corresponds to, if any.
         */
        public SessionTabRef(boolean pinned, @Nullable String savedTabGuid) {
            this.pinned = pinned;
            this.savedTabGuid = savedTabGuid;
        }
    }

    /** A saved group matched to foreign tabs. */
    public static final class GroupMatch {
        public final String syncId;
        public final boolean alreadyOpen;

        /** Indices into the foreign tab list, in ascending session order. */
        public final List<Integer> tabIndices;

        private GroupMatch(String syncId, boolean alreadyOpen, List<Integer> tabIndices) {
            this.syncId = syncId;
            this.alreadyOpen = alreadyOpen;
            this.tabIndices = Collections.unmodifiableList(tabIndices);
        }
    }

    private TabGroupRestoreMatcher() {}

    /**
     * Returns the saved groups that match foreign tabs, ordered by their leftmost foreign tab.
     *
     * @param tabs The foreign tabs in visual order.
     * @param groups The saved groups to consider.
     */
    public static List<GroupMatch> match(List<SessionTabRef> tabs, List<SavedTabGroup> groups) {
        Map<String, SavedTabGroup> tabIdToGroup = buildTabIdToGroupMap(groups);
        if (tabIdToGroup.isEmpty()) return Collections.emptyList();

        Map<SavedTabGroup, List<Integer>> matchedTabsByGroup = new LinkedHashMap<>();
        for (int i = 0; i < tabs.size(); i++) {
            SessionTabRef tab = tabs.get(i);
            String savedTabGuid = tab.savedTabGuid;
            if (tab.pinned || TextUtils.isEmpty(savedTabGuid)) continue;

            SavedTabGroup group = tabIdToGroup.get(savedTabGuid);
            if (group == null) continue;

            matchedTabsByGroup.computeIfAbsent(group, k -> new ArrayList<>()).add(i);
        }

        List<GroupMatch> matches = new ArrayList<>(matchedTabsByGroup.size());
        for (Map.Entry<SavedTabGroup, List<Integer>> entry : matchedTabsByGroup.entrySet()) {
            SavedTabGroup group = entry.getKey();
            matches.add(
                    new GroupMatch(
                            assertNonNull(group.syncId),
                            /* alreadyOpen= */ group.localId != null,
                            entry.getValue()));
        }
        return matches;
    }

    /** Maps each eligible saved tab sync ID to its owning group. */
    private static Map<String, SavedTabGroup> buildTabIdToGroupMap(List<SavedTabGroup> groups) {
        Map<String, SavedTabGroup> tabIdToGroup = new HashMap<>();
        for (SavedTabGroup group : groups) {
            // Shared tab groups sync under a separate data type and are out of scope for promo
            // group restore. Sessions sync does not tag shared tabs with a saved tab GUID, so
            // skipping shared groups here leaves any such tabs ungrouped without extra caller
            // handling.
            if (TextUtils.isEmpty(group.syncId)
                    || group.archivalTimeMs != null
                    || !TextUtils.isEmpty(group.collaborationId)
                    || group.savedTabs.isEmpty()) {
                continue;
            }
            for (SavedTabGroupTab savedTab : group.savedTabs) {
                String tabSyncId = savedTab.syncId;
                if (!TextUtils.isEmpty(tabSyncId)) {
                    tabIdToGroup.putIfAbsent(tabSyncId, group);
                }
            }
        }
        return tabIdToGroup;
    }
}
