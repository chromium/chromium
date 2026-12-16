// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.recent_tabs;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.text.TextUtils;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSession;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSessionTab;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSessionWindow;
import org.chromium.chrome.browser.tab_group_sync.TabGroupRestoreMatcher;
import org.chromium.chrome.browser.tab_group_sync.TabGroupRestoreMatcher.GroupMatch;
import org.chromium.chrome.browser.tab_group_sync.TabGroupRestoreMatcher.SessionTabRef;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupColorId;

import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * Builds the session-ordered list of review entries for a foreign device by matching foreign
 * session tabs against synced tab groups.
 */
@NullMarked
public final class RestoreTabsGroupListBuilder {
    /** A review list entry in source session order: either a single loose tab or a tab group. */
    public static final class ReviewEntry {
        /** Sync ID of the matched group, or null for an ungrouped tab. */
        public final @Nullable String groupSyncId;

        /** Synced group title, or null for an ungrouped tab. */
        public final @Nullable String title;

        /** Tab group swatch color, or GREY for an ungrouped tab. */
        public final @TabGroupColorId int colorId;

        /** Whether this group is already open in the local tab model. */
        public final boolean alreadyOpen;

        /** Single tab for an ungrouped entry, or matched group tabs in session order. */
        public final List<ForeignSessionTab> tabs;

        private ReviewEntry(
                @Nullable String groupSyncId,
                @Nullable String title,
                @TabGroupColorId int colorId,
                boolean alreadyOpen,
                List<ForeignSessionTab> tabs) {
            this.groupSyncId = groupSyncId;
            this.title = title;
            this.colorId = colorId;
            this.alreadyOpen = alreadyOpen;
            this.tabs = tabs;
        }

        /** Creates a review entry for a single ungrouped foreign tab. */
        public static ReviewEntry forTab(ForeignSessionTab tab) {
            return new ReviewEntry(
                    /* groupSyncId= */ null,
                    /* title= */ null,
                    TabGroupColorId.GREY,
                    /* alreadyOpen= */ false,
                    List.of(tab));
        }

        /** Creates a review entry for a matched synced tab group and its foreign tabs. */
        public static ReviewEntry forGroup(
                String groupSyncId,
                @Nullable String title,
                @TabGroupColorId int colorId,
                boolean alreadyOpen,
                List<ForeignSessionTab> tabs) {
            assert !TextUtils.isEmpty(groupSyncId);
            assert !tabs.isEmpty();
            return new ReviewEntry(groupSyncId, title, colorId, alreadyOpen, List.copyOf(tabs));
        }

        /** Returns whether this entry represents a synced tab group rather than a single tab. */
        public boolean isGroup() {
            return groupSyncId != null;
        }
    }

    /** Interleaved review entries and the total number of restorable tabs for a foreign device. */
    public static final class BuildResult {
        public final List<ReviewEntry> entries;
        public final int restorableTabCount;

        BuildResult(List<ReviewEntry> entries, int restorableTabCount) {
            this.entries = entries;
            this.restorableTabCount = restorableTabCount;
        }
    }

    private RestoreTabsGroupListBuilder() {}

    /**
     * Loads synced tab groups for {@code profile} once for matching across {@code sessions},
     * returning empty if the feature is disabled, sync is unready, or no session has a matchable
     * tab.
     */
    public static List<SavedTabGroup> getSavedGroupsForMatching(
            Profile profile, List<ForeignSession> sessions) {
        for (ForeignSession session : sessions) {
            for (ForeignSessionWindow window : session.windows) {
                if (hasMatchableTab(window.tabs)) {
                    return getSavedGroupsForMatching(profile);
                }
            }
        }
        return Collections.emptyList();
    }

    /** Flattens all windows in {@code session} and builds its grouped review list. */
    public static BuildResult buildForSession(Profile profile, ForeignSession session) {
        return build(profile, flattenTabs(session));
    }

    /**
     * Flattens all windows in {@code session} and builds its grouped review list using preloaded
     * {@code savedGroups}.
     */
    public static BuildResult buildForSession(
            ForeignSession session, List<SavedTabGroup> savedGroups) {
        return build(flattenTabs(session), savedGroups);
    }

    /**
     * Matches foreign session tabs against synced tab groups for {@code profile} and returns
     * interleaved review entries in source session order.
     */
    public static BuildResult build(Profile profile, List<ForeignSessionTab> tabs) {
        if (!hasMatchableTab(tabs)) {
            return buildFlatResult(tabs);
        }
        return build(tabs, getSavedGroupsForMatching(profile));
    }

