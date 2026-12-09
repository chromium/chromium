// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab.tab_restore;

import static com.google.common.truth.Truth.assertThat;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import static org.chromium.base.ThreadUtils.runOnUiThreadBlocking;

import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.Token;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.app.tabmodel.ArchivedTabModelOrchestrator;
import org.chromium.chrome.browser.app.tabmodel.ArchivedTabModelOrchestrator.LeaseReason;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedBulkEvent;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedEntry;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedGroup;
import org.chromium.chrome.browser.recent_tabs.RecentlyClosedTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabRestoreEntryId;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.TabStateExtractor;
import org.chromium.chrome.browser.tab.TabTestUtils;
import org.chromium.chrome.browser.tab.WebContentsState;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.ChromeTabUtils;
import org.chromium.chrome.test.util.TabRestoreServiceUtils;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;

import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.function.Supplier;

/**
 * End to end tests for {@link HistoricalTabSaverImpl} and its interactions with TabRestoreService.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add(ChromeSwitches.DISABLE_STARTUP_PROMOS)
@Batch(Batch.PER_CLASS)
public class HistoricalTabSaverImplTest {
    private static final String TEST_PAGE_1 = "/chrome/test/data/android/about.html";
    private static final String TEST_PAGE_2 = "/chrome/test/data/android/simple.html";
    private static final String TEST_PAGE_3 = "/chrome/test/data/android/google.html";
    private static final String TEST_PAGE_4 = "/chrome/test/data/android/theme_color_test.html";

    private static final String SAVE_DURATION_TAB = "Tabs.HistoricalTabSaver.SaveDuration.Tab";
    private static final String SAVE_DURATION_GROUP = "Tabs.HistoricalTabSaver.SaveDuration.Group";
    private static final String SAVE_DURATION_BULK = "Tabs.HistoricalTabSaver.SaveDuration.Bulk";

    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    private ChromeTabbedActivity mActivity;
    private TabModelSelector mTabModelSelector;
    private TabModel mTabModel;
    private Tab mTab;
    private HistoricalTabSaverImpl mHistoricalTabSaver;
    private WebPageStation mInitialPage;

    @Before
    public void setUp() {
        mInitialPage = mActivityTestRule.startOnBlankPage();
        mActivity = mInitialPage.getActivity();
        mTabModelSelector = mInitialPage.getTabModelSelector();
        mTabModel = mInitialPage.getTabModel();
        TabRestoreServiceUtils.clearEntries(mTabModelSelector);
        mTab = mInitialPage.loadedTabElement.value();
        mHistoricalTabSaver = new HistoricalTabSaverImpl(mTabModel);
    }

    @After
    public void tearDown() {
        TabRestoreServiceUtils.clearEntries(mTabModelSelector);
        mHistoricalTabSaver.destroy();
    }

    /**
     * Tests saving a single unfrozen tab. Needs native to test saving a single tab to
     * TabRestoreService.
     */
    @Test
    @MediumTest
    public void testCreateHistoricalTab_NotFrozen_HistoricalTabCreated() {
        mActivityTestRule.loadUrl(getUrl(TEST_PAGE_1));
        HistogramWatcher watcher = expectOnlySaveDuration(SAVE_DURATION_TAB);
        @TabRestoreEntryId int id = TabRestoreServiceUtils.createTabEntry(mTabModel, mTab);
        watcher.assertExpected();

        ArrayList<HistoricalEntry> expectedEntries = new ArrayList<>();
        expectedEntries.add(new HistoricalEntry(mTab));
        assertEntriesAre(Collections.singletonList(expectedEntries));
        RecentlyClosedTab entry =
                (RecentlyClosedTab) TabRestoreServiceUtils.getEntries(mTabModelSelector).get(0);
        assertEquals(entry.getSessionId(), id);
    }

    /**
     * Tests saving a single frozen tab. Needs native to test recovery of a frozen tab when saving
     * to TabRestoreService in native.
     */
    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.LOAD_ALL_TABS_AT_STARTUP)
    public void testCreateHistoricalTab_Frozen_HistoricalTabCreated() {
        final Tab tab =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_1), /* incognito= */ false);
        final Tab frozenTab = freezeTab(tab);
        // Clear the entry created by freezing the tab.
        TabRestoreServiceUtils.clearEntries(mTabModelSelector);

        TabRestoreServiceUtils.createTabEntry(mTabModel, frozenTab);

        ArrayList<HistoricalEntry> expectedEntries = new ArrayList<>();
        expectedEntries.add(new HistoricalEntry(frozenTab));
        assertEntriesAre(Collections.singletonList(expectedEntries));
    }

    /**
     * Tests saving a single frozen tab that cannot be restored. Needs native to test handling of a
     * frozen tab that cannot be restored.
     */
    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.LOAD_ALL_TABS_AT_STARTUP)
    public void testCreateHistoricalTab_Frozen_CannotRestore() {
        final Tab tab =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_1), /* incognito= */ false);
        final Tab frozenTab = freezeTab(tab);

        runOnUiThreadBlocking(() -> TabTestUtils.setWebContentsState(frozenTab, null));
        // Clear the entry created by freezing the tab.
        TabRestoreServiceUtils.clearEntries(mTabModelSelector);

        int id = TabRestoreServiceUtils.createTabEntry(mTabModel, frozenTab);

        List<List<HistoricalEntry>> empty = new ArrayList<>();
        assertEntriesAre(empty);
        assertEquals(HistoricalTabSaver.INVALID_TAB_RESTORE_ENTRY_ID, id);
    }

    /**
     * Tests that a save which reaches native but stores nothing still records its duration. The
     * frozen tab's state is non-null (so Java does not filter it) but invalid, so native falls back
     * to an empty WebContents with no navigations and TabRestoreService adds no entry.
     */
    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.LOAD_ALL_TABS_AT_STARTUP)
    public void testCreateHistoricalTab_NothingStored_RecordsSaveDuration() {
        final Tab tab =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_1), /* incognito= */ false);
        final Tab frozenTab = freezeTab(tab);

        runOnUiThreadBlocking(
                () ->
                        TabTestUtils.setWebContentsState(
                                frozenTab,
                                new WebContentsState(
                                        ByteBuffer.allocateDirect(0),
                                        WebContentsState.INVALID_BUFFER_VERSION)));
        // Clear the entry created by freezing the tab.
        TabRestoreServiceUtils.clearEntries(mTabModelSelector);

        HistogramWatcher watcher = expectOnlySaveDuration(SAVE_DURATION_TAB);
        int id = TabRestoreServiceUtils.createTabEntry(mTabModel, frozenTab);
        watcher.assertExpected();

        List<List<HistoricalEntry>> empty = new ArrayList<>();
        assertEntriesAre(empty);
        assertEquals(HistoricalTabSaver.INVALID_TAB_RESTORE_ENTRY_ID, id);
    }

    /** Tests saving a single group. Needs native to test saving a group to TabRestoreService. */
    @Test
    @MediumTest
    public void testCreateHistoricalGroup() {
        final Tab tab0 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_1), /* incognito= */ false);
        final Tab tab1 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_2), /* incognito= */ false);

        HistoricalEntry group =
                new HistoricalEntry(
                        TabGroupId.fromRawToken(new Token(1L, 2L)),
                        "Foo",
                        TabGroupColorId.GREY,
                        Arrays.asList(new Tab[] {tab0, tab1}),
                        /* savedTabGroupSyncId= */ null);
        HistogramWatcher watcher = expectOnlySaveDuration(SAVE_DURATION_GROUP);
        @TabRestoreEntryId int id = TabRestoreServiceUtils.createTabOrGroupEntry(mTabModel, group);
        watcher.assertExpected();

        ArrayList<HistoricalEntry> expectedEntries = new ArrayList<>();
        expectedEntries.add(group);
        assertEntriesAre(Collections.singletonList(expectedEntries));
        RecentlyClosedGroup entry =
                (RecentlyClosedGroup) TabRestoreServiceUtils.getEntries(mTabModelSelector).get(0);
        assertEquals(entry.getSessionId(), id);
    }

    /**
     * Tests saving a single frozen group. Needs native to test recovery of a frozen group when
     * saving to TabRestoreService in native.
     */
    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.LOAD_ALL_TABS_AT_STARTUP)
    public void testCreateHistoricalGroup_Frozen_HistoricalGroupCreated() {
        final Tab tab0 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_1), /* incognito= */ false);
        final Tab tab1 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_2), /* incognito= */ false);

        selectFirstTab();
        final Tab frozenTab0 = freezeTab(tab0);
        final Tab frozenTab1 = freezeTab(tab1);

        // Clear the entry created by freezing the tab.
        TabRestoreServiceUtils.clearEntries(mTabModelSelector);

        HistoricalEntry group =
                new HistoricalEntry(
                        TabGroupId.fromRawToken(new Token(3L, 4L)),
                        "Foo",
                        TabGroupColorId.GREY,
                        Arrays.asList(new Tab[] {frozenTab0, frozenTab1}),
                        /* savedTabGroupSyncId= */ null);
        TabRestoreServiceUtils.createTabOrGroupEntry(mTabModel, group);

        ArrayList<HistoricalEntry> expectedEntries = new ArrayList<>();
        expectedEntries.add(group);
        assertEntriesAre(Collections.singletonList(expectedEntries));
    }

    /**
     * Tests saving a single frozen group that cannot be restored. Needs native to test handling of
     * a frozen group that cannot be restored.
     */
    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.LOAD_ALL_TABS_AT_STARTUP)
    public void testCreateHistoricalGroup_Frozen_CannotRestore() {
        final Tab tab0 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_1), /* incognito= */ false);
        final Tab tab1 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_2), /* incognito= */ false);

        selectFirstTab();
        final Tab frozenTab0 = freezeTab(tab0);
        final Tab frozenTab1 = freezeTab(tab1);

        runOnUiThreadBlocking(() -> TabTestUtils.setWebContentsState(frozenTab0, null));
        runOnUiThreadBlocking(() -> TabTestUtils.setWebContentsState(frozenTab1, null));
        // Clear the entry created by freezing the tab.
        TabRestoreServiceUtils.clearEntries(mTabModelSelector);

        HistoricalEntry group =
                new HistoricalEntry(
                        TabGroupId.fromRawToken(new Token(3L, 7L)),
                        "Foo",
                        TabGroupColorId.GREY,
                        Arrays.asList(new Tab[] {frozenTab0, frozenTab1}),
                        /* savedTabGroupSyncId= */ null);
        @TabRestoreEntryId int id = TabRestoreServiceUtils.createTabOrGroupEntry(mTabModel, group);

        List<List<HistoricalEntry>> empty = new ArrayList<>();
        assertEntriesAre(empty);
        assertEquals(HistoricalTabSaver.INVALID_TAB_RESTORE_ENTRY_ID, id);
    }

    /**
     * Tests saving a single group with no title (default title == null). Needs native to test empty
     * title handling across the JNI boundary.
     */
    @Test
    @MediumTest
    public void testCreateHistoricalGroup_EmptyTitle() {
        final Tab tab0 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_1), /* incognito= */ false);
        final Tab tab1 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_2), /* incognito= */ false);

        HistoricalEntry group =
                new HistoricalEntry(
                        TabGroupId.fromRawToken(new Token(3784L, 5498L)),
                        null,
                        TabGroupColorId.GREY,
                        Arrays.asList(new Tab[] {tab0, tab1}),
                        /* savedTabGroupSyncId= */ null);
        @TabRestoreEntryId int id = TabRestoreServiceUtils.createTabOrGroupEntry(mTabModel, group);

        ArrayList<HistoricalEntry> expectedEntries = new ArrayList<>();
        expectedEntries.add(group);
        assertEntriesAre(Collections.singletonList(expectedEntries));
    }

    /**
     * Tests saving multiple tabs and groups in a window. Requires native to test adding a Window to
     * TabRestoreService.
     */
    @Test
    @MediumTest
    public void testCreateHistoricalBulk_Mixed() {
        final Tab tab0 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_1), /* incognito= */ false);
        final Tab tab1 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_2), /* incognito= */ false);
        final Tab tab2 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_3), /* incognito= */ false);
        final Tab tab3 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_4), /* incognito= */ false);

        ArrayList<HistoricalEntry> expectedEntries = new ArrayList<>();
        expectedEntries.add(new HistoricalEntry(tab0));
        expectedEntries.add(
                new HistoricalEntry(
                        TabGroupId.fromRawToken(new Token(9L, 38490L)),
                        "baz",
                        TabGroupColorId.GREY,
                        Arrays.asList(new Tab[] {tab1, tab2}),
                        /* savedTabGroupSyncId= */ null));
        expectedEntries.add(new HistoricalEntry(tab3));
        HistogramWatcher watcher = expectOnlySaveDuration(SAVE_DURATION_BULK);
        @TabRestoreEntryId
        int id = TabRestoreServiceUtils.createWindowEntry(mTabModel, expectedEntries);
        watcher.assertExpected();

        assertEntriesAre(Collections.singletonList(expectedEntries));
        RecentlyClosedBulkEvent entry =
                (RecentlyClosedBulkEvent)
                        TabRestoreServiceUtils.getEntries(mTabModelSelector).get(0);
        assertEquals(entry.getSessionId(), id);
    }

    /**
     * Tests saving a frozen bulk. Needs native to test recovery of a frozen bulk when saving to
     * TabRestoreService in native.
     */
    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.LOAD_ALL_TABS_AT_STARTUP)
    public void testCreateHistoricalBulk_Frozen_HistoricalBulkCreated() {
        final Tab tab0 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_1), /* incognito= */ false);
        final Tab tab1 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_2), /* incognito= */ false);

        selectFirstTab();
        final Tab frozenTab0 = freezeTab(tab0);
        final Tab frozenTab1 = freezeTab(tab1);

        // Clear the entry created by freezing the tab.
        TabRestoreServiceUtils.clearEntries(mTabModelSelector);

        ArrayList<HistoricalEntry> expectedEntries = new ArrayList<>();
        expectedEntries.add(new HistoricalEntry(frozenTab0));
        expectedEntries.add(new HistoricalEntry(frozenTab1));
        TabRestoreServiceUtils.createWindowEntry(mTabModel, expectedEntries);

        assertEntriesAre(Collections.singletonList(expectedEntries));
    }

    /**
     * Tests saving a frozen bulk that cannot be restored. Needs native to test handling of a frozen
     * bulk that cannot be restored.
     */
    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.LOAD_ALL_TABS_AT_STARTUP)
    public void testCreateHistoricalBulk_Frozen_CannotRestore() {
        final Tab tab0 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_1), /* incognito= */ false);
        final Tab tab1 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_2), /* incognito= */ false);

        selectFirstTab();
        final Tab frozenTab0 = freezeTab(tab0);
        final Tab frozenTab1 = freezeTab(tab1);

        runOnUiThreadBlocking(() -> TabTestUtils.setWebContentsState(frozenTab0, null));
        runOnUiThreadBlocking(() -> TabTestUtils.setWebContentsState(frozenTab1, null));
        // Clear the entry created by freezing the tab.
        TabRestoreServiceUtils.clearEntries(mTabModelSelector);

        ArrayList<HistoricalEntry> expectedEntries = new ArrayList<>();
        expectedEntries.add(new HistoricalEntry(frozenTab0));
        expectedEntries.add(new HistoricalEntry(frozenTab1));
        @TabRestoreEntryId
        int id = TabRestoreServiceUtils.createWindowEntry(mTabModel, expectedEntries);

        List<List<HistoricalEntry>> empty = new ArrayList<>();
        assertEntriesAre(empty);
        assertEquals(HistoricalTabSaver.INVALID_TAB_RESTORE_ENTRY_ID, id);
    }

    /** Tests saving a mix of entries in sequence. Requires native as a full end-to-end test. */
    @Test
    @MediumTest
    public void testCreateAllTypes() {
        final Tab tab0 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_1), /* incognito= */ false);
        final Tab tab1 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_2), /* incognito= */ false);
        final Tab tab2 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_3), /* incognito= */ false);
        final Tab tab3 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_4), /* incognito= */ false);

        ArrayList<List<HistoricalEntry>> expectedEntries = new ArrayList<>();

        ArrayList<HistoricalEntry> window = new ArrayList<>();
        window.add(new HistoricalEntry(tab0));
        window.add(
                new HistoricalEntry(
                        TabGroupId.fromRawToken(new Token(78493L, 4389L)),
                        "baz",
                        TabGroupColorId.GREY,
                        Arrays.asList(new Tab[] {tab1, tab2}),
                        /* savedTabGroupSyncId= */ null));
        TabRestoreServiceUtils.createWindowEntry(mTabModel, window);
        expectedEntries.add(window);

        HistoricalEntry group =
                new HistoricalEntry(
                        TabGroupId.fromRawToken(new Token(43L, 389L)),
                        "group",
                        TabGroupColorId.BLUE,
                        Arrays.asList(new Tab[] {tab3, tab2}),
                        /* savedTabGroupSyncId= */ null);
        TabRestoreServiceUtils.createTabOrGroupEntry(mTabModel, group);
        expectedEntries.add(Arrays.asList(new HistoricalEntry[] {group}));

        HistoricalEntry tab = new HistoricalEntry(tab0);
        TabRestoreServiceUtils.createTabEntry(mTabModel, tab0);
        expectedEntries.add(Arrays.asList(new HistoricalEntry[] {tab}));

        assertEntriesAre(expectedEntries);
    }

    @Test
    @MediumTest
    public void testArchivedTabsAreExcluded() {
        final Tab newTab = mActivityTestRule.loadUrlInNewTab("about:blank", /* incognito= */ false);

        Profile profile =
                runOnUiThreadBlocking(
                        () ->
                                mActivityTestRule
                                        .getActivity()
                                        .getProfileProviderSupplier()
                                        .get()
                                        .getOriginalProfile());
        Destroyable lease =
                runOnUiThreadBlocking(
                        () ->
                                ArchivedTabModelOrchestrator.acquireLease(
                                        profile, LeaseReason.FOR_TESTING));
        assertThat(lease).isNotNull();
        try {
            ArchivedTabModelOrchestrator archivedTabModelOrchestrator =
                    runOnUiThreadBlocking(
                            () -> ArchivedTabModelOrchestrator.getForProfile(profile));
            CriteriaHelper.pollUiThread(archivedTabModelOrchestrator::isTabStateInitialized);

            Supplier<TabModel> archivedTabModelSupplier = archivedTabModelOrchestrator::getTabModel;
            mHistoricalTabSaver.addSecondaryTabModelSupplier(archivedTabModelSupplier);

            runOnUiThreadBlocking(
                    () -> {
                        archivedTabModelOrchestrator
                                .getTabArchiver()
                                .archiveAndRemoveTabs(
                                        mTabModelSelector.getModel(false), Arrays.asList(newTab));
                    });
            List<List<HistoricalEntry>> empty = new ArrayList<>();
            assertEntriesAre(empty);

            runOnUiThreadBlocking(
                    () -> {
                        archivedTabModelOrchestrator
                                .getTabArchiver()
                                .unarchiveAndRestoreTabs(
                                        mActivity.getTabCreator(/* incognito= */ false),
                                        Arrays.asList(archivedTabModelSupplier.get().getTabAt(0)),
                                        /* updateTimestamp= */ false,
                                        /* areTabsBeingOpened= */ false);
                    });
            assertEntriesAre(empty);
        } finally {
            runOnUiThreadBlocking(
                    () -> {
                        ArchivedTabModelOrchestrator orchestrator =
                                ArchivedTabModelOrchestrator.getIfInstantiatedForProfile(profile);
                        if (orchestrator != null) {
                            TabModel archivedTabModel = orchestrator.getTabModel();
                            if (archivedTabModel != null && archivedTabModel.getCount() > 0) {
                                archivedTabModel
                                        .getTabRemover()
                                        .forceCloseTabs(
                                                TabClosureParams.closeAllTabs()
                                                        .allowUndo(false)
                                                        .build());
                            }
                        }
                        lease.destroy();
                    });
        }
    }

    /**
     * @param expectedEntries A list of historical closures in the order added to the
     *     TabRestoreService.
     */
    private void assertEntriesAre(List<List<HistoricalEntry>> expectedEntries) {
        List<RecentlyClosedEntry> actualEntries =
                TabRestoreServiceUtils.getEntries(mTabModelSelector);

        // Reverse actual entries as it is sorted by most recent.
        Collections.reverse(actualEntries);

        assertEquals("Entry count mismatch.", expectedEntries.size(), actualEntries.size());
        for (int i = 0; i < expectedEntries.size(); ++i) {
            assertThat(expectedEntries.get(i)).isNotEmpty();

            if (expectedEntries.get(i).size() != 1) {
                assertBulkClosureEquals(i, expectedEntries.get(i), actualEntries.get(i));
                continue;
            }

            HistoricalEntry entry = expectedEntries.get(i).get(0);
            if (entry.isSingleTab()) {
                assertTabEquals(i, entry, actualEntries.get(i));
            } else {
                assertGroupEquals(i, entry, actualEntries.get(i));
            }
        }
    }

    private void assertTabEquals(
            int i, HistoricalEntry expectedTab, RecentlyClosedEntry recentEntry) {
        assertTrue("Entry " + i + " is not a tab.", recentEntry instanceof RecentlyClosedTab);
        RecentlyClosedTab recentTab = (RecentlyClosedTab) recentEntry;
        assertEquals(
                "Entry " + i + " title mismatch.",
                ChromeTabUtils.getTitleOnUiThread(expectedTab.getTabs().get(0)),
                recentTab.getTitle());
        assertEquals(
                "Entry " + i + " url mismatch.",
                ChromeTabUtils.getUrlOnUiThread(expectedTab.getTabs().get(0)),
                recentTab.getUrl());
    }

    private void assertGroupEquals(
            int i, HistoricalEntry expectedGroup, RecentlyClosedEntry recentEntry) {
        assertTrue("Entry " + i + " is not a group.", recentEntry instanceof RecentlyClosedGroup);
        RecentlyClosedGroup recentGroup = (RecentlyClosedGroup) recentEntry;

        // Reverse tabs as they are sorted by most recent.
        Collections.reverse(recentGroup.getTabs());

        assertEquals(
                "Entry " + i + " title mismatch.",
                expectedGroup.getGroupTitle() == null ? "" : expectedGroup.getGroupTitle(),
                recentGroup.getTitle());
        assertEquals(
                "Entry " + i + " tab count mismatch.",
                expectedGroup.getTabs().size(),
                recentGroup.getTabs().size());
        for (int j = 0; j < expectedGroup.getTabs().size(); j++) {
            assertEquals(
                    "Entry " + i + " tab " + j + " title mismatch.",
                    ChromeTabUtils.getTitleOnUiThread(expectedGroup.getTabs().get(j)),
                    recentGroup.getTabs().get(j).getTitle());
            assertEquals(
                    "Entry " + i + " tab " + j + " url mismatch.",
                    ChromeTabUtils.getUrlOnUiThread(expectedGroup.getTabs().get(j)),
                    recentGroup.getTabs().get(j).getUrl());
        }
    }

    private void assertBulkClosureEquals(
            int i, List<HistoricalEntry> entries, RecentlyClosedEntry recentEntry) {
        assertTrue(
                "Entry " + i + " is not a bulk closure.",
                recentEntry instanceof RecentlyClosedBulkEvent);
        RecentlyClosedBulkEvent recentBulk = (RecentlyClosedBulkEvent) recentEntry;
        List<Tab> expectedTabs = new ArrayList<>();
        Map<Tab, String> groupTitles = new HashMap<>();
        for (HistoricalEntry entry : entries) {
            if (entry.isSingleTab()) {
                expectedTabs.add(entry.getTabs().get(0));
                continue;
            }

            for (Tab tab : entry.getTabs()) {
                expectedTabs.add(tab);
                groupTitles.put(tab, entry.getGroupTitle() == null ? "" : entry.getGroupTitle());
            }
        }

        // Reverse tabs as they are sorted by most recent.
        Collections.reverse(recentBulk.getTabs());

        assertEquals(
                "Entry " + i + " group count mismatch.",
                new HashSet<>(groupTitles.values()).size(),
                recentBulk.getTabGroupIdToTitleMap().size());
        for (int j = 0; j < expectedTabs.size(); j++) {
            assertEquals(
                    "Entry " + i + " tab " + j + " title mismatch.",
                    ChromeTabUtils.getTitleOnUiThread(expectedTabs.get(j)),
                    recentBulk.getTabs().get(j).getTitle());
            assertEquals(
                    "Entry " + i + " tab " + j + " url mismatch.",
                    ChromeTabUtils.getUrlOnUiThread(expectedTabs.get(j)),
                    recentBulk.getTabs().get(j).getUrl());
            assertEquals(
                    "Entry " + i + " tab " + j + " group mismatch.",
                    groupTitles.get(expectedTabs.get(j)),
                    recentBulk
                            .getTabGroupIdToTitleMap()
                            .get(recentBulk.getTabs().get(j).getTabGroupId()));
        }
    }

    private Tab freezeTab(Tab tab) {
        Tab[] frozen = new Tab[1];
        runOnUiThreadBlocking(
                () -> {
                    TabState state = TabStateExtractor.from(tab);
                    mActivity
                            .getCurrentTabModel()
                            .getTabRemover()
                            .closeTabs(
                                    TabClosureParams.closeTab(tab).allowUndo(false).build(),
                                    /* allowDialog= */ false);
                    frozen[0] =
                            mActivity
                                    .getCurrentTabCreator()
                                    .createFrozenTab(
                                            state, tab.getId(), 1, TabLaunchType.FROM_RESTORE);
                });
        return frozen[0];
    }

    private String getUrl(String relativeUrl) {
        return mActivityTestRule.getTestServer().getURL(relativeUrl);
    }

    /**
     * Returns a watcher expecting exactly one sample of {@code histogram} and none of the other
     * SaveDuration histograms. The samples are recorded in native.
     */
    private static HistogramWatcher expectOnlySaveDuration(String histogram) {
        HistogramWatcher.Builder builder = HistogramWatcher.newBuilder();
        for (String name : List.of(SAVE_DURATION_TAB, SAVE_DURATION_GROUP, SAVE_DURATION_BULK)) {
            if (name.equals(histogram)) {
                builder.expectAnyRecordTimes(name, 1);
            } else {
                builder.expectNoRecords(name);
            }
        }
        return builder.build();
    }

    private void selectFirstTab() {
        runOnUiThreadBlocking(
                () -> {
                    mTabModelSelector.getCurrentModel().setIndex(0, TabSelectionType.FROM_USER);
                });
    }
}
