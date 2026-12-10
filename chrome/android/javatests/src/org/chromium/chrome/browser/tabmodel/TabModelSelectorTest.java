// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import androidx.test.filters.MediumTest;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageStation;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabLayout;
import org.chromium.components.split_tabs.SplitTabVisualData;

import java.util.Collections;
import java.util.List;

/** Integration tests for {@link TabModelSelector}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add(ChromeSwitches.DISABLE_STARTUP_PROMOS)
@EnableFeatures({ChromeFeatureList.ENABLE_ANDROID_SPLIT_VIEW})
@Batch(Batch.PER_CLASS)
public class TabModelSelectorTest {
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
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testForegroundTabsSupplier_SwitchBetweenRegularAndIncognito() {
        // Arrange: create a Split View in regular and incognito models within the same selector.
        Tab tab0 = mInitialPageStation.getTab();
        RegularNewTabPageStation regularPage1 = mInitialPageStation.openNewTabFast();
        Tab tab1 = regularPage1.getTab();

        TabModel incognitoModel = mTabModelSelector.getModel(/* incognito= */ true);
        IncognitoNewTabPageStation incognitoPage0 = regularPage1.openNewIncognitoTabFast();
        Tab incognitoTab0 = incognitoPage0.getTab();
        IncognitoNewTabPageStation incognitoPage1 = incognitoPage0.openNewIncognitoTabFast();
        Tab incognitoTab1 = incognitoPage1.getTab();
        SplitTabId incognitoSplitId =
                createSplit(incognitoModel, List.of(incognitoTab0, incognitoTab1));
        assertNotNull(incognitoSplitId);
        selectTab(incognitoModel, incognitoTab1);

        selectModel(/* incognito= */ false);
        SplitTabId regularSplitId = createSplit(mRegularModel, List.of(tab0, tab1));
        assertNotNull(regularSplitId);
        selectTab(mRegularModel, tab0);
        assertEquals(List.of(tab0, tab1), getForegroundTabs());

        // Act & Assert: switch to incognito, then back to regular.
        selectModel(/* incognito= */ true);
        assertEquals(List.of(incognitoTab0, incognitoTab1), getForegroundTabs());

        selectModel(/* incognito= */ false);
        assertEquals(List.of(tab0, tab1), getForegroundTabs());
    }

    @Test
    @MediumTest
    public void testSplitViewVisibility_SwitchBetweenStandaloneTabAndSplitView() {
        // Arrange: keep tab0 active and create a Split View on background tabs (tab1, tab2).
        Tab tab0 = mInitialPageStation.getTab();
        RegularNewTabPageStation page1 = mInitialPageStation.openNewTabFast();
        Tab tab1 = page1.getTab();
        RegularNewTabPageStation page2 = page1.openNewTabFast();
        Tab tab2 = page2.getTab();
        selectTab(mRegularModel, tab0);
        assertNotNull(createSplit(mRegularModel, List.of(tab1, tab2)));
        assertFalse(isTabHidden(tab0));
        assertTrue(isTabHidden(tab1));
        assertTrue(isTabHidden(tab2));
        assertEquals(tab0, getCurrentTab());
        assertEquals(List.of(tab0), getForegroundTabs());

        var observer0 = new TestTabObserver();
        var observer1 = new TestTabObserver();
        var observer2 = new TestTabObserver();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab0.addObserver(observer0);
                    tab1.addObserver(observer1);
                    tab2.addObserver(observer2);
                });

        // Act & Assert: switch from standalone tab0 to Split View (tab1, tab2).
        selectTab(mRegularModel, tab1);
        assertTrue(isTabHidden(tab0));
        assertFalse(isTabHidden(tab1));
        assertFalse(isTabHidden(tab2));
        assertEquals(0, observer0.mShownCount);
        assertEquals(1, observer0.mHiddenCount);
        assertEquals(1, observer1.mShownCount);
        assertEquals(0, observer1.mHiddenCount);
        assertEquals(1, observer2.mShownCount);
        assertEquals(0, observer2.mHiddenCount);
        assertEquals(tab1, getCurrentTab());
        assertEquals(List.of(tab1, tab2), getForegroundTabs());

        // Act & Assert: switch focus within Split View (tab1 -> tab2) without hide/show flicker.
        observer0.reset();
        observer1.reset();
        observer2.reset();
        selectTab(mRegularModel, tab2);
        assertTrue(isTabHidden(tab0));
        assertFalse(isTabHidden(tab1));
        assertFalse(isTabHidden(tab2));
        assertEquals(0, observer1.mShownCount);
        assertEquals(0, observer1.mHiddenCount);
        assertEquals(0, observer2.mShownCount);
        assertEquals(0, observer2.mHiddenCount);
        assertEquals(tab2, getCurrentTab());
        assertEquals(List.of(tab1, tab2), getForegroundTabs());

        // Act & Assert: switch from Split View (tab1, tab2) back to standalone tab0.
        selectTab(mRegularModel, tab0);
        assertFalse(isTabHidden(tab0));
        assertTrue(isTabHidden(tab1));
        assertTrue(isTabHidden(tab2));
        assertEquals(1, observer0.mShownCount);
        assertEquals(0, observer0.mHiddenCount);
        assertEquals(0, observer1.mShownCount);
        assertEquals(1, observer1.mHiddenCount);
        assertEquals(0, observer2.mShownCount);
        assertEquals(1, observer2.mHiddenCount);
        assertEquals(tab0, getCurrentTab());
        assertEquals(List.of(tab0), getForegroundTabs());

        // Cleanup: remove attached observers.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab0.removeObserver(observer0);
                    tab1.removeObserver(observer1);
                    tab2.removeObserver(observer2);
                });
    }

    @Test
    @MediumTest
    public void testSplitViewVisibility_SwitchBetweenSplitViews() {
        // Arrange: create Split Views (tab0, tab1) and (tab2, tab3), with (tab0, tab1) visible.
        Tab tab0 = mInitialPageStation.getTab();
        RegularNewTabPageStation page1 = mInitialPageStation.openNewTabFast();
        Tab tab1 = page1.getTab();
        RegularNewTabPageStation page2 = page1.openNewTabFast();
        Tab tab2 = page2.getTab();
        RegularNewTabPageStation page3 = page2.openNewTabFast();
        Tab tab3 = page3.getTab();
        assertNotNull(createSplit(mRegularModel, List.of(tab0, tab1)));
        assertNotNull(createSplit(mRegularModel, List.of(tab2, tab3)));
        selectTab(mRegularModel, tab0);
        assertFalse(isTabHidden(tab0));
        assertFalse(isTabHidden(tab1));
        assertTrue(isTabHidden(tab2));
        assertTrue(isTabHidden(tab3));
        assertEquals(tab0, getCurrentTab());
        assertEquals(List.of(tab0, tab1), getForegroundTabs());

        // Act: switch to Split View (tab2, tab3).
        selectTab(mRegularModel, tab2);

        // Assert: old Split View panes are hidden and new Split View panes are shown.
        assertTrue(isTabHidden(tab0));
        assertTrue(isTabHidden(tab1));
        assertFalse(isTabHidden(tab2));
        assertFalse(isTabHidden(tab3));
        assertEquals(tab2, getCurrentTab());
        assertEquals(List.of(tab2, tab3), getForegroundTabs());
    }

    @Test
    @MediumTest
    public void testSplitViewVisibility_CloseActivePaneKeepsPartnerPaneShown() {
        // Arrange: show Split View (tab1, tab2) with tab2 active.
        RegularNewTabPageStation page1 = mInitialPageStation.openNewTabFast();
        Tab tab1 = page1.getTab();
        RegularNewTabPageStation page2 = page1.openNewTabFast();
        Tab tab2 = page2.getTab();
        assertNotNull(createSplit(mRegularModel, List.of(tab1, tab2)));
        selectTab(mRegularModel, tab2);
        assertFalse(isTabHidden(tab1));
        assertFalse(isTabHidden(tab2));
        assertEquals(tab2, getCurrentTab());
        assertEquals(List.of(tab1, tab2), getForegroundTabs());

        var observer1 = new TestTabObserver();
        ThreadUtils.runOnUiThreadBlocking(() -> tab1.addObserver(observer1));

        // Act: close active pane tab2.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mRegularModel
                                .getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTab(tab2)
                                                .allowUndo(/* allowUndo= */ false)
                                                .build(),
                                        /* allowDialog= */ false));

        // Assert: tab2 is hidden and surviving tab1 stays shown without hide/show flicker.
        assertTrue(isTabHidden(tab2));
        assertFalse(isTabHidden(tab1));
        assertEquals(0, observer1.mShownCount);
        assertEquals(0, observer1.mHiddenCount);
        assertEquals(tab1, getCurrentTab());
        assertEquals(List.of(tab1), getForegroundTabs());

        // Cleanup: remove attached observer.
        ThreadUtils.runOnUiThreadBlocking(() -> tab1.removeObserver(observer1));
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testSplitViewVisibility_SwitchBetweenRegularAndIncognitoSplitViews() {
        // Arrange: create a Split View in both regular and incognito models; start in regular.
        Tab tab0 = mInitialPageStation.getTab();
        RegularNewTabPageStation regularPage1 = mInitialPageStation.openNewTabFast();
        Tab tab1 = regularPage1.getTab();

        TabModel incognitoModel = mTabModelSelector.getModel(/* incognito= */ true);
        IncognitoNewTabPageStation incognitoPage0 = regularPage1.openNewIncognitoTabFast();
        Tab incognitoTab0 = incognitoPage0.getTab();
        IncognitoNewTabPageStation incognitoPage1 = incognitoPage0.openNewIncognitoTabFast();
        Tab incognitoTab1 = incognitoPage1.getTab();
        assertNotNull(createSplit(incognitoModel, List.of(incognitoTab0, incognitoTab1)));
        selectTab(incognitoModel, incognitoTab1);

        selectModel(/* incognito= */ false);
        assertNotNull(createSplit(mRegularModel, List.of(tab0, tab1)));
        selectTab(mRegularModel, tab0);
        assertFalse(isTabHidden(tab0));
        assertFalse(isTabHidden(tab1));
        assertTrue(isTabHidden(incognitoTab0));
        assertTrue(isTabHidden(incognitoTab1));
        assertEquals(tab0, getCurrentTab());
        assertEquals(List.of(tab0, tab1), getForegroundTabs());

        // Act & Assert: switch to incognito Split View.
        selectModel(/* incognito= */ true);
        assertTrue(isTabHidden(tab0));
        assertTrue(isTabHidden(tab1));
        assertFalse(isTabHidden(incognitoTab0));
        assertFalse(isTabHidden(incognitoTab1));
        assertEquals(incognitoTab1, getCurrentTab());
        assertEquals(List.of(incognitoTab0, incognitoTab1), getForegroundTabs());

        // Act & Assert: switch back to regular Split View.
        selectModel(/* incognito= */ false);
        assertFalse(isTabHidden(tab0));
        assertFalse(isTabHidden(tab1));
        assertTrue(isTabHidden(incognitoTab0));
        assertTrue(isTabHidden(incognitoTab1));
        assertEquals(tab0, getCurrentTab());
        assertEquals(List.of(tab0, tab1), getForegroundTabs());
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testSplitViewVisibility_SwitchToEmptyIncognitoModelHidesBothPanes() {
        // Arrange: show a regular Split View (tab0, tab1) with an empty incognito model.
        Tab tab0 = mInitialPageStation.getTab();
        RegularNewTabPageStation page1 = mInitialPageStation.openNewTabFast();
        Tab tab1 = page1.getTab();
        assertNotNull(createSplit(mRegularModel, List.of(tab0, tab1)));
        selectTab(mRegularModel, tab0);
        assertFalse(isTabHidden(tab0));
        assertFalse(isTabHidden(tab1));
        assertEquals(tab0, getCurrentTab());
        assertEquals(List.of(tab0, tab1), getForegroundTabs());
        assertEquals(
                0,
                (int)
                        ThreadUtils.runOnUiThreadBlocking(
                                () ->
                                        mTabModelSelector
                                                .getModel(/* incognito= */ true)
                                                .getCount()));

        try {
            // Act: switch to the empty incognito model.
            selectModel(/* incognito= */ true);

            // Assert: both regular Split View panes are hidden.
            assertTrue(isTabHidden(tab0));
            assertTrue(isTabHidden(tab1));
            assertNull(getCurrentTab());
            assertEquals(Collections.emptyList(), getForegroundTabs());
        } finally {
            // Cleanup: switch back to the regular model so batched state reset has an active tab
            // (leaving the empty incognito model selected breaks CtaStateResetter).
            selectModel(/* incognito= */ false);
        }
    }

    @Test
    @MediumTest
    public void testSplitViewVisibility_CloseActiveTabOnAppExitDoesNotShowNextSplitView() {
        // Arrange: background Split View (tab0, tab1) and active standalone tab2.
        Tab tab0 = mInitialPageStation.getTab();
        RegularNewTabPageStation page1 = mInitialPageStation.openNewTabFast();
        Tab tab1 = page1.getTab();
        RegularNewTabPageStation page2 = page1.openNewTabFast();
        Tab tab2 = page2.getTab();
        assertNotNull(createSplit(mRegularModel, List.of(tab0, tab1)));
        assertTrue(isTabHidden(tab0));
        assertTrue(isTabHidden(tab1));
        assertFalse(isTabHidden(tab2));
        assertEquals(tab2, getCurrentTab());
        assertEquals(List.of(tab2), getForegroundTabs());

        // Act: close active tab2 upon app exit so the adjacent Split View is selected with
        // TabSelectionType.FROM_EXIT.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mRegularModel
                                .getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTab(tab2)
                                                .uponExit(/* uponExit= */ true)
                                                .allowUndo(/* allowUndo= */ false)
                                                .build(),
                                        /* allowDialog= */ false));

        // Assert: tab2 is hidden and neither pane of the newly selected Split View is shown.
        assertTrue(isTabHidden(tab2));
        assertTrue(isTabHidden(tab0));
        assertTrue(isTabHidden(tab1));
        assertEquals(tab1, getCurrentTab());
        assertEquals(List.of(tab0, tab1), getForegroundTabs());
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testSplitViewVisibility_IncognitoReauthPendingDoesNotShowEitherPane() {
        // Arrange: regular Split View visible, incognito Split View hidden in background.
        Tab tab0 = mInitialPageStation.getTab();
        RegularNewTabPageStation regularPage1 = mInitialPageStation.openNewTabFast();
        Tab tab1 = regularPage1.getTab();

        TabModel incognitoModel = mTabModelSelector.getModel(/* incognito= */ true);
        IncognitoNewTabPageStation incognitoPage0 = regularPage1.openNewIncognitoTabFast();
        Tab incognitoTab0 = incognitoPage0.getTab();
        IncognitoNewTabPageStation incognitoPage1 = incognitoPage0.openNewIncognitoTabFast();
        Tab incognitoTab1 = incognitoPage1.getTab();
        assertNotNull(createSplit(incognitoModel, List.of(incognitoTab0, incognitoTab1)));
        selectTab(incognitoModel, incognitoTab1);

        selectModel(/* incognito= */ false);
        assertNotNull(createSplit(mRegularModel, List.of(tab0, tab1)));
        selectTab(mRegularModel, tab0);
        assertFalse(isTabHidden(tab0));
        assertFalse(isTabHidden(tab1));
        assertTrue(isTabHidden(incognitoTab0));
        assertTrue(isTabHidden(incognitoTab1));

        IncognitoTabModelObserver.IncognitoReauthDialogDelegate originalDelegate =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                ((TabModelSelectorBase) mTabModelSelector)
                                        .mIncognitoReauthDialogDelegate);
        var fakeIncognitoReauthDialogDelegate = new FakeIncognitoReauthDialogDelegate();
        fakeIncognitoReauthDialogDelegate.setReauthPending(/* reauthPending= */ true);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mTabModelSelector.setIncognitoReauthDialogDelegate(
                                fakeIncognitoReauthDialogDelegate));

        try {
            // Act & Assert: while re-auth is pending, switching to incognito hides regular panes
            // without showing either incognito Split View pane.
            selectModel(/* incognito= */ true);
            assertTrue(isTabHidden(tab0));
            assertTrue(isTabHidden(tab1));
            assertTrue(isTabHidden(incognitoTab0));
            assertTrue(isTabHidden(incognitoTab1));
            assertEquals(incognitoTab1, getCurrentTab());
            assertEquals(List.of(incognitoTab0, incognitoTab1), getForegroundTabs());

            // Act & Assert: once re-auth completes, re-selecting shows both incognito panes.
            fakeIncognitoReauthDialogDelegate.setReauthPending(/* reauthPending= */ false);
            selectTab(incognitoModel, incognitoTab1);
            assertFalse(isTabHidden(incognitoTab0));
            assertFalse(isTabHidden(incognitoTab1));
            assertEquals(incognitoTab1, getCurrentTab());
            assertEquals(List.of(incognitoTab0, incognitoTab1), getForegroundTabs());
        } finally {
            // Cleanup: restore the original Incognito re-auth delegate on the batched selector.
            ThreadUtils.runOnUiThreadBlocking(
                    () -> mTabModelSelector.setIncognitoReauthDialogDelegate(originalDelegate));
        }
    }

    @Test
    @MediumTest
    public void testSplitViewVisibility_ReturnToVisibleSplitViewReloadsBothPanes() {
        // Arrange: create a visible Split View of two web pages and mark both as needing reload.
        Tab tab0 = mInitialPageStation.getTab();
        WebPageStation page1 = mInitialPageStation.openWebPageInNewTab("about:blank");
        Tab tab1 = page1.getTab();
        assertNotNull(createSplit(mRegularModel, List.of(tab0, tab1)));
        selectTab(mRegularModel, tab0);
        assertFalse(isTabHidden(tab0));
        assertFalse(isTabHidden(tab1));

        var observer0 = new TestTabObserver();
        var observer1 = new TestTabObserver();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab0.getWebContents().getNavigationController().setNeedsReload();
                    tab1.getWebContents().getNavigationController().setNeedsReload();
                    tab0.addObserver(observer0);
                    tab1.addObserver(observer1);
                });
        assertTrue(tabNeedsReload(tab0));
        assertTrue(tabNeedsReload(tab1));

        // Act: re-select active tab0 (e.g. returning from Tab Switcher without switching tabs).
        selectTab(mRegularModel, tab0);

        // Assert: both visible panes trigger reload without hide/show transitions.
        assertFalse(tabNeedsReload(tab0));
        assertFalse(tabNeedsReload(tab1));
        assertFalse(isTabHidden(tab0));
        assertFalse(isTabHidden(tab1));
        assertEquals(0, observer0.mShownCount);
        assertEquals(0, observer0.mHiddenCount);
        assertEquals(0, observer1.mShownCount);
        assertEquals(0, observer1.mHiddenCount);
        assertEquals(tab0, getCurrentTab());
        assertEquals(List.of(tab0, tab1), getForegroundTabs());

        // Cleanup: remove attached observers.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab0.removeObserver(observer0);
                    tab1.removeObserver(observer1);
                });
    }

    private void selectModel(boolean incognito) {
        ThreadUtils.runOnUiThreadBlocking(() -> mTabModelSelector.selectModel(incognito));
    }

    private Tab getCurrentTab() {
        return ThreadUtils.runOnUiThreadBlocking(mTabModelSelector::getCurrentTab);
    }

    private List<Tab> getForegroundTabs() {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> mTabModelSelector.getForegroundTabsSupplier().get());
    }

    private static SplitTabId createSplit(TabModel model, List<Tab> tabs) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> model.createSplit(tabs, TEST_SPLIT_TAB_VISUAL_DATA));
    }

    private static void selectTab(TabModel model, Tab tab) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> model.setIndex(model.indexOf(tab), TabSelectionType.FROM_USER));
    }

    private static boolean isTabHidden(Tab tab) {
        return ThreadUtils.runOnUiThreadBlocking(tab::isHidden);
    }

    private static boolean tabNeedsReload(Tab tab) {
        return ThreadUtils.runOnUiThreadBlocking(tab::needsReload);
    }

    private static final class TestTabObserver implements TabObserver {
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

        void reset() {
            mShownCount = 0;
            mHiddenCount = 0;
        }
    }

    private static final class FakeIncognitoReauthDialogDelegate
            implements IncognitoTabModelObserver.IncognitoReauthDialogDelegate {
        private boolean mReauthPending;

        void setReauthPending(boolean reauthPending) {
            mReauthPending = reauthPending;
        }

        @Override
        public void onAfterRegularTabModelChanged() {}

        @Override
        public void onBeforeIncognitoTabModelSelected() {}

        @Override
        public boolean isIncognitoReauthPending() {
            return mReauthPending;
        }
    }
}