    private static BuildResult build(
            List<ForeignSessionTab> tabs, List<SavedTabGroup> savedGroups) {
        if (savedGroups.isEmpty() || !hasMatchableTab(tabs)) {
            return buildFlatResult(tabs);
        }

        List<SessionTabRef> refs = new ArrayList<>(tabs.size());
        for (ForeignSessionTab tab : tabs) {
            refs.add(new SessionTabRef(tab.pinned, tab.savedTabGuid));
        }
        List<GroupMatch> matches = TabGroupRestoreMatcher.match(refs, savedGroups);
        if (matches.isEmpty()) {
            return buildFlatResult(tabs);
        }

        return buildGroupedResult(tabs, savedGroups, matches);
    }

    private static List<ForeignSessionTab> flattenTabs(ForeignSession session) {
        List<ForeignSessionTab> tabs = new ArrayList<>();
        for (ForeignSessionWindow window : session.windows) {
            tabs.addAll(window.tabs);
        }
        return tabs;
    }

    /** Returns whether any unpinned tab has a non-empty saved tab GUID to match. */
    private static boolean hasMatchableTab(List<ForeignSessionTab> tabs) {
        for (ForeignSessionTab tab : tabs) {
            if (!tab.pinned && !TextUtils.isEmpty(tab.savedTabGuid)) {
                return true;
            }
        }
        return false;
    }

    /** Wraps each tab as an ungrouped entry when no synced groups apply. */
    private static BuildResult buildFlatResult(List<ForeignSessionTab> tabs) {
        List<ReviewEntry> entries = new ArrayList<>(tabs.size());
        for (ForeignSessionTab tab : tabs) {
            entries.add(ReviewEntry.forTab(tab));
        }
        return new BuildResult(entries, tabs.size());
    }

    /** Interleaves matched groups at their first tab index with remaining ungrouped tabs. */
    private static BuildResult buildGroupedResult(
            List<ForeignSessionTab> tabs,
            List<SavedTabGroup> savedGroups,
            List<GroupMatch> matches) {
        Map<String, SavedTabGroup> groupsBySyncId = new HashMap<>(savedGroups.size());
        for (SavedTabGroup group : savedGroups) {
            if (group.syncId != null) {
                groupsBySyncId.put(group.syncId, group);
            }
        }
        // Anchor each group at its first matched tab and suppress its remaining tabs from loose
        // rows.
        Map<Integer, GroupMatch> groupStartByFirstIndex = new HashMap<>(matches.size());
        boolean[] isTabGrouped = new boolean[tabs.size()];
        for (GroupMatch match : matches) {
            groupStartByFirstIndex.put(match.tabIndices.get(0), match);
            for (int index : match.tabIndices) {
                isTabGrouped[index] = true;
            }
        }

        List<ReviewEntry> entries = new ArrayList<>();
        int restorableTabCount = 0;
        for (int i = 0; i < tabs.size(); i++) {
            GroupMatch match = groupStartByFirstIndex.get(i);
            if (match != null) {
                SavedTabGroup savedGroup = assumeNonNull(groupsBySyncId.get(match.syncId));
                List<ForeignSessionTab> groupTabs = new ArrayList<>(match.tabIndices.size());
                for (int index : match.tabIndices) {
                    groupTabs.add(tabs.get(index));
                }
                entries.add(
                        ReviewEntry.forGroup(
                                match.syncId,
                                savedGroup.title,
                                savedGroup.color,
                                match.alreadyOpen,
                                groupTabs));
                // Already-open groups stay visible in the list but do not count as restorable tabs.
                if (!match.alreadyOpen) {
                    restorableTabCount += groupTabs.size();
                }
            } else if (!isTabGrouped[i]) {
                entries.add(ReviewEntry.forTab(tabs.get(i)));
                restorableTabCount++;
            }
        }
        return new BuildResult(entries, restorableTabCount);
    }

    /** Loads synced tab groups for {@code profile}, or empty if disabled or uninitialized. */
    private static List<SavedTabGroup> getSavedGroupsForMatching(Profile profile) {
        if (!ChromeFeatureList.sRestoreTabGroupsOnFre.isEnabled()) return Collections.emptyList();
        if (!TabGroupSyncFeatures.isTabGroupSyncEnabled(profile)) return Collections.emptyList();

        TabGroupSyncService service = TabGroupSyncServiceFactory.getForProfile(profile);
        if (service == null || !service.isInitialized()) return Collections.emptyList();

        String[] groupIds = service.getAllGroupIds();
        List<SavedTabGroup> groups = new ArrayList<>(groupIds.length);
        for (String groupId : groupIds) {
            SavedTabGroup group = service.getGroup(groupId);
            if (group != null) {
                groups.add(group);
            }
        }
        return groups;
    }
}
