// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.recent_tabs;

import static com.google.common.truth.Truth.assertThat;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.when;

import android.os.Build;
import android.text.TextUtils;

import androidx.test.filters.LargeTest;
import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.TabStateExtractor;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.util.ChromeTabUtils;
import org.chromium.components.sync.DataType;
import org.chromium.components.sync.SyncService;
import org.chromium.ui.mojom.WindowOpenDisposition;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Set;

/** Tests for {@link RecentlyClosedBridge} including native TabRestoreService. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({
    ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE,
    ChromeSwitches.DISABLE_STARTUP_PROMOS
})
@Batch(Batch.PER_CLASS)
public class RecentlyClosedBridgeTest {
    private static final int MAX_ENTRY_COUNT = 5;
    private static final String TEST_PAGE_A = "/chrome/test/data/android/about.html";
    private static final String TEST_PAGE_B = "/chrome/test/data/android/google.html";
    private static final String TEST_PAGE_C = "/chrome/test/data/android/simple.html";

    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.autoResetCtaActivityRule();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private ChromeTabbedActivity mActivity;
    private TabModelSelector mTabModelSelector;
    private TabModel mTabModel;
    private RecentlyClosedBridge mRecentlyClosedBridge;
    @Mock private SyncService mSyncService;

    @Before
    public void setUp() {
        when(mSyncService.getActiveDataTypes()).thenReturn(Set.of(DataType.SAVED_TAB_GROUP));
        SyncServiceFactory.setInstanceForTesting(mSyncService);

        mActivity = mActivityTestRule.startOnBlankPage().getActivity();

        // Disable snackbars from the {@link UndoBarController} which can break this test.
        mActivity.getSnackbarManager().disableForTesting();

        Profile profile = mActivityTestRule.getProfile(false);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge =
                            new RecentlyClosedBridge(
                                    profile, mActivity.getTabModelSelectorSupplier().get());
                    mRecentlyClosedBridge.clearRecentlyClosedEntries();
                    Assert.assertEquals(
                            0,
                            mRecentlyClosedBridge.getRecentlyClosedEntries(MAX_ENTRY_COUNT).size());
                });
        mTabModelSelector = mActivity.getTabModelSelectorSupplier().get();
        mTabModel = mTabModelSelector.getModel(false);
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge.clearRecentlyClosedEntries();
                    Assert.assertEquals(
                            0,
                            mRecentlyClosedBridge.getRecentlyClosedEntries(MAX_ENTRY_COUNT).size());
                    mRecentlyClosedBridge.destroy();
                });
    }

    /** Tests opening the most recently closed tab in the foreground. */
    @Test
    @MediumTest
    // Cast via wildcard-typed intermediate List is checked by javac as unchecked.
    @SuppressWarnings("unchecked")
    public void testOpenMostRecentlyClosedEntry_Tab_InForeground() {
        final String[] urls = new String[] {getUrl(TEST_PAGE_A), getUrl(TEST_PAGE_B)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);
        final Tab tabB = mActivityTestRule.loadUrlInNewTab(urls[1], /* incognito= */ false);

        final String[] titles = new String[2];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    titles[0] = tabA.getTitle();
                    titles[1] = tabB.getTitle();
                    closeTabs(TabClosureParams.closeTab(tabB).allowUndo(false).build());
                    closeTabs(TabClosureParams.closeTab(tabA).build());
                    mTabModel.commitTabClosure(tabA.getId());
                });

        final List<RecentlyClosedTab> recentTabs = new ArrayList<>();
        final int[] tabCount = new int[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tabCount[0] = mTabModel.getCount();
                    recentTabs.addAll(
                            (List<RecentlyClosedTab>)
                                    (List<? extends RecentlyClosedEntry>)
                                            mRecentlyClosedBridge.getRecentlyClosedEntries(
                                                    MAX_ENTRY_COUNT));
                    mRecentlyClosedBridge.openMostRecentlyClosedEntry(mTabModel);
                });
        // 1. Blank Tab
        Assert.assertEquals(1, tabCount[0]);

        assertTabsAre(recentTabs, titles, urls);

        // 1. Blank Tab
        // 2. tabA - restored.
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(2, tabs.size());
        Assert.assertEquals(titles[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(1)));
        Assert.assertEquals(urls[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(1)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // tabA is launched in foreground.
                    Assert.assertNotNull(tabs.get(1).getWebContents().getRenderWidgetHostView());
                });
    }

    /** Tests opening a specific closed {@link Tab} as a new background tab. */
    @Test
    @MediumTest
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.TIRAMISU,
            message = "crbug.com/355058571")
    // Cast via wildcard-typed intermediate List is checked by javac as unchecked.
    @SuppressWarnings("unchecked")
    public void testOpenRecentlyClosedTab_CurrentTabDisposition() {
        final String[] urls = new String[] {getUrl(TEST_PAGE_A), getUrl(TEST_PAGE_B)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);
        final Tab tabB = mActivityTestRule.loadUrlInNewTab(urls[1], /* incognito= */ false);
        final Tab tabC =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_C), /* incognito= */ false);

        final String[] titles = new String[2];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.setIndex(mTabModel.indexOf(tabC), TabSelectionType.FROM_USER);
                    titles[0] = tabA.getTitle();
                    titles[1] = tabB.getTitle();
                    closeTabs(TabClosureParams.closeTab(tabB).allowUndo(false).build());
                    closeTabs(TabClosureParams.closeTab(tabA).allowUndo(false).build());
                });

        final List<RecentlyClosedTab> recentTabs = new ArrayList<>();
        final int[] tabCount = new int[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tabCount[0] = mTabModel.getCount();
                    recentTabs.addAll(
                            (List<RecentlyClosedTab>)
                                    (List<? extends RecentlyClosedEntry>)
                                            mRecentlyClosedBridge.getRecentlyClosedEntries(
                                                    MAX_ENTRY_COUNT));
                    mRecentlyClosedBridge.openRecentlyClosedTab(
                            mTabModel, recentTabs.get(1), WindowOpenDisposition.CURRENT_TAB);
                });
        // 1. Blank Tab
        // 2. tabC
        Assert.assertEquals(2, recentTabs.size());

        assertTabsAre(recentTabs, titles, urls);

        // 1. Blank Tab
        // 2. tabC - now TEST_PAGE_B.
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(2, tabs.size());
        // Restored in same position as tabC.
        Tab newTabC = tabs.get(1);
        Assert.assertNotEquals(tabC, newTabC);
        Assert.assertEquals(titles[1], ChromeTabUtils.getTitleOnUiThread(newTabC));
        Assert.assertEquals(urls[1], ChromeTabUtils.getUrlOnUiThread(newTabC).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertNotNull(newTabC.getWebContents());
                    // Should only have one navigation entry as it replaced TEST_PAGE_C.
                    Assert.assertEquals(
                            1,
                            newTabC.getWebContents()
                                    .getNavigationController()
                                    .getNavigationHistory()
                                    .getEntryCount());

                    // Has renderer for foreground tab.
                    Assert.assertNotNull(newTabC.getWebContents().getRenderWidgetHostView());
                });
    }

    /** Tests opening a specific closed {@link Tab} that was frozen as a new background tab. */
    @Test
    @MediumTest
    // Cast via wildcard-typed intermediate List is checked by javac as unchecked.
    @SuppressWarnings("unchecked")
    public void testOpenRecentlyClosedTab_Frozen_InBackground() {
        final String[] urls = new String[] {getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);
        mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_B), /* incognito= */ false);
        final Tab frozenTabA = freezeTab(tabA);
        // Clear the entry created by freezing the tab.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge.clearRecentlyClosedEntries();
                });

        final String[] titles = new String[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    titles[0] = frozenTabA.getTitle();
                    closeTabs(TabClosureParams.closeTab(frozenTabA).allowUndo(false).build());
                });

        final List<RecentlyClosedTab> recentTabs = new ArrayList<>();
        final int[] tabCount = new int[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tabCount[0] = mTabModel.getCount();
                    recentTabs.addAll(
                            (List<RecentlyClosedTab>)
                                    (List<? extends RecentlyClosedEntry>)
                                            mRecentlyClosedBridge.getRecentlyClosedEntries(
                                                    MAX_ENTRY_COUNT));
                    mRecentlyClosedBridge.openRecentlyClosedTab(
                            mTabModel, recentTabs.get(0), WindowOpenDisposition.NEW_BACKGROUND_TAB);
                });
        // 1. Blank Tab
        // 2. tabB
        Assert.assertEquals(2, tabCount[0]);

        assertTabsAre(recentTabs, titles, urls);

        // 1. Blank Tab
        // 2. tabA - restored (non-undoable tabs are restored to their previous position).
        // 3. tabB.
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(3, tabs.size());
        Assert.assertEquals(titles[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(1)));
        Assert.assertEquals(urls[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(1)).getSpec());
    }

    /**
     * Tests opening a specific closed {@link Tab} that was closed as part of a bulk closure
     * replacing the current tab.
     */
    @Test
    @MediumTest
    public void testOpenRecentlyClosedTab_FromBulkClosure_InNewTab() {
        // Tab order is inverted in RecentlyClosedEntry as most recent comes first so log data in
        // reverse.
        Tab tab0 = mActivityTestRule.getActivityTab();
        String url0 = ThreadUtils.runOnUiThreadBlocking(() -> tab0.getUrl().getSpec());
        final String[] urls = new String[] {getUrl(TEST_PAGE_B), getUrl(TEST_PAGE_A), url0};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[1], /* incognito= */ false);
        final Tab tabB = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);

        final String[] titles = new String[3];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // about:blank is saved as empty string.
                    titles[2] = "";
                    titles[1] = tabA.getTitle();
                    titles[0] = tabB.getTitle();
                    closeTabs(TabClosureParams.closeAllTabs().build());
                    mTabModel.commitAllTabClosures();
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(0, tabCount);
        Assert.assertEquals(1, recentEntries.size());
        assertEntryIs(
                recentEntries.get(0), RecentlyClosedBulkEvent.class, new String[0], titles, urls);

        final RecentlyClosedBulkEvent event = (RecentlyClosedBulkEvent) recentEntries.get(0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge.openRecentlyClosedTab(
                            mTabModel,
                            event.getTabs().get(1),
                            WindowOpenDisposition.NEW_FOREGROUND_TAB);
                });

        // 1. tabA - new restored.
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(1, tabs.size());
        Assert.assertEquals(titles[1], ChromeTabUtils.getTitleOnUiThread(tabs.get(0)));
        Assert.assertEquals(urls[1], ChromeTabUtils.getUrlOnUiThread(tabs.get(0)).getSpec());
    }

    /**
     * Tests opening a specific closed {@link Tab} that was closed as part of a group in a bulk
     * closure as a new background tab.
     */
    @Test
    @MediumTest
    public void testOpenRecentlyClosedTab_FromGroupInBulkClosure_InBackgroundTab() {
        if (mTabModel == null) return;

        // Tab order is inverted in RecentlyClosedEntry as most recent comes first so log data in
        // reverse.
        final String[] urls =
                new String[] {getUrl(TEST_PAGE_C), getUrl(TEST_PAGE_B), getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[2], /* incognito= */ false);
        final Tab tabB = mActivityTestRule.loadUrlInNewTab(urls[1], /* incognito= */ false);
        final Tab tabC = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);

        final String[] titles = new String[3];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.mergeListOfTabsToGroup(
                            List.of(tabB),
                            tabA,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                    titles[2] = tabA.getTitle();
                    titles[1] = tabB.getTitle();
                    titles[0] = tabC.getTitle();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabA, tabB, tabC))
                                    .hideTabGroups(false)
                                    .build());
                    mTabModel.commitAllTabClosures();
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(1, tabCount);
        Assert.assertEquals(1, recentEntries.size());
        assertEntryIs(
                recentEntries.get(0),
                RecentlyClosedBulkEvent.class,
                new String[] {""},
                titles,
                urls);

        final RecentlyClosedBulkEvent event = (RecentlyClosedBulkEvent) recentEntries.get(0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Tab order is inverted as most recent comes first so pick the last tab to
                    // restore ==
                    // tabB.
                    mRecentlyClosedBridge.openRecentlyClosedTab(
                            mTabModel,
                            event.getTabs().get(1),
                            WindowOpenDisposition.NEW_BACKGROUND_TAB);
                });

        // 1. Blank tab
        // 2. Restored tabB
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(2, tabs.size());
        Assert.assertEquals(titles[1], ChromeTabUtils.getTitleOnUiThread(tabs.get(1)));
        Assert.assertEquals(urls[1], ChromeTabUtils.getUrlOnUiThread(tabs.get(1)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertFalse(mTabModel.isTabInTabGroup(tabs.get(1)));
                });
    }

    /**
     * Tests opening a specific closed {@link Tab} that was closed as part of a group replacing the
     * current tab.
     */
    @Test
    @MediumTest
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.TIRAMISU,
            message = "crbug.com/355058571")
    public void testOpenRecentlyClosedTab_FromGroupClosure_CurrentTabDisposition() {
        if (mTabModel == null) return;

        // Tab order is inverted in when closing.
        final String[] urls = new String[] {getUrl(TEST_PAGE_A), getUrl(TEST_PAGE_B)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);
        final Tab tabB = mActivityTestRule.loadUrlInNewTab(urls[1], /* incognito= */ false);

        final String[] titles = new String[2];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.mergeListOfTabsToGroup(
                            List.of(tabB),
                            tabA,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                    titles[0] = tabA.getTitle();
                    titles[1] = tabB.getTitle();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabB, tabA))
                                    .allowUndo(false)
                                    .hideTabGroups(false)
                                    .build());
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(1, tabCount);
        Assert.assertEquals(1, recentEntries.size());
        assertEntryIs(
                recentEntries.get(0), RecentlyClosedGroup.class, new String[] {""}, titles, urls);

        final RecentlyClosedGroup group = (RecentlyClosedGroup) recentEntries.get(0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge.openRecentlyClosedTab(
                            mTabModel, group.getTabs().get(1), WindowOpenDisposition.CURRENT_TAB);
                });

        // 1. tabA state replaced blank tab.
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(1, tabs.size());
        Assert.assertEquals(titles[1], ChromeTabUtils.getTitleOnUiThread(tabs.get(0)));
        Assert.assertEquals(urls[1], ChromeTabUtils.getUrlOnUiThread(tabs.get(0)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertFalse(mTabModel.isTabInTabGroup(tabs.get(0)));
                });

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge.openRecentlyClosedTab(
                            mTabModel,
                            group.getTabs().get(0),
                            WindowOpenDisposition.NEW_BACKGROUND_TAB);
                });

        // 1. tabA state replaced blank tab.
        // 2. tabB restored.
        tabs.clear();
        tabs.addAll(getAllTabs());
        Assert.assertEquals(2, tabs.size());
        Assert.assertEquals(titles[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(1)));
        Assert.assertEquals(urls[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(1)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertFalse(mTabModel.isTabInTabGroup(tabs.get(1)));
                });
    }

    /** Tests opening a specific closed {@link Tab} that was closed not as the most recent entry. */
    @Test
    @MediumTest
    public void testOpenRecentlyClosedEntry_Tab_FromMultipleTabs_SingleTabGroup() {
        if (mTabModel == null) return;

        final String[] urlA = new String[] {getUrl(TEST_PAGE_A)};
        final String[] urlB = new String[] {getUrl(TEST_PAGE_B)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urlA[0], /* incognito= */ false);
        final Tab tabB = mActivityTestRule.loadUrlInNewTab(urlB[0], /* incognito= */ false);

        final String[] titleA = new String[1];
        final String[] titleB = new String[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.mergeListOfTabsToGroup(
                            List.of(tabB),
                            tabA,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                    titleA[0] = tabA.getTitle();
                    titleB[0] = tabB.getTitle();
                    closeTabs(TabClosureParams.closeTab(tabB).build());
                    closeTabs(TabClosureParams.closeTab(tabA).build());
                    mTabModel.commitAllTabClosures();
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(1, tabCount);
        Assert.assertEquals(2, recentEntries.size());
        assertEntryIs(
                recentEntries.get(0), RecentlyClosedGroup.class, new String[] {""}, titleA, urlA);
        assertEntryIs(recentEntries.get(1), RecentlyClosedTab.class, new String[0], titleB, urlB);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge.openRecentlyClosedEntry(mTabModel, recentEntries.get(1));
                });

        // 1. Blank tab
        // 2. tabB restored in new tab.
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(2, tabs.size());
        Assert.assertEquals(titleB[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(1)));
        Assert.assertEquals(urlB[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(1)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertFalse(mTabModel.isTabInTabGroup(tabs.get(1)));
                });

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge.openRecentlyClosedEntry(mTabModel, recentEntries.get(0));
                });

        // 1. Blank tab
        // 2. tabB restored in new tab.
        // 3. tabA restored in new tab as group.
        tabs.clear();
        tabs.addAll(getAllTabs());
        Assert.assertEquals(3, tabs.size());
        Assert.assertEquals(titleA[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(2)));
        Assert.assertEquals(urlA[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(2)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(mTabModel.isTabInTabGroup(tabs.get(2)));
                });
    }

    /**
     * Tests opening a specific closed {@link Tab} that was closed as part of a group. There is no
     * UI that currently facilitates this flow. A Group or Bulk closure is either all restored or
     * not.
     */
    @Test
    @MediumTest
    public void testOpenRecentlyClosedEntry_Tab_FromGroupClosure() {
        if (mTabModel == null) return;

        // Tab order is inverted in RecentlyClosedEntry as most recent comes first so log data in
        // reverse.
        final String[] urls = new String[] {getUrl(TEST_PAGE_B), getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[1], /* incognito= */ false);
        final Tab tabB = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);

        final String[] titles = new String[2];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.mergeListOfTabsToGroup(
                            List.of(tabB),
                            tabA,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                    titles[1] = tabA.getTitle();
                    titles[0] = tabB.getTitle();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabA, tabB))
                                    .hideTabGroups(false)
                                    .build());
                    mTabModel.commitTabClosure(tabA.getId());
                    mTabModel.commitTabClosure(tabB.getId());
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(1, tabCount);
        Assert.assertEquals(1, recentEntries.size());
        assertEntryIs(
                recentEntries.get(0), RecentlyClosedGroup.class, new String[] {""}, titles, urls);

        final RecentlyClosedGroup group = (RecentlyClosedGroup) recentEntries.get(0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Tab order is inverted as most recent comes first so pick the last tab to
                    // restore == tabA.
                    mRecentlyClosedBridge.openRecentlyClosedEntry(
                            mTabModel, group.getTabs().get(1));
                });

        // 1. Blank tab
        // 2. tabA restored in new tab in a group.
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(2, tabs.size());
        Assert.assertEquals(titles[1], ChromeTabUtils.getTitleOnUiThread(tabs.get(1)));
        Assert.assertEquals(urls[1], ChromeTabUtils.getUrlOnUiThread(tabs.get(1)).getSpec());

        // This behavior mirrors desktop.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(mTabModel.isTabInTabGroup(tabs.get(1)));
                });
    }

    /** Tests opening a specific closed {@link Tab} that was closed as part of a group. */
    @Test
    @MediumTest
    public void testOpenRecentlyClosedEntry_SingleRemainingTabInGroupAsGroup_FromGroupClosure() {
        if (mTabModel == null) return;

        // Tab order is inverted in RecentlyClosedEntry as most recent comes first so log data in
        // reverse.
        final String[] urls = new String[] {getUrl(TEST_PAGE_B), getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[1], /* incognito= */ false);
        final Tab tabB = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);

        final String[] titles = new String[2];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.mergeListOfTabsToGroup(
                            List.of(tabB),
                            tabA,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                    titles[1] = tabA.getTitle();
                    titles[0] = tabB.getTitle();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabA, tabB))
                                    .hideTabGroups(false)
                                    .build());
                    mTabModel.commitTabClosure(tabA.getId());
                    mTabModel.commitTabClosure(tabB.getId());
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(1, tabCount);
        Assert.assertEquals(1, recentEntries.size());
        assertEntryIs(
                recentEntries.get(0), RecentlyClosedGroup.class, new String[] {""}, titles, urls);

        final RecentlyClosedGroup group = (RecentlyClosedGroup) recentEntries.get(0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Tab order is inverted as most recent comes first so pick the last tab to
                    // restore ==
                    // tabA.
                    mRecentlyClosedBridge.openRecentlyClosedEntry(
                            mTabModel, group.getTabs().get(1));
                });

        // 1. Blank tab
        // 2. tabA restored in new tab.
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(2, tabs.size());
        Assert.assertEquals(titles[1], ChromeTabUtils.getTitleOnUiThread(tabs.get(1)));
        Assert.assertEquals(urls[1], ChromeTabUtils.getUrlOnUiThread(tabs.get(1)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(mTabModel.isTabInTabGroup(tabs.get(1)));
                });
    }

    /** Tests opening a specific closed group. */
    @Test
    @MediumTest
    public void testOpenRecentlyClosedEntry_Group_FromGroupClosure() {
        if (mTabModel == null) return;

        // Tab order is inverted in RecentlyClosedEntry as most recent comes first so log data in
        // reverse.
        final String[] urls = new String[] {getUrl(TEST_PAGE_B), getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[1], /* incognito= */ false);
        final Tab tabB = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);

        final String[] titles = new String[2];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.mergeListOfTabsToGroup(
                            List.of(tabB),
                            tabA,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                    mTabModel.setTabGroupTitle(tabA.getTabGroupId(), "Bar");
                    titles[1] = tabA.getTitle();
                    titles[0] = tabB.getTitle();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabA, tabB))
                                    .allowUndo(false)
                                    .hideTabGroups(false)
                                    .build());
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(1, tabCount);
        Assert.assertEquals(1, recentEntries.size());
        assertEntryIs(
                recentEntries.get(0),
                RecentlyClosedGroup.class,
                new String[] {"Bar"},
                titles,
                urls);

        final RecentlyClosedGroup group = (RecentlyClosedGroup) recentEntries.get(0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge.openRecentlyClosedEntry(mTabModel, group);
                });

        // 1. Blank tab
        // 2. tabA restored in new tab.
        // 3. tabB restored in new tab.
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(3, tabs.size());
        Assert.assertEquals(titles[1], ChromeTabUtils.getTitleOnUiThread(tabs.get(1)));
        Assert.assertEquals(urls[1], ChromeTabUtils.getUrlOnUiThread(tabs.get(1)).getSpec());
        Assert.assertEquals(titles[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(2)));
        Assert.assertEquals(urls[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(2)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertEquals(
                            "Bar", mTabModel.getTabGroupTitle(tabs.get(1).getTabGroupId()));
                    Assert.assertTrue(mTabModel.isTabInTabGroup(tabs.get(1)));
                    Assert.assertEquals(
                            Arrays.asList(new Tab[] {tabs.get(1), tabs.get(2)}),
                            mTabModel.getRelatedTabList(tabs.get(1).getId()));
                });
    }

    /** Tests opening a tabs that are a subset of a group. */
    @Test
    @MediumTest
    public void testOpenRecentlyClosedEntry_SubsetOfTabs_FromGroupSubsetClosure_NotUndoable() {
        if (mTabModel == null) return;

        // Tab order is inverted in RecentlyClosedEntry as most recent comes first so log data in
        // reverse.
        final String[] urls = new String[] {getUrl(TEST_PAGE_C), getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[1], /* incognito= */ false);
        final Tab tabB =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_B), /* incognito= */ false);
        final Tab tabC = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);

        final String[] titles = new String[2];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.mergeListOfTabsToGroup(
                            List.of(tabB, tabC),
                            tabA,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                    mTabModel.setTabGroupTitle(tabA.getTabGroupId(), "Bar");
                    titles[1] = tabA.getTitle();
                    titles[0] = tabC.getTitle();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabA, tabC))
                                    .allowUndo(false)
                                    .hideTabGroups(false)
                                    .build());
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(2, tabCount);
        Assert.assertEquals(1, recentEntries.size());
        assertEntryIs(
                recentEntries.get(0), RecentlyClosedBulkEvent.class, new String[] {}, titles, urls);

        final RecentlyClosedBulkEvent bulkEvent = (RecentlyClosedBulkEvent) recentEntries.get(0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge.openRecentlyClosedEntry(mTabModel, bulkEvent);
                });

        // 1. Blank tab
        // 2. tabB
        // 3. tabA restored in new tab.
        // 4. tabC restored in new tab.
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(4, tabs.size());
        Assert.assertEquals(titles[1], ChromeTabUtils.getTitleOnUiThread(tabs.get(2)));
        Assert.assertEquals(urls[1], ChromeTabUtils.getUrlOnUiThread(tabs.get(2)).getSpec());
        Assert.assertEquals(titles[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(3)));
        Assert.assertEquals(urls[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(3)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(mTabModel.isTabInTabGroup(tabs.get(1)));
                    Assert.assertFalse(mTabModel.isTabInTabGroup(tabs.get(2)));
                    Assert.assertFalse(mTabModel.isTabInTabGroup(tabs.get(3)));
                });
    }

    /** Tests opening a tabs that are a subset of a group. */
    @Test
    @MediumTest
    public void testOpenRecentlyClosedEntry_SubsetOfTabs_FromGroupSubsetClosure_Undoable() {
        if (mTabModel == null) return;

        // Tab order is inverted in RecentlyClosedEntry as most recent comes first so log data in
        // reverse.
        final String[] urls = new String[] {getUrl(TEST_PAGE_C), getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[1], /* incognito= */ false);
        final Tab tabB =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_B), /* incognito= */ false);
        final Tab tabC = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);

        final String[] titles = new String[2];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.mergeListOfTabsToGroup(
                            List.of(tabB, tabC),
                            tabA,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                    mTabModel.setTabGroupTitle(tabA.getTabGroupId(), "Bar");
                    titles[1] = tabA.getTitle();
                    titles[0] = tabC.getTitle();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabA, tabC))
                                    .hideTabGroups(false)
                                    .build());
                    mTabModel.commitTabClosure(tabA.getId());
                    mTabModel.commitTabClosure(tabC.getId());
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(2, tabCount);
        Assert.assertEquals(1, recentEntries.size());
        assertEntryIs(
                recentEntries.get(0), RecentlyClosedBulkEvent.class, new String[] {}, titles, urls);

        final RecentlyClosedBulkEvent bulkEvent = (RecentlyClosedBulkEvent) recentEntries.get(0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge.openRecentlyClosedEntry(mTabModel, bulkEvent);
                });

        // 1. Blank tab
        // 2. tabB
        // 3. tabA restored in new tab.
        // 4. tabC restored in new tab.
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(4, tabs.size());
        Assert.assertEquals(titles[1], ChromeTabUtils.getTitleOnUiThread(tabs.get(2)));
        Assert.assertEquals(urls[1], ChromeTabUtils.getUrlOnUiThread(tabs.get(2)).getSpec());
        Assert.assertEquals(titles[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(3)));
        Assert.assertEquals(urls[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(3)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(mTabModel.isTabInTabGroup(tabs.get(1)));
                    Assert.assertFalse(mTabModel.isTabInTabGroup(tabs.get(2)));
                    Assert.assertFalse(mTabModel.isTabInTabGroup(tabs.get(3)));
                });
    }

    /** Tests opening a tab that is a subset of a group. */
    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testOpenRecentlyClosedEntry_SingleTab_FromGroupSubsetClosure_Undoable() {
        if (mTabModel == null) return;

        // Tab order is inverted in RecentlyClosedEntry as most recent comes first so log data in
        // reverse.
        final String[] urls = new String[] {getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);
        final Tab tabB =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_B), /* incognito= */ false);

        final String[] titles = new String[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.mergeListOfTabsToGroup(
                            List.of(tabB),
                            tabA,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                    mTabModel.setTabGroupTitle(tabA.getTabGroupId(), "Bar");
                    titles[0] = tabA.getTitle();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabA)).hideTabGroups(false).build());
                    mTabModel.commitTabClosure(tabA.getId());
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(2, tabCount);
        Assert.assertEquals(1, recentEntries.size());
        assertEntryIs(recentEntries.get(0), RecentlyClosedTab.class, new String[] {}, titles, urls);

        final RecentlyClosedTab recentTab = (RecentlyClosedTab) recentEntries.get(0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge.openRecentlyClosedEntry(mTabModel, recentTab);
                });

        // 1. Blank tab
        // 2. tabB
        // 3. tabA restored in new tab.
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(3, tabs.size());
        Assert.assertEquals(titles[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(2)));
        Assert.assertEquals(urls[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(2)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(mTabModel.isTabInTabGroup(tabs.get(1)));
                    Assert.assertFalse(mTabModel.isTabInTabGroup(tabs.get(2)));
                });
    }

    /** Tests opening a tab that is a subset of a group under UndoableTabClosureRework. */
    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testOpenRecentlyClosedEntry_SingleTab_FromGroupSubsetClosure_Undoable_Rework() {
        if (mTabModel == null) return;

        final String[] urls = new String[] {getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);
        final Tab tabB =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_B), /* incognito= */ false);

        final String[] titles = new String[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.mergeListOfTabsToGroup(
                            List.of(tabB),
                            tabA,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                    mTabModel.setTabGroupTitle(tabA.getTabGroupId(), "Bar");
                    titles[0] = tabA.getTitle();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabA)).hideTabGroups(false).build());
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(2, tabCount);
        Assert.assertEquals(1, recentEntries.size());
        assertEntryIs(recentEntries.get(0), RecentlyClosedTab.class, new String[] {}, titles, urls);

        final RecentlyClosedTab recentTab = (RecentlyClosedTab) recentEntries.get(0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge.openRecentlyClosedEntry(mTabModel, recentTab);
                });

        // 1. Blank tab
        // 2. tabA restored at its original index 1.
        // 3. tabB
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(3, tabs.size());
        Assert.assertEquals(titles[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(1)));
        Assert.assertEquals(urls[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(1)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertFalse(mTabModel.isTabInTabGroup(tabs.get(1)));
                    Assert.assertTrue(mTabModel.isTabInTabGroup(tabs.get(2)));
                });
    }

    /** Tests opening a specific closed single tab group that is not undoable. */
    @Test
    @MediumTest
    public void testOpenRecentlyClosedEntry_SingleTabGroupSupported_FromGroupClosure_NotUndoable() {
        if (mTabModel == null) return;

        final String[] urls = new String[] {getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);

        final String[] titles = new String[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.createSingleTabGroup(tabA);
                    mTabModel.setTabGroupTitle(tabA.getTabGroupId(), "Bar");
                    titles[0] = tabA.getTitle();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabA))
                                    .allowUndo(false)
                                    .hideTabGroups(false)
                                    .build());
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(1, tabCount);
        Assert.assertEquals(1, recentEntries.size());
        assertEntryIs(
                recentEntries.get(0),
                RecentlyClosedGroup.class,
                new String[] {"Bar"},
                titles,
                urls);

        final RecentlyClosedGroup group = (RecentlyClosedGroup) recentEntries.get(0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge.openRecentlyClosedEntry(mTabModel, group);
                });

        // 1. Blank tab
        // 2. tabA restored in new tab group.
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(2, tabs.size());
        Assert.assertEquals(titles[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(1)));
        Assert.assertEquals(urls[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(1)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertEquals(
                            "Bar", mTabModel.getTabGroupTitle(tabs.get(1).getTabGroupId()));
                    Assert.assertTrue(mTabModel.isTabInTabGroup(tabs.get(1)));
                });
    }

    /** Tests opening a specific closed single tab group. */
    @Test
    @MediumTest
    public void testOpenRecentlyClosedEntry_SingleTabGroupSupported_FromGroupClosure_Undoable() {
        if (mTabModel == null) return;

        final String[] urls = new String[] {getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);

        final String[] titles = new String[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.createSingleTabGroup(tabA);
                    mTabModel.setTabGroupTitle(tabA.getTabGroupId(), "Bar");
                    titles[0] = tabA.getTitle();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabA)).hideTabGroups(false).build());
                    mTabModel.commitTabClosure(tabA.getId());
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(1, tabCount);
        Assert.assertEquals(1, recentEntries.size());
        assertEntryIs(
                recentEntries.get(0),
                RecentlyClosedGroup.class,
                new String[] {"Bar"},
                titles,
                urls);

        final RecentlyClosedGroup group = (RecentlyClosedGroup) recentEntries.get(0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge.openRecentlyClosedEntry(mTabModel, group);
                });

        // 1. Blank tab
        // 2. tabA restored in new tab.
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(2, tabs.size());
        Assert.assertEquals(titles[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(1)));
        Assert.assertEquals(urls[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(1)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertEquals(
                            "Bar", mTabModel.getTabGroupTitle(tabs.get(1).getTabGroupId()));
                    Assert.assertTrue(mTabModel.isTabInTabGroup(tabs.get(1)));
                });
    }

    /** Tests a hiding tab group is not saved when undoable. */
    @Test
    @MediumTest
    public void testNoRecentlyClosedEntry_ForHidingTabGroup_Undoable() {
        if (mTabModel == null) return;

        final String[] urls = new String[] {getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);

        final String[] titles = new String[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.createSingleTabGroup(tabA);
                    mTabModel.setTabGroupTitle(tabA.getTabGroupId(), "Bar");
                    titles[0] = tabA.getTitle();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabA)).hideTabGroups(true).build());
                    mTabModel.commitTabClosure(tabA.getId());
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(1, tabCount);
        Assert.assertEquals(0, recentEntries.size());
    }

    /** Tests a hiding tab group is not saved when not undoable. */
    @Test
    @MediumTest
    public void testNoRecentlyClosedEntry_ForHidingTabGroup_NotUndoable() {
        if (mTabModel == null) return;

        final String[] urls = new String[] {getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);

        final String[] titles = new String[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.createSingleTabGroup(tabA);
                    mTabModel.setTabGroupTitle(tabA.getTabGroupId(), "Bar");
                    titles[0] = tabA.getTitle();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabA))
                                    .allowUndo(false)
                                    .hideTabGroups(true)
                                    .build());
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(1, tabCount);
        Assert.assertEquals(0, recentEntries.size());
    }

    /** Tests opening a specific closed group and that it persists across restarts. */
    @Test
    @LargeTest
    @RequiresRestart
    @DisabledTest(message = "Flaky, crbug.com/407607684")
    public void testOpenRecentlyClosedEntry_Group_FromGroupClosure_WithRestart() {
        if (mTabModel == null) return;

        // Tab order is inverted in RecentlyClosedEntry as most recent comes first so log data in
        // reverse.
        final String[] urls =
                new String[] {getUrl(TEST_PAGE_C), getUrl(TEST_PAGE_B), getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[2], /* incognito= */ false);
        final Tab tabB = mActivityTestRule.loadUrlInNewTab(urls[1], /* incognito= */ false);
        final Tab tabC = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);

        final String[] titles = new String[3];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.mergeListOfTabsToGroup(
                            List.of(tabB, tabC),
                            tabA,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                    mTabModel.setTabGroupTitle(tabA.getTabGroupId(), "Bar");
                    titles[2] = tabA.getTitle();
                    titles[1] = tabB.getTitle();
                    titles[0] = tabC.getTitle();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabA, tabB, tabC))
                                    .allowUndo(false)
                                    .hideTabGroups(false)
                                    .build());
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(1, tabCount);
        Assert.assertEquals(1, recentEntries.size());
        assertEntryIs(
                recentEntries.get(0),
                RecentlyClosedGroup.class,
                new String[] {"Bar"},
                titles,
                urls);

        final RecentlyClosedGroup group = (RecentlyClosedGroup) recentEntries.get(0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge.openRecentlyClosedEntry(mTabModel, group);
                });

        // 1. Blank tab
        // 2. tabA restored in new tab.
        // 3. tabB restored in new tab.
        // 4. tabC restored in new tab.
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals("Expected 4 tabs. Was " + tabsToString(tabs), 4, tabs.size());
        Assert.assertEquals(titles[2], ChromeTabUtils.getTitleOnUiThread(tabs.get(1)));
        Assert.assertEquals(urls[2], ChromeTabUtils.getUrlOnUiThread(tabs.get(1)).getSpec());
        Assert.assertEquals(titles[1], ChromeTabUtils.getTitleOnUiThread(tabs.get(2)));
        Assert.assertEquals(urls[1], ChromeTabUtils.getUrlOnUiThread(tabs.get(2)).getSpec());
        Assert.assertEquals(titles[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(3)));
        Assert.assertEquals(urls[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(3)).getSpec());
        final int[] tabIds =
                new int[] {tabs.get(1).getId(), tabs.get(2).getId(), tabs.get(3).getId()};
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertEquals(
                            "Bar", mTabModel.getTabGroupTitle(tabs.get(1).getTabGroupId()));
                    Assert.assertTrue(mTabModel.isTabInTabGroup(tabs.get(1)));
                    Assert.assertTrue(mTabModel.isTabInTabGroup(tabs.get(2)));
                    Assert.assertTrue(mTabModel.isTabInTabGroup(tabs.get(3)));
                    Assert.assertEquals(
                            Arrays.asList(new Tab[] {tabs.get(1), tabs.get(2), tabs.get(3)}),
                            mTabModel.getRelatedTabList(tabs.get(1).getId()));
                });

        // Restart activity.
        restartActivity();

        // Confirm the same tabs are present with the same group structure.
        tabs.clear();
        tabs.addAll(getAllTabs());
        Assert.assertEquals(4, tabs.size());
        Assert.assertEquals(tabIds[0], tabs.get(1).getId());
        Assert.assertEquals(titles[2], ChromeTabUtils.getTitleOnUiThread(tabs.get(1)));
        Assert.assertEquals(urls[2], ChromeTabUtils.getUrlOnUiThread(tabs.get(1)).getSpec());
        Assert.assertEquals(tabIds[1], tabs.get(2).getId());
        Assert.assertEquals(titles[1], ChromeTabUtils.getTitleOnUiThread(tabs.get(2)));
        Assert.assertEquals(urls[1], ChromeTabUtils.getUrlOnUiThread(tabs.get(2)).getSpec());
        Assert.assertEquals(tabIds[2], tabs.get(3).getId());
        Assert.assertEquals(titles[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(3)));
        Assert.assertEquals(urls[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(3)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertEquals(
                            "Bar", mTabModel.getTabGroupTitle(tabs.get(1).getTabGroupId()));
                    Assert.assertTrue(mTabModel.isTabInTabGroup(tabs.get(1)));
                    Assert.assertTrue(mTabModel.isTabInTabGroup(tabs.get(2)));
                    Assert.assertTrue(mTabModel.isTabInTabGroup(tabs.get(3)));
                    Assert.assertEquals(
                            Arrays.asList(new Tab[] {tabs.get(1), tabs.get(2), tabs.get(3)}),
                            mTabModel.getRelatedTabList(tabs.get(1).getId()));
                });
    }

    /** Tests opening a specific closed {@link Tab} that was closed as part of a bulk closure. */
    @Test
    @MediumTest
    public void testOpenRecentlyClosedEntry_Tab_FromBulkClosure() {
        if (mTabModel == null) return;

        // Tab order is inverted in RecentlyClosedEntry as most recent comes first so log data in
        // reverse.
        final String[] urls =
                new String[] {getUrl(TEST_PAGE_C), getUrl(TEST_PAGE_B), getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[2], /* incognito= */ false);
        final Tab tabB = mActivityTestRule.loadUrlInNewTab(urls[1], /* incognito= */ false);
        final Tab tabC = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);

        final String[] titles = new String[3];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.mergeListOfTabsToGroup(
                            List.of(tabB),
                            tabA,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                    titles[2] = tabA.getTitle();
                    titles[1] = tabB.getTitle();
                    titles[0] = tabC.getTitle();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabA, tabB, tabC))
                                    .hideTabGroups(false)
                                    .build());
                    mTabModel.commitAllTabClosures();
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(1, tabCount);
        Assert.assertEquals(1, recentEntries.size());
        assertEntryIs(
                recentEntries.get(0),
                RecentlyClosedBulkEvent.class,
                new String[] {""},
                titles,
                urls);

        final RecentlyClosedBulkEvent event = (RecentlyClosedBulkEvent) recentEntries.get(0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Tab order is inverted as most recent comes first so pick the last tab to
                    // restore ==
                    // tabC.
                    mRecentlyClosedBridge.openRecentlyClosedEntry(
                            mTabModel, event.getTabs().get(0));
                });

        // 1. Blank tab
        // 2. Restored tabC
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(2, tabs.size());
        Assert.assertEquals(titles[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(1)));
        Assert.assertEquals(urls[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(1)).getSpec());
    }

    /** Tests opening a specific closed bulk closure. */
    @Test
    @MediumTest
    public void testOpenRecentlyClosedEntry_Bulk_FromBulkClosure() {
        if (mTabModel == null) return;

        // Tab order is inverted in RecentlyClosedEntry as most recent comes first so log data in
        // reverse.
        final String[] urls =
                new String[] {getUrl(TEST_PAGE_C), getUrl(TEST_PAGE_B), getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[2], /* incognito= */ false);
        final Tab tabB = mActivityTestRule.loadUrlInNewTab(urls[1], /* incognito= */ false);
        final Tab tabC = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);

        final String[] titles = new String[3];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.mergeListOfTabsToGroup(
                            List.of(tabB),
                            tabA,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                    mTabModel.setTabGroupTitle(tabA.getTabGroupId(), "Foo");
                    titles[2] = tabA.getTitle();
                    titles[1] = tabB.getTitle();
                    titles[0] = tabC.getTitle();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabA, tabB, tabC))
                                    .hideTabGroups(false)
                                    .build());
                    mTabModel.commitAllTabClosures();
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(1, tabCount);
        Assert.assertEquals(1, recentEntries.size());
        assertEntryIs(
                recentEntries.get(0),
                RecentlyClosedBulkEvent.class,
                new String[] {"Foo"},
                titles,
                urls);

        final RecentlyClosedBulkEvent event = (RecentlyClosedBulkEvent) recentEntries.get(0);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge.openRecentlyClosedEntry(mTabModel, event);
                });

        // 1. Blank tab
        // 2. Restored tabA
        // 3. Restored tabB
        // 4. Restored tabC
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(4, tabs.size());
        Assert.assertEquals(titles[2], ChromeTabUtils.getTitleOnUiThread(tabs.get(1)));
        Assert.assertEquals(urls[2], ChromeTabUtils.getUrlOnUiThread(tabs.get(1)).getSpec());
        Assert.assertEquals(titles[1], ChromeTabUtils.getTitleOnUiThread(tabs.get(2)));
        Assert.assertEquals(urls[1], ChromeTabUtils.getUrlOnUiThread(tabs.get(2)).getSpec());
        Assert.assertEquals(titles[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(3)));
        Assert.assertEquals(urls[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(3)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertEquals(
                            "Foo", mTabModel.getTabGroupTitle(tabs.get(1).getTabGroupId()));
                    Assert.assertEquals(
                            Arrays.asList(new Tab[] {tabs.get(1), tabs.get(2)}),
                            mTabModel.getRelatedTabList(tabs.get(1).getId()));
                    Assert.assertFalse(mTabModel.isTabInTabGroup(tabs.get(3)));
                });
    }

    /** Tests opening the most recent group closure. */
    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testOpenMostRecentlyClosedEntry_Group() {
        if (mTabModel == null) return;

        // Tab order is inverted in RecentlyClosedEntry as most recent comes first so log data in
        // reverse.
        final String[] groupUrls = new String[] {getUrl(TEST_PAGE_C), getUrl(TEST_PAGE_B)};
        final String[] url = new String[] {getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(url[0], /* incognito= */ false);
        final Tab tabB = mActivityTestRule.loadUrlInNewTab(groupUrls[1], /* incognito= */ false);
        final Tab tabC = mActivityTestRule.loadUrlInNewTab(groupUrls[0], /* incognito= */ false);

        final String[] groupTitles = new String[2];
        final String[] title = new String[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.mergeListOfTabsToGroup(
                            List.of(tabC),
                            tabB,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                    title[0] = tabA.getTitle();
                    groupTitles[1] = tabB.getTitle();
                    groupTitles[0] = tabC.getTitle();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabB, tabC))
                                    .hideTabGroups(false)
                                    .build());
                    closeTabs(TabClosureParams.closeTab(tabA).build());
                    mTabModel.commitTabClosure(tabB.getId());
                    mTabModel.commitTabClosure(tabA.getId());
                    mTabModel.commitTabClosure(tabC.getId());
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(1, tabCount);
        Assert.assertEquals(2, recentEntries.size());
        assertEntryIs(
                recentEntries.get(0),
                RecentlyClosedGroup.class,
                new String[] {""},
                groupTitles,
                groupUrls);
        assertEntryIs(recentEntries.get(1), RecentlyClosedTab.class, new String[0], title, url);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge.openMostRecentlyClosedEntry(mTabModel);
                });

        // 1. Blank tab
        // 2. Restored tabB
        // 3. Restored tabC
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(3, tabs.size());
        Assert.assertEquals(groupTitles[1], ChromeTabUtils.getTitleOnUiThread(tabs.get(1)));
        Assert.assertEquals(groupUrls[1], ChromeTabUtils.getUrlOnUiThread(tabs.get(1)).getSpec());
        Assert.assertEquals(groupTitles[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(2)));
        Assert.assertEquals(groupUrls[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(2)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(
                            TextUtils.isEmpty(
                                    mTabModel.getTabGroupTitle(tabs.get(1).getTabGroupId())));
                    Assert.assertTrue(mTabModel.isTabInTabGroup(tabs.get(1)));
                    Assert.assertEquals(
                            Arrays.asList(new Tab[] {tabs.get(1), tabs.get(2)}),
                            mTabModel.getRelatedTabList(tabs.get(1).getId()));
                });

        tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(3, tabCount);
        Assert.assertEquals(1, recentEntries.size());
        assertEntryIs(recentEntries.get(0), RecentlyClosedTab.class, new String[0], title, url);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge.openMostRecentlyClosedEntry(mTabModel);
                });

        // 1. Blank tab
        // 2. Restored tabB
        // 3. Restored tabC
        // 4. Restored tabA
        tabs.clear();
        tabs.addAll(getAllTabs());
        Assert.assertEquals(4, tabs.size());
        Assert.assertEquals(title[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(3)));
        Assert.assertEquals(url[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(3)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertFalse(mTabModel.isTabInTabGroup(tabs.get(3)));
                });
    }

    /** Tests opening the most recent group closure under UndoableTabClosureRework. */
    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testOpenMostRecentlyClosedEntry_Group_Rework() {
        if (mTabModel == null) return;

        // Tab order is inverted in RecentlyClosedEntry as most recent comes first so log data in
        // reverse.
        final String[] groupUrls = new String[] {getUrl(TEST_PAGE_C), getUrl(TEST_PAGE_B)};
        final String[] url = new String[] {getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(url[0], /* incognito= */ false);
        final Tab tabB = mActivityTestRule.loadUrlInNewTab(groupUrls[1], /* incognito= */ false);
        final Tab tabC = mActivityTestRule.loadUrlInNewTab(groupUrls[0], /* incognito= */ false);

        final String[] groupTitles = new String[2];
        final String[] title = new String[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.mergeListOfTabsToGroup(
                            List.of(tabC),
                            tabB,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                    title[0] = tabA.getTitle();
                    groupTitles[1] = tabB.getTitle();
                    groupTitles[0] = tabC.getTitle();
                    closeTabs(TabClosureParams.closeTab(tabA).build());
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabB, tabC))
                                    .hideTabGroups(false)
                                    .build());
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(1, tabCount);
        Assert.assertEquals(2, recentEntries.size());
        assertEntryIs(
                recentEntries.get(0),
                RecentlyClosedGroup.class,
                new String[] {""},
                groupTitles,
                groupUrls);
        assertEntryIs(recentEntries.get(1), RecentlyClosedTab.class, new String[0], title, url);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge.openMostRecentlyClosedEntry(mTabModel);
                });

        // 1. Blank tab
        // 2. Restored tabB
        // 3. Restored tabC
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(3, tabs.size());
        Assert.assertEquals(groupTitles[1], ChromeTabUtils.getTitleOnUiThread(tabs.get(1)));
        Assert.assertEquals(groupUrls[1], ChromeTabUtils.getUrlOnUiThread(tabs.get(1)).getSpec());
        Assert.assertEquals(groupTitles[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(2)));
        Assert.assertEquals(groupUrls[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(2)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(
                            TextUtils.isEmpty(
                                    mTabModel.getTabGroupTitle(tabs.get(1).getTabGroupId())));
                    Assert.assertTrue(mTabModel.isTabInTabGroup(tabs.get(1)));
                    Assert.assertEquals(
                            Arrays.asList(new Tab[] {tabs.get(1), tabs.get(2)}),
                            mTabModel.getRelatedTabList(tabs.get(1).getId()));
                });

        tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(3, tabCount);
        Assert.assertEquals(1, recentEntries.size());
        assertEntryIs(recentEntries.get(0), RecentlyClosedTab.class, new String[0], title, url);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge.openMostRecentlyClosedEntry(mTabModel);
                });

        // 1. Blank tab
        // 2. Restored tabA (restored at its original index 1)
        // 3. Restored tabB
        // 4. Restored tabC
        tabs.clear();
        tabs.addAll(getAllTabs());
        Assert.assertEquals(4, tabs.size());
        Assert.assertEquals(title[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(1)));
        Assert.assertEquals(url[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(1)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertFalse(mTabModel.isTabInTabGroup(tabs.get(1)));
                });
    }

    /** Tests opening the most recent bulk closure. */
    @Test
    @MediumTest
    public void testOpenMostRecentlyClosedEntry_Bulk() {
        if (mTabModel == null) return;

        // Tab order is inverted in RecentlyClosedEntry as most recent comes first so log data in
        // reverse.
        final String[] urls =
                new String[] {getUrl(TEST_PAGE_C), getUrl(TEST_PAGE_B), getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[2], /* incognito= */ false);
        final Tab tabB = mActivityTestRule.loadUrlInNewTab(urls[1], /* incognito= */ false);
        final Tab tabC = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);

        final String[] titles = new String[3];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.mergeListOfTabsToGroup(
                            List.of(tabB),
                            tabA,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                    titles[2] = tabA.getTitle();
                    titles[1] = tabB.getTitle();
                    titles[0] = tabC.getTitle();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabA, tabB, tabC))
                                    .hideTabGroups(false)
                                    .build());
                    mTabModel.commitAllTabClosures();
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(1, tabCount);
        Assert.assertEquals(1, recentEntries.size());
        assertEntryIs(
                recentEntries.get(0),
                RecentlyClosedBulkEvent.class,
                new String[] {""},
                titles,
                urls);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRecentlyClosedBridge.openMostRecentlyClosedEntry(mTabModel);
                });

        // 1. Blank tab
        // 2. Restored tabA
        // 3. Restored tabB
        // 4. Restored tabC
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(4, tabs.size());
        Assert.assertEquals(titles[2], ChromeTabUtils.getTitleOnUiThread(tabs.get(1)));
        Assert.assertEquals(urls[2], ChromeTabUtils.getUrlOnUiThread(tabs.get(1)).getSpec());
        Assert.assertEquals(titles[1], ChromeTabUtils.getTitleOnUiThread(tabs.get(2)));
        Assert.assertEquals(urls[1], ChromeTabUtils.getUrlOnUiThread(tabs.get(2)).getSpec());
        Assert.assertEquals(titles[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(3)));
        Assert.assertEquals(urls[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(3)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(mTabModel.isTabInTabGroup(tabs.get(1)));
                    Assert.assertTrue(
                            TextUtils.isEmpty(
                                    mTabModel.getTabGroupTitle(tabs.get(1).getTabGroupId())));
                    Assert.assertEquals(
                            Arrays.asList(new Tab[] {tabs.get(1), tabs.get(2)}),
                            mTabModel.getRelatedTabList(tabs.get(1).getId()));
                    Assert.assertFalse(mTabModel.isTabInTabGroup(tabs.get(3)));
                });
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testOpenMostRecentlyClosedEntry_Bulk_FlagOn_RestoresPinnedFromClosedTab() {
        final Tab[] restored = closePinnedAndUnpinnedTabsInBulkAndRestore();

        // Pinned state is read from each closed tab, so it round-trips.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue("Pinned tab restored unpinned.", restored[0].getIsPinned());
                    assertFalse("Unpinned tab restored pinned.", restored[1].getIsPinned());
                });
    }

    /**
     * Asserts the legacy (incorrect) result on purpose: it proves the fix is gated behind the
     * feature flag. With the flag off, saving the bulk closure reads pinned state from the live tab
     * model at the close wrapper's relative index. Both relative indices resolve to a pinned tab
     * (see the helper), so the unpinned closed tab is also restored pinned.
     */
    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testOpenMostRecentlyClosedEntry_Bulk_FlagOff_LegacyReadsLiveModelPinnedState() {
        final Tab[] restored = closePinnedAndUnpinnedTabsInBulkAndRestore();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(restored[0].getIsPinned());
                    assertTrue(restored[1].getIsPinned());
                });
    }

    /** Tests tabs are not saved when unrestorable. */
    @Test
    @MediumTest
    public void testNoRecentlyClosedEntry_FromBulkClosure_Unrestorable() {
        final String[] urls = new String[] {getUrl(TEST_PAGE_B), getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[1], /* incognito= */ false);
        final Tab tabB = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);

        final String[] titles = new String[2];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    titles[1] = tabA.getTitle();
                    titles[0] = tabB.getTitle();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabB, tabA))
                                    .allowUndo(false)
                                    .hideTabGroups(false)
                                    .saveToTabRestoreService(false)
                                    .build());
                    mTabModel.commitAllTabClosures();
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(1, tabCount);
        Assert.assertEquals(0, recentEntries.size());
    }

    /** Tests tab groups are not saved when unrestorable. */
    @Test
    @MediumTest
    public void testNoRecentlyClosedEntry_FromGroupClosure_Unrestorable() {
        if (mTabModel == null) return;

        final String[] urls = new String[] {getUrl(TEST_PAGE_B), getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[1], /* incognito= */ false);
        final Tab tabB = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);

        final String[] titles = new String[2];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.mergeListOfTabsToGroup(
                            List.of(tabB),
                            tabA,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                    titles[1] = tabA.getTitle();
                    titles[0] = tabB.getTitle();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabB, tabA))
                                    .allowUndo(false)
                                    .hideTabGroups(false)
                                    .saveToTabRestoreService(false)
                                    .build());
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(1, tabCount);
        Assert.assertEquals(0, recentEntries.size());
    }

    /** Tests closing a tab will be saved as a TAB session entry in tab restore service. */
    @Test
    @MediumTest
    // Cast via wildcard-typed intermediate List is checked by javac as unchecked.
    @SuppressWarnings("unchecked")
    public void testCloseTabSaveAsTabSessionRestoreEntry() {
        final String[] urls = new String[] {getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);

        final String[] titles = new String[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    titles[0] = tabA.getTitle();
                    closeTabs(TabClosureParams.closeTab(tabA).build());
                    mTabModel.commitTabClosure(tabA.getId());
                });
        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    recentEntries.addAll(
                            mRecentlyClosedBridge.getRecentlyClosedEntries(MAX_ENTRY_COUNT));
                });
        Assert.assertEquals(1, recentEntries.size());
        RecentlyClosedEntry recentEntry = recentEntries.get(0);
        // Verify recentEntry is from a TAB session entry returned by tab restore service.
        // Note: RecentlyClosedBridgeJni.getRecentlyClosedEntries returns a RecentlyClosedTab
        // instance for a session entry of type sessions::tab_restore::Type::TAB.
        Assert.assertTrue(RecentlyClosedTab.class.isInstance(recentEntry));
        final List<RecentlyClosedTab> recentTabs =
                (List<RecentlyClosedTab>) (List<? extends RecentlyClosedEntry>) recentEntries;
        Assert.assertEquals(1, recentTabs.size());
        assertTabsAre(recentTabs, titles, urls);
    }

    /** Tests closing all tabs will be saved as a WINDOW session entry in tab restore service. */
    @Test
    @MediumTest
    public void testCloseAllTabsSaveAsWindowSessionRestoreEntry() {
        // Tab order is inverted in RecentlyClosedEntry as most recent comes first so log data in
        // reverse.
        Tab tab0 = mActivityTestRule.getActivityTab();
        String url0 = ThreadUtils.runOnUiThreadBlocking(() -> tab0.getUrl().getSpec());
        final String[] urls = new String[] {getUrl(TEST_PAGE_B), getUrl(TEST_PAGE_A), url0};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[1], /* incognito= */ false);
        final Tab tabB = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);

        final String[] titles = new String[3];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // about:blank is saved as empty string.
                    titles[2] = "";
                    titles[1] = tabA.getTitle();
                    titles[0] = tabB.getTitle();
                    closeTabs(TabClosureParams.closeAllTabs().build());
                    mTabModel.commitAllTabClosures();
                });
        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    recentEntries.addAll(
                            mRecentlyClosedBridge.getRecentlyClosedEntries(MAX_ENTRY_COUNT));
                });
        Assert.assertEquals(1, recentEntries.size());
        RecentlyClosedEntry recentEntry = recentEntries.get(0);
        // Verify recentEntry is from a WINDOW session entry returned by tab restore service.
        // Note: RecentlyClosedBridgeJni.getRecentlyClosedEntries returns a RecentlyClosedBulkEvent
        // instance for a session entry of type sessions::tab_restore::Type::WINDOW.
        Assert.assertTrue(RecentlyClosedBulkEvent.class.isInstance(recentEntry));
        final RecentlyClosedBulkEvent event = (RecentlyClosedBulkEvent) recentEntry;
        final List<RecentlyClosedTab> recentTabs = event.getTabs();
        Assert.assertEquals(3, recentTabs.size());
        assertTabsAre(recentTabs, titles, urls);
    }

    /**
     * Tests closing multiple tabs will be saved as a WINDOW session entry in tab restore service.
     */
    @Test
    @MediumTest
    public void testCloseMultipleTabsSaveAsWindowSessionRestoreEntry() {
        // Tab order is inverted in RecentlyClosedEntry as most recent comes first so log data in
        // reverse.
        final String[] urls = new String[] {getUrl(TEST_PAGE_B), getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urls[1], /* incognito= */ false);
        final Tab tabB = mActivityTestRule.loadUrlInNewTab(urls[0], /* incognito= */ false);

        final String[] titles = new String[2];
        final int[] tabCountBeforeClosingTabs = new int[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    titles[1] = tabA.getTitle();
                    titles[0] = tabB.getTitle();
                    tabCountBeforeClosingTabs[0] = mTabModel.getCount();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabA, tabB))
                                    .hideTabGroups(false)
                                    .build());
                    mTabModel.commitAllTabClosures();
                });
        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        final int tabCountAfterClosingTabs = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(3, tabCountBeforeClosingTabs[0]);
        Assert.assertEquals(1, tabCountAfterClosingTabs);
        Assert.assertEquals(1, recentEntries.size());
        RecentlyClosedEntry recentEntry = recentEntries.get(0);
        // Verify recentEntry is from a WINDOW session entry returned by tab restore service.
        // Note: RecentlyClosedBridgeJni.getRecentlyClosedEntries returns a RecentlyClosedBulkEvent
        // instance for a session entry of type sessions::tab_restore::Type::WINDOW.
        Assert.assertTrue(RecentlyClosedBulkEvent.class.isInstance(recentEntry));
        final RecentlyClosedBulkEvent event = (RecentlyClosedBulkEvent) recentEntry;
        final List<RecentlyClosedTab> recentTabs = event.getTabs();
        Assert.assertEquals(2, recentTabs.size());
        assertTabsAre(recentTabs, titles, urls);
    }

    /** Tests opening the closed tab group when another group is pending closure. */
    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testOpenRecentlyClosedTabGroupEntryWhenHasPendingTabGroupClosure() {
        if (mTabModel == null) return;

        // Tab order is inverted in RecentlyClosedEntry as most recent comes first so log data in
        // reverse.
        final String[] group1Urls = new String[] {getUrl(TEST_PAGE_C), getUrl(TEST_PAGE_B)};
        final String[] group2Urls = new String[] {getUrl(TEST_PAGE_A)};
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(group2Urls[0], /* incognito= */ false);
        final Tab tabB = mActivityTestRule.loadUrlInNewTab(group1Urls[1], /* incognito= */ false);
        final Tab tabC = mActivityTestRule.loadUrlInNewTab(group1Urls[0], /* incognito= */ false);

        final String[] group1Titles = new String[2];
        final String[] group2Titles = new String[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.mergeListOfTabsToGroup(
                            List.of(tabC),
                            tabB,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                    mTabModel.setTabGroupTitle(tabB.getTabGroupId(), "Group 1");
                    mTabModel.createSingleTabGroup(tabA);
                    mTabModel.setTabGroupTitle(tabA.getTabGroupId(), "Group 2");
                    group2Titles[0] = tabA.getTitle();
                    group1Titles[1] = tabB.getTitle();
                    group1Titles[0] = tabC.getTitle();
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabB, tabC))
                                    .hideTabGroups(false)
                                    .build());
                    mTabModel.commitAllTabClosures();
                });
        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        int tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(2, tabCount);
        Assert.assertEquals(1, recentEntries.size());
        assertEntryIs(
                recentEntries.get(0),
                RecentlyClosedGroup.class,
                new String[] {"Group 1"},
                group1Titles,
                group1Urls);

        // Close Group 2 and restore Group 1.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tabA)).hideTabGroups(false).build());
                    mRecentlyClosedBridge.openMostRecentlyClosedEntry(mTabModel);
                });

        // 1. Blank tab
        // 2. Restored tabA (Group 2)
        final List<Tab> tabs = getAllTabs();
        Assert.assertEquals(2, tabs.size());
        Assert.assertEquals(group2Titles[0], ChromeTabUtils.getTitleOnUiThread(tabs.get(1)));
        Assert.assertEquals(group2Urls[0], ChromeTabUtils.getUrlOnUiThread(tabs.get(1)).getSpec());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertEquals(
                            "Group 2", mTabModel.getTabGroupTitle(tabs.get(1).getTabGroupId()));
                    Assert.assertTrue(mTabModel.isTabInTabGroup(tabs.get(1)));
                });
        tabCount = getRecentEntriesAndReturnActiveTabCount(recentEntries);
        Assert.assertEquals(2, tabCount);
        Assert.assertEquals(1, recentEntries.size());
        assertEntryIs(
                recentEntries.get(0),
                RecentlyClosedGroup.class,
                new String[] {"Group 1"},
                group1Titles,
                group1Urls);
    }

    // TODO(crbug.com/40218713): Add a test a case where bulk closures remain in the native service,
    // but the flag state is flipped.

    /**
     * Proves that a bulk closure with markers is fully restored into the requested placement
     * indices, and that a second call with the same entry id returns an empty array.
     */
    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testRestoreForUndo_Bulk_RestoresByMarkerAndConsumesEntry() {
        final String urlA = getUrl(TEST_PAGE_A);
        final String urlB = getUrl(TEST_PAGE_B);
        final String urlC = getUrl(TEST_PAGE_C);

        final Tab activeTab = mActivityTestRule.getActivityTab();
        final Tab tab1 = mActivityTestRule.loadUrlInNewTab(urlA, /* incognito= */ false);
        final Tab tab2 = mActivityTestRule.loadUrlInNewTab(urlB, /* incognito= */ false);
        final Tab tab3 = mActivityTestRule.loadUrlInNewTab(urlC, /* incognito= */ false);

        final int id1 = tab1.getId();
        final int id2 = tab2.getId();
        final int id3 = tab3.getId();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.pinTab(id1, /* showUngroupDialog= */ false);
                    mTabModel.pinTab(id3, /* showUngroupDialog= */ false);
                    assertEquals(0, mTabModel.indexOf(tab1));
                    assertEquals(1, mTabModel.indexOf(tab3));
                    assertEquals(2, mTabModel.indexOf(activeTab));
                    assertEquals(3, mTabModel.indexOf(tab2));
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tab1, tab2, tab3))
                                    .allowUndo(false)
                                    .build());
                });

        final List<RecentlyClosedEntry> entries = new ArrayList<>();
        getRecentEntriesAndReturnActiveTabCount(entries);
        assertEquals(1, entries.size());

        final RecentlyClosedBulkEvent event = (RecentlyClosedBulkEvent) entries.get(0);
        final int entryId = event.getSessionId();

        final int[] tabIds = new int[] {id1, id2, id3};
        final int[] indices = new int[] {0, 3, 1};
        final boolean[] pinned = new boolean[] {true, false, true};

        final int[][] result = new int[1][];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    result[0] =
                            mRecentlyClosedBridge.restoreForUndo(
                                    mTabModel, entryId, tabIds, indices, pinned);
                });

        assertEquals(3, result[0].length);
        assertNotEquals(-1, result[0][0]);
        assertNotEquals(-1, result[0][1]);
        assertNotEquals(-1, result[0][2]);

        final List<Tab> tabs = getAllTabs();
        Tab restored1 = findTabWithUrl(tabs, urlA);
        Tab restored2 = findTabWithUrl(tabs, urlB);
        Tab restored3 = findTabWithUrl(tabs, urlC);

        assertEquals(result[0][0], restored1.getId());
        assertEquals(result[0][1], restored2.getId());
        assertEquals(result[0][2], restored3.getId());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(0, mTabModel.indexOf(restored1));
                    assertEquals(3, mTabModel.indexOf(restored2));
                    assertEquals(1, mTabModel.indexOf(restored3));
                    assertEquals(2, mTabModel.indexOf(activeTab));

                    assertTrue(restored1.getIsPinned());
                    assertFalse(restored2.getIsPinned());
                    assertTrue(restored3.getIsPinned());
                });

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(activeTab, mTabModelSelector.getCurrentTab());
                });

        entries.clear();
        getRecentEntriesAndReturnActiveTabCount(entries);
        assertEquals(0, entries.size());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    int[] emptyResult =
                            mRecentlyClosedBridge.restoreForUndo(
                                    mTabModel, entryId, tabIds, indices, pinned);
                    assertEquals(0, emptyResult.length);
                });
    }

    /** Proves that an invalid entry id returns an empty array. */
    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testRestoreForUndo_MissingKey_EmptyArray() {
        final int[] tabIds = new int[] {123};
        final int[] indices = new int[] {1};
        final boolean[] pinned = new boolean[] {false};
        final int[] tabCount = new int[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tabCount[0] = mTabModel.getCount();
                    int[] result =
                            mRecentlyClosedBridge.restoreForUndo(
                                    mTabModel, 999999, tabIds, indices, pinned);
                    assertEquals(0, result.length);
                    assertEquals(tabCount[0], mTabModel.getCount());
                });
    }

    /**
     * Proves that if a tab was dropped at save time, its placement index receives -1 while others
     * are placed.
     */
    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testRestoreForUndo_DroppedTabAtSave_PlacementIndexMinusOneOthersPlaced() {
        final Tab keepAlive1 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_B), /* incognito= */ false);
        // Tab with an empty URL has no valid URL to save, so HistoricalTabSaver drops it at save
        // time.
        final Tab droppedTab =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                mActivity
                                        .getTabCreator(/* incognito= */ false)
                                        .launchUrl("", TabLaunchType.FROM_SYNC_BACKGROUND));
        final String urlA = getUrl(TEST_PAGE_A);
        final Tab tab1 = mActivityTestRule.loadUrlInNewTab(urlA, /* incognito= */ false);
        final Tab keepAlive2 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_C), /* incognito= */ false);

        final int idDropped = droppedTab.getId();
        final int id1 = tab1.getId();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(droppedTab, tab1))
                                    .allowUndo(false)
                                    .build());
                });

        final List<RecentlyClosedEntry> entries = new ArrayList<>();
        getRecentEntriesAndReturnActiveTabCount(entries);
        assertEquals(1, entries.size());

        assertTrue(entries.get(0) instanceof RecentlyClosedTab);
        final RecentlyClosedTab event = (RecentlyClosedTab) entries.get(0);
        final int entryId = event.getSessionId();

        final int[] tabIds = new int[] {idDropped, id1};
        final int[] indices = new int[] {1, 2};
        final boolean[] pinned = new boolean[] {false, false};

        final int[][] result = new int[1][];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    result[0] =
                            mRecentlyClosedBridge.restoreForUndo(
                                    mTabModel, entryId, tabIds, indices, pinned);
                });

        assertEquals(2, result[0].length);
        assertEquals(-1, result[0][0]);
        assertNotEquals(-1, result[0][1]);

        final List<Tab> tabs = getAllTabs();
        Tab restored1 = findTabWithUrl(tabs, urlA);

        assertEquals(result[0][1], restored1.getId());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(1, mTabModel.indexOf(keepAlive1));
                    assertEquals(2, mTabModel.indexOf(restored1));
                    assertEquals(3, mTabModel.indexOf(keepAlive2));
                });
    }

    /**
     * Proves that tabs are placed in their own placement indices even if restored in a different
     * order.
     */
    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testRestoreForUndo_PermutedOrder_LandsInOwnPlacementIndex() {
        final Tab keepAliveTab =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_C), /* incognito= */ false);
        final Tab tab1 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_A), /* incognito= */ false);
        final Tab tab2 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_B), /* incognito= */ false);

        final int id1 = tab1.getId();
        final int id2 = tab2.getId();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tab1, tab2))
                                    .allowUndo(false)
                                    .build());
                });

        final List<RecentlyClosedEntry> entries = new ArrayList<>();
        getRecentEntriesAndReturnActiveTabCount(entries);
        assertEquals(1, entries.size());

        final RecentlyClosedBulkEvent event = (RecentlyClosedBulkEvent) entries.get(0);
        final int entryId = event.getSessionId();

        final int[] tabIds = new int[] {id2, id1};
        final int[] indices = new int[] {3, 1};
        final boolean[] pinned = new boolean[] {false, false};

        final int[][] result = new int[1][];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    result[0] =
                            mRecentlyClosedBridge.restoreForUndo(
                                    mTabModel, entryId, tabIds, indices, pinned);
                });

        assertEquals(2, result[0].length);
        assertNotEquals(-1, result[0][0]);
        assertNotEquals(-1, result[0][1]);

        final List<Tab> tabs = getAllTabs();
        Tab restored2 = findTabWithUrl(tabs, getUrl(TEST_PAGE_B));
        Tab restored1 = findTabWithUrl(tabs, getUrl(TEST_PAGE_A));

        assertEquals(result[0][0], restored2.getId());
        assertEquals(result[0][1], restored1.getId());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(3, mTabModel.indexOf(restored2));
                    assertEquals(1, mTabModel.indexOf(restored1));
                });
    }

    /**
     * Proves that if an old tab ID in the placement request is not found in the restored entry, the
     * tabs are appended to the model instead of placed, and the returned array contains -1 for the
     * missing IDs.
     */
    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testRestoreForUndo_UnknownOldIdInPlacement_AppendedPlacementIndicesMinusOne() {
        final Tab keepAliveTab =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_C), /* incognito= */ false);
        final Tab tab1 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_A), /* incognito= */ false);
        final Tab tab2 =
                mActivityTestRule.loadUrlInNewTab(getUrl(TEST_PAGE_B), /* incognito= */ false);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    closeTabs(
                            TabClosureParams.closeTabs(List.of(tab1, tab2))
                                    .allowUndo(false)
                                    .build());
                });

        final List<RecentlyClosedEntry> entries = new ArrayList<>();
        getRecentEntriesAndReturnActiveTabCount(entries);
        assertEquals(1, entries.size());

        final RecentlyClosedBulkEvent event = (RecentlyClosedBulkEvent) entries.get(0);
        final int entryId = event.getSessionId();

        final int[] tabIds = new int[] {999, 888};
        final int[] indices = new int[] {1, 2};
        final boolean[] pinned = new boolean[] {true, true};

        final int[][] result = new int[1][];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    result[0] =
                            mRecentlyClosedBridge.restoreForUndo(
                                    mTabModel, entryId, tabIds, indices, pinned);
                });

        assertEquals(2, result[0].length);
        assertEquals(-1, result[0][0]);
        assertEquals(-1, result[0][1]);

        final List<Tab> tabs = getAllTabs();
        Tab restoredA = findTabWithUrl(tabs, getUrl(TEST_PAGE_A));
        Tab restoredB = findTabWithUrl(tabs, getUrl(TEST_PAGE_B));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(restoredA.getIsPinned());
                    assertFalse(restoredB.getIsPinned());

                    int indexA = mTabModel.indexOf(restoredA);
                    int indexB = mTabModel.indexOf(restoredB);
                    assertTrue(indexA >= tabs.size() - 2);
                    assertTrue(indexB >= tabs.size() - 2);
                });
    }

    private String getUrl(String relativeUrl) {
        return mActivityTestRule.getTestServer().getURL(relativeUrl);
    }

    private Tab freezeTab(Tab tab) {
        Tab[] frozen = new Tab[1];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabState state = TabStateExtractor.from(tab);
                    closeTabs(TabClosureParams.closeTab(tab).allowUndo(false).build());
                    frozen[0] =
                            mActivity
                                    .getCurrentTabCreator()
                                    .createFrozenTab(
                                            state, tab.getId(), 1, TabLaunchType.FROM_RESTORE);
                });
        return frozen[0];
    }

    private void assertTabsAre(List<RecentlyClosedTab> tabs, String[] titles, String[] urls) {
        assertThat(titles.length).isEqualTo(urls.length);
        Assert.assertEquals("Unexpected number of tabs.", titles.length, tabs.size());
        for (int i = 0; i < titles.length; i++) {
            Assert.assertEquals("Tab " + i + " title mismatch.", titles[i], tabs.get(i).getTitle());
            Assert.assertEquals(
                    "Tab " + i + " url mismatch.", urls[i], tabs.get(i).getUrl().getSpec());
        }
    }

    private void assertEntryIs(
            RecentlyClosedEntry entry,
            Class<? extends RecentlyClosedEntry> cls,
            String[] groupTitles,
            String[] titles,
            String[] urls) {
        assertThat(titles.length).isEqualTo(urls.length);
        Assert.assertTrue(
                "Entry was " + entry.getClass() + " wanted " + cls, cls.isInstance(entry));

        if (cls == RecentlyClosedTab.class) {
            assertThat(groupTitles.length).isEqualTo(0);
            assertThat(titles.length).isEqualTo(1);
            RecentlyClosedTab tab = (RecentlyClosedTab) entry;
            assertTabsAre(Collections.singletonList(tab), titles, urls);
            return;
        }
        if (cls == RecentlyClosedGroup.class) {
            assertThat(groupTitles.length).isEqualTo(1);
            RecentlyClosedGroup group = (RecentlyClosedGroup) entry;
            Assert.assertEquals(groupTitles[0], group.getTitle());
            assertTabsAre(group.getTabs(), titles, urls);
            return;
        }

        RecentlyClosedBulkEvent event = (RecentlyClosedBulkEvent) entry;
        final List<String> expectedTitles = Arrays.asList(groupTitles);
        final List<String> actualTitles = new ArrayList<>(event.getTabGroupIdToTitleMap().values());
        Assert.assertEquals(expectedTitles.size(), actualTitles.size());
        Assert.assertTrue(
                expectedTitles.containsAll(actualTitles)
                        && actualTitles.containsAll(expectedTitles));
        assertTabsAre(event.getTabs(), titles, urls);
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testOpenRecentlyClosedTab_CommitsPendingClosures() {
        final String urlA = getUrl(TEST_PAGE_A);
        final String urlB = getUrl(TEST_PAGE_B);
        final Tab tabA = mActivityTestRule.loadUrlInNewTab(urlA, /* incognito= */ false);
        final Tab tabB = mActivityTestRule.loadUrlInNewTab(urlB, /* incognito= */ false);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Close tabB without undo so it goes to recently closed.
                    closeTabs(TabClosureParams.closeTab(tabB).allowUndo(false).build());
                    // Close tabA with undo so it is pending.
                    closeTabs(TabClosureParams.closeTab(tabA).allowUndo(true).build());
                });

        // Verify tabA closure is pending.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(mTabModel.isClosurePending(tabA.getId()));
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    recentEntries.addAll(
                            mRecentlyClosedBridge.getRecentlyClosedEntries(MAX_ENTRY_COUNT));
                });

        RecentlyClosedTab recentTabB = null;
        for (RecentlyClosedEntry entry : recentEntries) {
            if (entry instanceof RecentlyClosedTab) {
                RecentlyClosedTab rt = (RecentlyClosedTab) entry;
                if (rt.getUrl().getSpec().equals(urlB)) {
                    recentTabB = rt;
                    break;
                }
            }
        }
        Assert.assertNotNull(recentTabB);
        final RecentlyClosedTab finalRecentTabB = recentTabB;

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Restore tabB. This should commit tabA's closure.
                    mRecentlyClosedBridge.openRecentlyClosedTab(
                            mTabModel, finalRecentTabB, WindowOpenDisposition.NEW_FOREGROUND_TAB);
                });

        // Verify tabA closure is no longer pending (it was committed).
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertFalse(mTabModel.isClosurePending(tabA.getId()));
                });
    }

    private List<Tab> getAllTabs() {
        final List<Tab> list = new ArrayList<>();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    for (int i = 0; i < mTabModel.getCount(); i++) {
                        list.add(mTabModel.getTabAt(i));
                    }
                });
        return list;
    }

    private int getRecentEntriesAndReturnActiveTabCount(final List<RecentlyClosedEntry> entries) {
        final int[] tabCount = new int[1];
        entries.clear();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    entries.addAll(mRecentlyClosedBridge.getRecentlyClosedEntries(MAX_ENTRY_COUNT));
                    tabCount[0] = mTabModel.getCount();
                });
        return tabCount[0];
    }

    private void restartActivity() {
        ThreadUtils.runOnUiThreadBlocking(mActivity::saveState);
        mActivityTestRule.recreateActivity();
        mActivity = mActivityTestRule.getActivity();
        mTabModelSelector = mActivity.getTabModelSelectorSupplier().get();
        CriteriaHelper.pollUiThread(mTabModelSelector::isTabStateInitialized);
        mTabModel = mTabModelSelector.getModel(false);
        mTabModel = mTabModelSelector.getModel(false);
    }

    private void closeTabs(TabClosureParams params) {
        mTabModel.getTabRemover().closeTabs(params, /* allowDialog= */ false);
    }

    /**
     * Arranges the model as [P1, P2, P3, Blank, U4] (P = pinned, U = unpinned), closes [P3, U4]
     * together so they are saved as a bulk closure through AndroidLiveTabContextCloseWrapper, then
     * restores that entry.
     *
     * <p>The wrapper's relative indices are 0 (P3) and 1 (U4). The legacy code reads pinned state
     * from the live model at those indices instead of from the closed tabs. Live index 1 is the
     * pinned P2 whether the closed tabs are still in the model ([P1, P2, P3, Blank, U4]) or already
     * removed ([P1, P2, Blank]), so the legacy read always saves U4 as pinned.
     *
     * @return The restored copies of P3 and U4, in that order.
     */
    private Tab[] closePinnedAndUnpinnedTabsInBulkAndRestore() {
        final String urlA = getUrl(TEST_PAGE_A);
        final String urlB = getUrl(TEST_PAGE_B);
        final String urlC = getUrl(TEST_PAGE_C);
        final Tab blankTab = mActivityTestRule.getActivityTab();
        final Tab pinned1 = mActivityTestRule.loadUrlInNewTab(urlA, /* incognito= */ false);
        final Tab pinned2 = mActivityTestRule.loadUrlInNewTab(urlB, /* incognito= */ false);
        final Tab pinned3 = mActivityTestRule.loadUrlInNewTab(urlC, /* incognito= */ false);
        final Tab unpinned4 = mActivityTestRule.loadUrlInNewTab(urlA, /* incognito= */ false);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabModel.pinTab(pinned1.getId(), /* showUngroupDialog= */ false);
                    mTabModel.pinTab(pinned2.getId(), /* showUngroupDialog= */ false);
                    mTabModel.pinTab(pinned3.getId(), /* showUngroupDialog= */ false);
                });
        assertEquals(List.of(pinned1, pinned2, pinned3, blankTab, unpinned4), getAllTabs());

        // Tab order is inverted in RecentlyClosedEntry as most recent comes first.
        final String[] urls = new String[] {urlA, urlC};
        final String[] titles = new String[2];
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    titles[0] = unpinned4.getTitle();
                    titles[1] = pinned3.getTitle();
                    closeTabs(TabClosureParams.closeTabs(List.of(pinned3, unpinned4)).build());
                    mTabModel.commitAllTabClosures();
                });

        final List<RecentlyClosedEntry> recentEntries = new ArrayList<>();
        assertEquals(3, getRecentEntriesAndReturnActiveTabCount(recentEntries));
        assertEquals(1, recentEntries.size());
        assertEntryIs(
                recentEntries.get(0), RecentlyClosedBulkEvent.class, new String[0], titles, urls);

        ThreadUtils.runOnUiThreadBlocking(
                () -> mRecentlyClosedBridge.openMostRecentlyClosedEntry(mTabModel));

        final List<Tab> restoredTabs = getAllTabs();
        assertEquals(5, restoredTabs.size());
        restoredTabs.removeAll(List.of(pinned1, pinned2, blankTab));
        assertEquals(2, restoredTabs.size());
        return new Tab[] {findTabWithUrl(restoredTabs, urlC), findTabWithUrl(restoredTabs, urlA)};
    }

    private Tab findTabWithUrl(List<Tab> tabs, String url) {
        for (Tab tab : tabs) {
            if (url.equals(ChromeTabUtils.getUrlOnUiThread(tab).getSpec())) return tab;
        }
        throw new AssertionError("No tab with url " + url + " in " + tabsToString(tabs));
    }

    private String tabsToString(List<Tab> tabs) {
        StringBuilder builder = new StringBuilder();
        builder.append("[");
        for (Tab tab : tabs) {
            builder.append("Tab id: ");
            builder.append(tab.getId());
            builder.append(" url: ");
            builder.append(tab.getUrl().getSpec());
            builder.append(", ");
        }
        builder.append("]");
        return builder.toString();
    }
}
