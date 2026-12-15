// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import androidx.test.filters.MediumTest;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabLayout;
import org.chromium.components.split_tabs.SplitTabVisualData;

import java.util.List;

/** Integration tests for {@link TabModelUtils}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add(ChromeSwitches.DISABLE_STARTUP_PROMOS)
@EnableFeatures({ChromeFeatureList.ENABLE_ANDROID_SPLIT_VIEW})
@Batch(Batch.PER_CLASS)
public class TabModelUtilsTest {
    private static final SplitTabVisualData TEST_SPLIT_TAB_VISUAL_DATA =
            new SplitTabVisualData(
                    SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);

    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    private WebPageStation mInitialPageStation;
    private TabModelSelector mTabModelSelector;
    private TabModel mRegularModel;

    @Before
    public void setUp() {
        mInitialPageStation = mActivityTestRule.startOnBlankPage();
        mTabModelSelector = mActivityTestRule.getActivity().getTabModelSelector();
        mRegularModel = mTabModelSelector.getModel(/* incognito= */ false);
    }

    @Test
    @MediumTest
    public void testGetTabWithForegroundPartners() {
        // Arrange: create a foreground Split View (tab0, tab1) and a background tab (tab2).
        Tab tab0 = mInitialPageStation.getTab();
        RegularNewTabPageStation page1 = mInitialPageStation.openNewTabFast();
        Tab tab1 = page1.getTab();
        Tab tab2 = page1.openNewTabFast().getTab();
        assertNotNull(createSplit(mRegularModel, List.of(tab0, tab1)));
        selectTab(mRegularModel, tab0);

        // Act & Assert: foreground Split View panes, background tab, and null selector.
        List<Tab> tab0WithPartners = getTabWithForegroundPartners(tab0, mTabModelSelector);
        assertEquals(List.of(tab0, tab1), tab0WithPartners);
        assertThrows(UnsupportedOperationException.class, tab0WithPartners::clear);
        assertEquals(List.of(tab0, tab1), getTabWithForegroundPartners(tab1, mTabModelSelector));
        assertEquals(List.of(tab2), getTabWithForegroundPartners(tab2, mTabModelSelector));
        assertEquals(List.of(tab0), getTabWithForegroundPartners(tab0, /* selector= */ null));

        // Arrange: close tab0.
        closeTab(mRegularModel, tab0);
        assertTrue(isTabDestroyed(tab0));

        // Act & Assert: a detached/closed tab returns only itself.
        assertEquals(List.of(tab0), getTabWithForegroundPartners(tab0, mTabModelSelector));
    }

    @Test
    @MediumTest
    public void testShowAndHideForegroundTabs() {
        // Arrange: create a foreground Split View (tab0, tab1).
        Tab tab0 = mInitialPageStation.getTab();
        Tab tab1 = mInitialPageStation.openNewTabFast().getTab();
        assertNotNull(createSplit(mRegularModel, List.of(tab0, tab1)));
        assertFalse(isTabHidden(tab0));
        assertFalse(isTabHidden(tab1));

        var observer0 = new CountingTabObserver();
        var observer1 = new CountingTabObserver();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab0.addObserver(observer0);
                    tab1.addObserver(observer1);
                });

        try {
            // Act & Assert: showing while already visible is a no-op.
            showForegroundTabs();
            assertEquals(0, observer0.mShownCount);
            assertEquals(0, observer1.mShownCount);

            // Act & Assert: hiding hides both panes once; hiding again is a no-op.
            hideForegroundTabs();
            assertTrue(isTabHidden(tab0));
            assertTrue(isTabHidden(tab1));
            assertEquals(1, observer0.mHiddenCount);
            assertEquals(1, observer1.mHiddenCount);

            hideForegroundTabs();
            assertEquals(1, observer0.mHiddenCount);
            assertEquals(1, observer1.mHiddenCount);

            // Act & Assert: showing shows both panes once.
            showForegroundTabs();
            assertFalse(isTabHidden(tab0));
            assertFalse(isTabHidden(tab1));
            assertEquals(1, observer0.mShownCount);
            assertEquals(1, observer1.mShownCount);
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        tab0.removeObserver(observer0);
                        tab1.removeObserver(observer1);
                    });
        }
    }

    @Test
    @MediumTest
    public void testShowAndHideTabWithForegroundPartners() {
        // Arrange: create a foreground Split View (tab0, tab1) and a closed/destroyed tab.
        Tab tab0 = mInitialPageStation.getTab();
        RegularNewTabPageStation page1 = mInitialPageStation.openNewTabFast();
        Tab tab1 = page1.getTab();
        Tab closedTab = page1.openNewTabFast().getTab();
        assertNotNull(createSplit(mRegularModel, List.of(tab0, tab1)));
        closeTab(mRegularModel, closedTab);
        assertTrue(isTabDestroyed(closedTab));
        assertFalse(isTabHidden(tab0));
        assertFalse(isTabHidden(tab1));

        // Act & Assert: hiding via one pane hides both panes.
        hideTabWithForegroundPartners(tab0);
        assertTrue(isTabHidden(tab0));
        assertTrue(isTabHidden(tab1));

        // Act & Assert: showing via the other pane shows both panes.
        showTabWithForegroundPartners(tab1);
        assertFalse(isTabHidden(tab0));
        assertFalse(isTabHidden(tab1));

        // Act & Assert: destroyed tabs are skipped safely without affecting foreground panes.
        showTabWithForegroundPartners(closedTab);
        hideTabWithForegroundPartners(closedTab);
        assertTrue(isTabDestroyed(closedTab));
        assertFalse(isTabHidden(tab0));
        assertFalse(isTabHidden(tab1));
    }

    private static List<Tab> getTabWithForegroundPartners(
            Tab tab, @Nullable TabModelSelector selector) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> TabModelUtils.getTabWithForegroundPartners(tab, selector));
    }

    private void showForegroundTabs() {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        TabModelUtils.showForegroundTabs(
                                mTabModelSelector, TabSelectionType.FROM_USER));
    }

    private void hideForegroundTabs() {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        TabModelUtils.hideForegroundTabs(
                                mTabModelSelector, TabHidingType.ACTIVITY_HIDDEN));
    }

    private void showTabWithForegroundPartners(Tab tab) {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        TabModelUtils.showTabWithForegroundPartners(
                                tab, mTabModelSelector, TabSelectionType.FROM_USER));
    }

    private void hideTabWithForegroundPartners(Tab tab) {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        TabModelUtils.hideTabWithForegroundPartners(
                                tab, mTabModelSelector, TabHidingType.ACTIVITY_HIDDEN));
    }

    private static SplitTabId createSplit(TabModel model, List<Tab> tabs) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> model.createSplit(tabs, TEST_SPLIT_TAB_VISUAL_DATA));
    }

    private static void selectTab(TabModel model, Tab tab) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> model.setIndex(model.indexOf(tab), TabSelectionType.FROM_USER));
    }

    private static void closeTab(TabModel model, Tab tab) {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        model.getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTab(tab).allowUndo(false).build(),
                                        /* allowDialog= */ false));
    }

    private static boolean isTabHidden(Tab tab) {
        return ThreadUtils.runOnUiThreadBlocking(tab::isHidden);
    }

    private static boolean isTabDestroyed(Tab tab) {
        return ThreadUtils.runOnUiThreadBlocking(tab::isDestroyed);
    }

    private static final class CountingTabObserver implements TabObserver {
        int mShownCount;
        int mHiddenCount;

        @Override
        public void onShown(Tab tab, @TabSelectionType int type) {
            mShownCount++;
        }

        @Override
        public void onHidden(Tab tab, @TabHidingType int type) {
            mHiddenCount++;
        }
    }
}
