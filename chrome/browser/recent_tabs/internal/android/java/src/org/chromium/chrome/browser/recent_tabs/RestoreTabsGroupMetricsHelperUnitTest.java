// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.recent_tabs;

import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import org.junit.Assert;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSession;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSessionTab;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSessionWindow;
import org.chromium.chrome.browser.recent_tabs.RestoreTabsGroupMetricsHelper.RestoreTabsOnFRETabGroupRestoreOutcome;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.components.sync_device_info.FormFactor;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.url.JUnitTestGURLs;

import java.util.List;

/** Unit tests for {@link RestoreTabsGroupMetricsHelper}. */
@RunWith(BaseRobolectricTestRunner.class)
public class RestoreTabsGroupMetricsHelperUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private TabModel mTabModel;
    @Mock private Tab mTab1;
    @Mock private Tab mTab2;
    @Mock private Tab mTab3;
    @Mock private Tab mTab4;

    @Test
    public void testRecordTabGroupRestorationMetrics_recordsCountsOutcomesAndMatchedPercent() {
        SavedTabGroup group = createSavedGroup("g1", "t1");
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {"g1"});
        when(mTabGroupSyncService.getGroup("g1")).thenReturn(group);
        ForeignSession session =
                createSession(
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_1, "Shop 1", 1L, 1L, 0, false, "t1"));
        RestoreTabsGroupRestorer.Result result = new RestoreTabsGroupRestorer.Result(2, 1, 1, 3);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Android.RestoreTabsOnFRE.TabGroupsRestoredCount", 2)
                        .expectIntRecords(
                                "Android.RestoreTabsOnFRE.TabGroupRestoreOutcome",
                                RestoreTabsOnFRETabGroupRestoreOutcome.OPENED,
                                RestoreTabsOnFRETabGroupRestoreOutcome.OPENED,
                                RestoreTabsOnFRETabGroupRestoreOutcome.SKIPPED_ALREADY_OPEN,
                                RestoreTabsOnFRETabGroupRestoreOutcome.SKIPPED_ALREADY_OPEN,
                                RestoreTabsOnFRETabGroupRestoreOutcome.FALLBACK_UNGROUPED)
                        .expectIntRecord(
                                "Android.RestoreTabsOnFRE.SavedTabGuidMatchedTabsPercentage", 100)
                        .build();

        RestoreTabsGroupMetricsHelper.recordTabGroupRestorationMetrics(
                session, mTabGroupSyncService, result, /* alreadyOpenListGroupCount= */ 1);

        watcher.assertExpected();
    }

    @Test
    public void testRecordDuplicateTabsAfterRestore_countsHttpDuplicatesAndSkipsNtp() {
        when(mTabModel.getCount()).thenReturn(4);
        when(mTabModel.getTabAt(0)).thenReturn(mTab1);
        when(mTabModel.getTabAt(1)).thenReturn(mTab2);
        when(mTabModel.getTabAt(2)).thenReturn(mTab3);
        when(mTabModel.getTabAt(3)).thenReturn(mTab4);
        when(mTab1.getUrl()).thenReturn(JUnitTestGURLs.URL_1);
        when(mTab2.getUrl()).thenReturn(JUnitTestGURLs.URL_1);
        when(mTab3.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);
        when(mTab4.getUrl()).thenReturn(JUnitTestGURLs.NTP_URL);

        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.RestoreTabsOnFRE.DuplicateTabsAfterRestoreCount", 1);

        RestoreTabsGroupMetricsHelper.recordDuplicateTabsAfterRestore(mTabModel);

        watcher.assertExpected();
    }

    @Test
    public void testComputeSavedTabGuidMatchedPercent_countsExactGuidMatchesOverUnpinnedTabs() {
        SavedTabGroup group = createSavedGroup("g1", "t1");
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {"g1"});
        when(mTabGroupSyncService.getGroup("g1")).thenReturn(group);

        ForeignSession session =
                createSession(
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_1, "Matched", 1L, 1L, 0, false, "t1"),
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_2, "Stale", 2L, 2L, 1, false, "stale"),
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_1, "Pinned", 3L, 3L, 2, true, "t1"));

        Assert.assertEquals(
                50,
                RestoreTabsGroupMetricsHelper.computeSavedTabGuidMatchedPercent(
                        session, mTabGroupSyncService));
    }

    @Test
    public void testComputeSavedTabGuidMatchedPercent_zeroAndNoEligibleGroups() {
        SavedTabGroup group = createSavedGroup("g1", "t1");
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {"g1"});
        when(mTabGroupSyncService.getGroup("g1")).thenReturn(group);

        ForeignSession untaggedSession =
                createSession(new ForeignSessionTab(JUnitTestGURLs.URL_1, "Untagged", 1L, 1L, 0));
        Assert.assertEquals(
                0,
                RestoreTabsGroupMetricsHelper.computeSavedTabGuidMatchedPercent(
                        untaggedSession, mTabGroupSyncService));

        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[0]);
        Assert.assertEquals(
                -1,
                RestoreTabsGroupMetricsHelper.computeSavedTabGuidMatchedPercent(
                        untaggedSession, mTabGroupSyncService));
    }

    @Test
    public void testComputeSavedTabGuidMatchedPercent_filtersIneligibleGroups() {
        SavedTabGroup archived = createSavedGroup("archived", "t2");
        archived.archivalTimeMs = 1L;
        SavedTabGroup shared = createSavedGroup("shared", "t3");
        shared.collaborationId = "collab";
        SavedTabGroup emptyTabs = new SavedTabGroup();
        emptyTabs.syncId = "emptyTabs";
        when(mTabGroupSyncService.getAllGroupIds())
                .thenReturn(new String[] {"null", "archived", "shared", "emptyTabs"});
        when(mTabGroupSyncService.getGroup("null")).thenReturn(null);
        when(mTabGroupSyncService.getGroup("archived")).thenReturn(archived);
        when(mTabGroupSyncService.getGroup("shared")).thenReturn(shared);
        when(mTabGroupSyncService.getGroup("emptyTabs")).thenReturn(emptyTabs);

        ForeignSession session =
                createSession(
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_2, "Tab 2", 2L, 2L, 1, false, "t2"),
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_3, "Tab 3", 3L, 3L, 2, false, "t3"));

        Assert.assertEquals(
                -1,
                RestoreTabsGroupMetricsHelper.computeSavedTabGuidMatchedPercent(
                        session, mTabGroupSyncService));
    }

    @Test
    public void testComputeSavedTabGuidMatchedPercent_allPinnedSessionReturnsMinusOne() {
        ForeignSession pinnedOnly =
                createSession(
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_1, "Pinned", 1L, 1L, 0, true, "t1"));

        Assert.assertEquals(
                -1,
                RestoreTabsGroupMetricsHelper.computeSavedTabGuidMatchedPercent(
                        pinnedOnly, mTabGroupSyncService));
        verifyNoInteractions(mTabGroupSyncService);
    }

    @Test
    public void testRecordTabGroupRestorationMetrics_nullServiceOmitsMatchedPercent() {
        ForeignSession session =
                createSession(
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_1, "Shop 1", 1L, 1L, 0, false, "t1"));
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Android.RestoreTabsOnFRE.TabGroupsRestoredCount", 0)
                        .expectNoRecords("Android.RestoreTabsOnFRE.TabGroupRestoreOutcome")
                        .expectNoRecords(
                                "Android.RestoreTabsOnFRE.SavedTabGuidMatchedTabsPercentage")
                        .build();

        RestoreTabsGroupMetricsHelper.recordTabGroupRestorationMetrics(
                session,
                /* initializedService= */ null,
                new RestoreTabsGroupRestorer.Result(0, 0, 0, 1),
                /* alreadyOpenListGroupCount= */ 0);

        watcher.assertExpected();
    }

    @Test
    public void testRecordTabGroupRestorationMetrics_noEligibleGroupsOmitsMatchedPercent() {
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[0]);
        ForeignSession session =
                createSession(
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_1, "Shop 1", 1L, 1L, 0, false, "t1"));
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Android.RestoreTabsOnFRE.TabGroupsRestoredCount", 0)
                        .expectNoRecords("Android.RestoreTabsOnFRE.TabGroupRestoreOutcome")
                        .expectNoRecords(
                                "Android.RestoreTabsOnFRE.SavedTabGuidMatchedTabsPercentage")
                        .build();

        RestoreTabsGroupMetricsHelper.recordTabGroupRestorationMetrics(
                session,
                mTabGroupSyncService,
                new RestoreTabsGroupRestorer.Result(0, 0, 0, 1),
                /* alreadyOpenListGroupCount= */ 0);

        watcher.assertExpected();
    }

    private static SavedTabGroup createSavedGroup(String syncId, String tabGuid) {
        SavedTabGroup group = new SavedTabGroup();
        group.syncId = syncId;
        group.title = "Shopping";
        group.color = TabGroupColorId.BLUE;
        SavedTabGroupTab savedTab = new SavedTabGroupTab();
        savedTab.syncId = tabGuid;
        group.savedTabs.add(savedTab);
        return group;
    }

    private static ForeignSession createSession(ForeignSessionTab... tabs) {
        return new ForeignSession(
                "tag",
                "Pixel",
                32L,
                List.of(new ForeignSessionWindow(31L, 1, List.of(tabs))),
                FormFactor.PHONE);
    }
}
