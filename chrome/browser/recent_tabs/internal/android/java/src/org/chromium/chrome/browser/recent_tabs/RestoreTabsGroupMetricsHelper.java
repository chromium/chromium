// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.recent_tabs;

import android.text.TextUtils;

import androidx.annotation.IntDef;

import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSession;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSessionTab;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSessionWindow;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.url.GURL;

import java.util.HashSet;
import java.util.Set;

/** Records UMA histograms for tab group restoration and post-restore duplicates in Restore Tabs. */
@NullMarked
public final class RestoreTabsGroupMetricsHelper {
    // These values are persisted to logs. Entries should not be renumbered and
    // numeric values should never be reused.
    // LINT.IfChange(RestoreTabsOnFRETabGroupRestoreOutcome)
    @IntDef({
        RestoreTabsOnFRETabGroupRestoreOutcome.OPENED,
        RestoreTabsOnFRETabGroupRestoreOutcome.SKIPPED_ALREADY_OPEN,
        RestoreTabsOnFRETabGroupRestoreOutcome.FALLBACK_UNGROUPED,
        RestoreTabsOnFRETabGroupRestoreOutcome.NUM_ENTRIES
    })
    public @interface RestoreTabsOnFRETabGroupRestoreOutcome {
        int OPENED = 0;
        int SKIPPED_ALREADY_OPEN = 1;
        int FALLBACK_UNGROUPED = 2;

        // Be sure to also update enums.xml when updating these values.
        int NUM_ENTRIES = 3;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/android/enums.xml:RestoreTabsOnFRETabGroupRestoreOutcome)

    private RestoreTabsGroupMetricsHelper() {}

    /**
     * Records group restore counts, per-group outcomes (including already-open groups skipped on
     * the review list), and saved tab GUID coverage on accept.
     */
    public static void recordTabGroupRestorationMetrics(
            ForeignSession selectedDevice,
            @Nullable TabGroupSyncService initializedService,
            RestoreTabsGroupRestorer.Result result,
            int alreadyOpenListGroupCount) {
        RecordHistogram.recordCount100Histogram(
                "Android.RestoreTabsOnFRE.TabGroupsRestoredCount", result.openedGroupCount);
        for (int i = 0; i < result.openedGroupCount; i++) {
            recordTabGroupRestoreOutcome(RestoreTabsOnFRETabGroupRestoreOutcome.OPENED);
        }
        int totalSkippedAlreadyOpen =
                alreadyOpenListGroupCount + result.skippedAlreadyOpenGroupCount;
        for (int i = 0; i < totalSkippedAlreadyOpen; i++) {
            recordTabGroupRestoreOutcome(
                    RestoreTabsOnFRETabGroupRestoreOutcome.SKIPPED_ALREADY_OPEN);
        }
        for (int i = 0; i < result.fallbackGroupCount; i++) {
            recordTabGroupRestoreOutcome(RestoreTabsOnFRETabGroupRestoreOutcome.FALLBACK_UNGROUPED);
        }
        if (initializedService != null) {
            int matchedPercent =
                    computeSavedTabGuidMatchedPercent(selectedDevice, initializedService);
            if (matchedPercent >= 0) {
                RecordHistogram.recordPercentageHistogram(
                        "Android.RestoreTabsOnFRE.SavedTabGuidMatchedTabsPercentage",
                        matchedPercent);
            }
        }
    }

    /** Records excess duplicate HTTP(S) tab URLs in {@code tabModel} right after restore. */
    public static void recordDuplicateTabsAfterRestore(TabModel tabModel) {
        Set<GURL> seenUrls = new HashSet<>();
        int duplicates = 0;
        for (int i = 0; i < tabModel.getCount(); i++) {
            Tab tab = tabModel.getTabAt(i);
            if (tab == null) continue;
            GURL url = tab.getUrl();
            if (!UrlUtilities.isHttpOrHttps(url)) continue;
            if (!seenUrls.add(url)) {
                duplicates++;
            }
        }
        RecordHistogram.recordCount100Histogram(
                "Android.RestoreTabsOnFRE.DuplicateTabsAfterRestoreCount", duplicates);
    }

    /**
     * Returns the percentage (0-100) of unpinned tabs in {@code session} whose saved tab GUID
     * matches an eligible synced tab group, or -1 if no eligible synced groups or unpinned tabs
     * exist.
     */
    static int computeSavedTabGuidMatchedPercent(
            ForeignSession session, TabGroupSyncService service) {
        int unpinnedTabs = 0;
        for (ForeignSessionWindow window : session.windows) {
            for (ForeignSessionTab tab : window.tabs) {
                if (!tab.pinned) {
                    unpinnedTabs++;
                }
            }
        }
        if (unpinnedTabs == 0) return -1;

        String[] groupIds = service.getAllGroupIds();
        if (groupIds.length == 0) return -1;

        Set<String> savedTabGuids = new HashSet<>();
        for (String groupId : groupIds) {
            SavedTabGroup group = service.getGroup(groupId);
            if (group == null
                    || group.archivalTimeMs != null
                    || !TextUtils.isEmpty(group.collaborationId)) {
                continue;
            }
            for (SavedTabGroupTab savedTab : group.savedTabs) {
                if (!TextUtils.isEmpty(savedTab.syncId)) {
                    savedTabGuids.add(savedTab.syncId);
                }
            }
        }
        if (savedTabGuids.isEmpty()) return -1;

        int guidMatched = 0;
        for (ForeignSessionWindow window : session.windows) {
            for (ForeignSessionTab tab : window.tabs) {
                if (!tab.pinned && savedTabGuids.contains(tab.savedTabGuid)) {
                    guidMatched++;
                }
            }
        }
        return Math.round(100f * guidMatched / unpinnedTabs);
    }

    private static void recordTabGroupRestoreOutcome(
            @RestoreTabsOnFRETabGroupRestoreOutcome int outcome) {
        RecordHistogram.recordEnumeratedHistogram(
                "Android.RestoreTabsOnFRE.TabGroupRestoreOutcome",
                outcome,
                RestoreTabsOnFRETabGroupRestoreOutcome.NUM_ENTRIES);
    }
}
