// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.recent_tabs;

import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.Token;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSession;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSessionTab;
import org.chromium.chrome.browser.recent_tabs.ForeignSessionHelper.ForeignSessionWindow;
import org.chromium.chrome.browser.recent_tabs.RestoreTabsGroupListBuilder.BuildResult;
import org.chromium.chrome.browser.recent_tabs.RestoreTabsGroupListBuilder.ReviewEntry;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeaturesJni;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.components.sync_device_info.FormFactor;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.url.JUnitTestGURLs;

import java.util.List;

/** Unit tests for {@link RestoreTabsGroupListBuilder}. */
@RunWith(BaseRobolectricTestRunner.class)
public class RestoreTabsGroupListBuilderUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Profile mProfile;
    @Mock private TabGroupSyncFeatures.Natives mTabGroupSyncFeaturesJni;
    @Mock private TabGroupSyncService mTabGroupSyncService;

    @Before
    public void setUp() {
        TabGroupSyncFeaturesJni.setInstanceForTesting(mTabGroupSyncFeaturesJni);
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
    }

    @After
    public void tearDown() {
        TabGroupSyncServiceFactory.setForTesting(null);
    }

    private static SavedTabGroup createSavedGroup(
            String syncId,
            String title,
            @TabGroupColorId int color,
            boolean alreadyOpen,
            String... tabGuids) {
        SavedTabGroup group = new SavedTabGroup();
        group.syncId = syncId;
        group.title = title;
        group.color = color;
        if (alreadyOpen) {
            group.localId = new LocalTabGroupId(TabGroupId.fromRawToken(new Token(1L, 2L)));
        }
        for (String guid : tabGuids) {
            SavedTabGroupTab savedTab = new SavedTabGroupTab();
            savedTab.syncId = guid;
            group.savedTabs.add(savedTab);
        }
        return group;
    }

    @Test
    @DisableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testBuild_flagDisabled_returnsFlatTabs() {
        List<ForeignSessionTab> tabs =
                List.of(
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_1, "Tab 1", 1L, 1L, 0, false, "t1"));

        BuildResult result = RestoreTabsGroupListBuilder.build(mProfile, tabs);

        Assert.assertEquals(1, result.entries.size());
        Assert.assertFalse(result.entries.get(0).isGroup());
        Assert.assertEquals(1, result.restorableTabCount);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testBuild_serviceNotInitialized_returnsFlatTabs() {
        when(mTabGroupSyncFeaturesJni.isTabGroupSyncEnabled(mProfile)).thenReturn(true);
        when(mTabGroupSyncService.isInitialized()).thenReturn(false);
        List<ForeignSessionTab> tabs =
                List.of(
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_1, "Tab 1", 1L, 1L, 0, false, "t1"));

        BuildResult result = RestoreTabsGroupListBuilder.build(mProfile, tabs);

        Assert.assertEquals(1, result.entries.size());
        Assert.assertFalse(result.entries.get(0).isGroup());
        Assert.assertEquals(1, result.restorableTabCount);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testBuild_noMatchableTabs_skipsServiceLookup() {
        List<ForeignSessionTab> tabs =
                List.of(
                        new ForeignSessionTab(JUnitTestGURLs.URL_1, "Loose", 1L, 1L, 0),
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_2,
                                "Pinned",
                                2L,
                                2L,
                                1,
                                /* pinned= */ true,
                                "t1"));

        BuildResult result = RestoreTabsGroupListBuilder.build(mProfile, tabs);

        Assert.assertEquals(2, result.entries.size());
        Assert.assertFalse(result.entries.get(0).isGroup());
        Assert.assertFalse(result.entries.get(1).isGroup());
        Assert.assertEquals(2, result.restorableTabCount);
        verifyNoInteractions(mTabGroupSyncService);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testBuild_noMatchedGroups_returnsFlatTabs() {
        when(mTabGroupSyncFeaturesJni.isTabGroupSyncEnabled(mProfile)).thenReturn(true);
        when(mTabGroupSyncService.isInitialized()).thenReturn(true);
        SavedTabGroup group = createSavedGroup("g1", "Other", TabGroupColorId.BLUE, false, "other");
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {"g1"});
        when(mTabGroupSyncService.getGroup("g1")).thenReturn(group);
        List<ForeignSessionTab> tabs =
                List.of(
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_1, "Unmatched", 1L, 1L, 0, false, "unmatched"));

        BuildResult result = RestoreTabsGroupListBuilder.build(mProfile, tabs);

        Assert.assertEquals(1, result.entries.size());
        Assert.assertFalse(result.entries.get(0).isGroup());
        Assert.assertEquals(1, result.restorableTabCount);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testBuild_interleavesGroupsAlreadyOpenAndLooseTabsInSessionOrder() {
        when(mTabGroupSyncFeaturesJni.isTabGroupSyncEnabled(mProfile)).thenReturn(true);
        when(mTabGroupSyncService.isInitialized()).thenReturn(true);
        SavedTabGroup shopping =
                createSavedGroup("g1", "Shopping", TabGroupColorId.BLUE, false, "t1", "t2");
        SavedTabGroup work = createSavedGroup("g2", "Work", TabGroupColorId.RED, true, "t3", "t4");
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {"g1", "g2"});
        when(mTabGroupSyncService.getGroup("g1")).thenReturn(shopping);
        when(mTabGroupSyncService.getGroup("g2")).thenReturn(work);

        List<ForeignSessionTab> tabs =
                List.of(
                        new ForeignSessionTab(JUnitTestGURLs.URL_1, "Loose 1", 1L, 1L, 0),
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_2, "Shop 1", 2L, 2L, 1, false, "t1"),
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_3, "Shop 2", 3L, 3L, 2, false, "t2"),
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_1, "Work 1", 4L, 4L, 3, false, "t3"),
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_2, "Work 2", 5L, 5L, 4, false, "t4"),
                        new ForeignSessionTab(JUnitTestGURLs.URL_3, "Loose 2", 6L, 6L, 5));

        BuildResult result = RestoreTabsGroupListBuilder.build(mProfile, tabs);

        Assert.assertEquals(4, result.entries.size());
        Assert.assertEquals(4, result.restorableTabCount);
        Assert.assertFalse(result.entries.get(0).isGroup());

        ReviewEntry group1 = result.entries.get(1);
        Assert.assertTrue(group1.isGroup());
        Assert.assertEquals("g1", group1.groupSyncId);
        Assert.assertEquals("Shopping", group1.title);
        Assert.assertEquals(TabGroupColorId.BLUE, group1.colorId);
        Assert.assertFalse(group1.alreadyOpen);
        Assert.assertEquals(2, group1.tabs.size());

        ReviewEntry group2 = result.entries.get(2);
        Assert.assertTrue(group2.isGroup());
        Assert.assertEquals("g2", group2.groupSyncId);
        Assert.assertTrue(group2.alreadyOpen);
        Assert.assertEquals(2, group2.tabs.size());

        Assert.assertFalse(result.entries.get(3).isGroup());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testBuild_allAlreadyOpenGroups_zeroRestorableTabs() {
        when(mTabGroupSyncFeaturesJni.isTabGroupSyncEnabled(mProfile)).thenReturn(true);
        when(mTabGroupSyncService.isInitialized()).thenReturn(true);
        SavedTabGroup work = createSavedGroup("g2", "Work", TabGroupColorId.RED, true, "t3", "t4");
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {"g2"});
        when(mTabGroupSyncService.getGroup("g2")).thenReturn(work);

        List<ForeignSessionTab> tabs =
                List.of(
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_1, "Work 1", 1L, 1L, 0, false, "t3"),
                        new ForeignSessionTab(
                                JUnitTestGURLs.URL_2, "Work 2", 2L, 2L, 1, false, "t4"));

        BuildResult result = RestoreTabsGroupListBuilder.build(mProfile, tabs);

        Assert.assertEquals(1, result.entries.size());
        Assert.assertTrue(result.entries.get(0).alreadyOpen);
        Assert.assertEquals(0, result.restorableTabCount);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testBuild_nonContiguousGroupTabs_anchorsAtFirstTabAndPreservesLooseTab() {
        when(mTabGroupSyncFeaturesJni.isTabGroupSyncEnabled(mProfile)).thenReturn(true);
        when(mTabGroupSyncService.isInitialized()).thenReturn(true);
        SavedTabGroup shopping =
                createSavedGroup("g1", "Shopping", TabGroupColorId.BLUE, false, "t1", "t2");
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {"g1"});
        when(mTabGroupSyncService.getGroup("g1")).thenReturn(shopping);

        ForeignSessionTab shop1 =
                new ForeignSessionTab(JUnitTestGURLs.URL_1, "Shop 1", 1L, 1L, 0, false, "t1");
        ForeignSessionTab loose = new ForeignSessionTab(JUnitTestGURLs.URL_2, "Loose", 2L, 2L, 1);
        ForeignSessionTab shop2 =
                new ForeignSessionTab(JUnitTestGURLs.URL_3, "Shop 2", 3L, 3L, 2, false, "t2");

        BuildResult result =
                RestoreTabsGroupListBuilder.build(mProfile, List.of(shop1, loose, shop2));

        Assert.assertEquals(2, result.entries.size());
        Assert.assertEquals(3, result.restorableTabCount);
        ReviewEntry groupEntry = result.entries.get(0);
        Assert.assertTrue(groupEntry.isGroup());
        Assert.assertEquals("g1", groupEntry.groupSyncId);
        Assert.assertEquals(List.of(shop1, shop2), groupEntry.tabs);
        ReviewEntry looseEntry = result.entries.get(1);
        Assert.assertFalse(looseEntry.isGroup());
        Assert.assertEquals(List.of(loose), looseEntry.tabs);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.RESTORE_TAB_GROUPS_ON_FRE)
    public void testGetSavedGroupsForMatching_reusesSingleLookupAcrossSessions() {
        when(mTabGroupSyncFeaturesJni.isTabGroupSyncEnabled(mProfile)).thenReturn(true);
        when(mTabGroupSyncService.isInitialized()).thenReturn(true);
        SavedTabGroup work = createSavedGroup("g1", "Work", TabGroupColorId.RED, true, "t1");
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {"g1"});
        when(mTabGroupSyncService.getGroup("g1")).thenReturn(work);

        ForeignSessionTab groupedTab =
                new ForeignSessionTab(JUnitTestGURLs.URL_1, "Work 1", 1L, 1L, 0, false, "t1");
        ForeignSessionTab looseTab =
                new ForeignSessionTab(JUnitTestGURLs.URL_2, "Loose", 2L, 2L, 1);
        ForeignSession s1 =
                new ForeignSession(
                        "s1",
                        "Phone",
                        10L,
                        List.of(new ForeignSessionWindow(10L, 1, List.of(groupedTab))),
                        FormFactor.PHONE);
        ForeignSession s2 =
                new ForeignSession(
                        "s2",
                        "Tablet",
                        5L,
                        List.of(new ForeignSessionWindow(5L, 2, List.of(looseTab))),
                        FormFactor.TABLET);

        List<SavedTabGroup> savedGroups =
                RestoreTabsGroupListBuilder.getSavedGroupsForMatching(mProfile, List.of(s1, s2));

        Assert.assertEquals(
                0, RestoreTabsGroupListBuilder.buildForSession(s1, savedGroups).restorableTabCount);
        Assert.assertEquals(
                1, RestoreTabsGroupListBuilder.buildForSession(s2, savedGroups).restorableTabCount);
        verify(mTabGroupSyncService, times(1)).getAllGroupIds();
    }
}
