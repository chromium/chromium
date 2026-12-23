// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static com.google.common.truth.Truth.assertThat;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils.UNSET_TAB_GROUP_TITLE;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.clickFirstCardFromTabSwitcher;

import androidx.test.annotation.UiThreadTest;
import androidx.test.filters.MediumTest;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Callback;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.layouts.LayoutTestUtils;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabGroupCollectionData;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.TabTestUtils;
import org.chromium.chrome.browser.tab_ui.undo_tab_close_snackbar.UndoGroupSnackbarController;
import org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.ui.ActionConfirmationDialogFacility;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabLayout;
import org.chromium.components.split_tabs.SplitTabVisualData;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tab_groups.TabGroupsFeatureMap;
import org.chromium.content_public.browser.LoadUrlParams;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashSet;
import java.util.Iterator;
import java.util.List;
import java.util.Objects;
import java.util.Set;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;

/** Integration test for {@link TabCollectionTabModelImpl}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add(ChromeSwitches.DISABLE_STARTUP_PROMOS)
@EnableFeatures({ChromeFeatureList.ENABLE_ANDROID_SPLIT_VIEW})
@DisableFeatures({TabGroupsFeatureMap.UPDATE_TAB_GROUP_COLORS})
@Batch(Batch.PER_CLASS)
public class TabCollectionTabModelImplTest {
    private static final String GROUP_1_TITLE = "Group 1 Title";
    private static final String GROUP_2_TITLE = "Group 2 Title";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    @Mock private TabGroupCollectionData mTabGroupCollectionData;

    private String mTestUrl;
    private WebPageStation mInitialPageStation;
    private TabModelSelector mTabModelSelector;
    private TabModel mRegularModel;
    private TabCollectionTabModelImpl mCollectionModel;

    @Before
    public void setUp() throws Exception {
        // Methods that would normally be triggered by snackbar lifecycle are manually invoked in
        // this test.
        mActivityTestRule.getActivity().getSnackbarManager().disableForTesting();

        mTestUrl = mActivityTestRule.getTestServer().getURL("/chrome/test/data/android/ok.txt");
        mInitialPageStation = mActivityTestRule.startOnBlankPage();
        mTabModelSelector = mActivityTestRule.getActivity().getTabModelSelector();
        mRegularModel = mTabModelSelector.getModel(/* incognito= */ false);
        if (mRegularModel instanceof TabCollectionTabModelImpl collectionModel) {
            mCollectionModel = collectionModel;
        }
        CallbackHelper helper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabModelUtils.runOnTabStateInitialized(
                            mTabModelSelector,
                            _ -> {
                                helper.notifyCalled();
                            });
                });
        helper.waitForOnly();
    }

    @Test
    @MediumTest
    @UiThreadTest
    public void testTabStripCollection() {
        assertNotNull(mCollectionModel.getTabStripCollection());
    }

    @Test
    @MediumTest
    @UiThreadTest
    public void testInitialState() {
        assertTrue(mCollectionModel.isActiveModel());
        assertTrue(mCollectionModel.isInitializationComplete());
        assertTrue(mCollectionModel.isTabStateInitialized());

        assertEquals(1, mCollectionModel.getCount());
        assertEquals(0, mCollectionModel.index());

        Tab currentTab = mCollectionModel.getCurrentTabSupplier().get();
        assertNotNull(currentTab);
        assertEquals(currentTab, mCollectionModel.getTabAt(0));
        assertEquals(0, mCollectionModel.indexOf(currentTab));
    }

    @Test
    @MediumTest
    public void testMoveTabCompatTest() {
        Tab tab0 =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.getCurrentTabSupplier().get());
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        moveTab(tab0, 0);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        moveTab(tab0, 1);
        assertTabsInOrderAre(List.of(tab1, tab0, tab2));

        moveTab(tab0, 2);
        assertTabsInOrderAre(List.of(tab1, tab2, tab0));

        moveTab(tab0, 3);
        assertTabsInOrderAre(List.of(tab1, tab2, tab0));

        moveTab(tab0, 2);
        assertTabsInOrderAre(List.of(tab1, tab2, tab0));

        moveTab(tab0, 1);
        assertTabsInOrderAre(List.of(tab1, tab0, tab2));

        moveTab(tab0, 0);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        moveTab(tab0, 2);
        assertTabsInOrderAre(List.of(tab1, tab2, tab0));

        moveTab(tab0, -1);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));
    }

    @Test
    @MediumTest
    public void testPinAndUnpinTab() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));
        assertFalse(tab0.getIsPinned());
        assertFalse(tab1.getIsPinned());
        assertFalse(tab2.getIsPinned());

        verifyPinOrUnpin(tab1, /* isPinned= */ true, /* willMove= */ true);
        assertTabsInOrderAre(List.of(tab1, tab0, tab2));

        verifyPinOrUnpin(tab2, /* isPinned= */ true, /* willMove= */ true);
        assertTabsInOrderAre(List.of(tab1, tab2, tab0));

        // Ensure pinned tabs stay in the first two indices and unpinned tabs remain outside the
        // pinned range even if the index would cross over the pinned range boundary.
        moveTab(tab1, 10);
        assertTabsInOrderAre(List.of(tab2, tab1, tab0));

        moveTab(tab1, 0);
        assertTabsInOrderAre(List.of(tab1, tab2, tab0));

        moveTab(tab0, 0);
        assertTabsInOrderAre(List.of(tab1, tab2, tab0));

        verifyPinOrUnpin(tab1, /* isPinned= */ false, /* willMove= */ true);
        assertTabsInOrderAre(List.of(tab2, tab1, tab0));

        verifyPinOrUnpin(tab2, /* isPinned= */ false, /* willMove= */ false);
        assertTabsInOrderAre(List.of(tab2, tab1, tab0));
    }

    @Test
    @MediumTest
    @RequiresRestart("Removing the last tab has divergent behavior on tablet and phone.")
    public void testRemoveTab_LastTab() throws Exception {
        assertEquals(1, getCount());
        Tab tab0 = getCurrentTab();

        CallbackHelper onTabRemovedHelper = new CallbackHelper();
        TabModelObserver observer =
                new TabModelObserver() {
                    @Override
                    public void tabRemoved(Tab tab) {
                        assertEquals("Incorrect tab removed.", tab0, tab);
                        onTabRemovedHelper.notifyCalled();
                    }

                    @Override
                    public void didSelectTab(Tab tab, @TabSelectionType int type, int lastId) {
                        fail("didSelectTab should not be called. " + tab.getId());
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addObserver(observer);
                    mCollectionModel.removeTab(tab0);
                });

        onTabRemovedHelper.waitForOnly();

        assertEquals("Tab count should be 0.", 0, getCount());
        assertNull("Current tab should be null.", getCurrentTab());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab0.destroy();
                    mCollectionModel.removeObserver(observer);
                });
    }

    @Test
    @MediumTest
    public void testRemoveTab_TabInSplitView_UnsplitAndNotifyObservers() {
        // Arrange:
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab1, tab2), visualData));
        assertNotNull(splitTabId);

        var modelObserver = new TestTabModelObserver();
        var tab1Observer = new TestTabObserver(tab1);
        var tab2Observer = new TestTabObserver(tab2);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRegularModel.addObserver(modelObserver);
                    tab1.addObserver(tab1Observer);
                    tab2.addObserver(tab2Observer);
                });
        assertTrue(modelObserver.mEvents.isEmpty());
        assertTrue(tab1Observer.mSplitTabIdChanges.isEmpty());
        assertTrue(tab2Observer.mSplitTabIdChanges.isEmpty());

        // Act:
        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.removeTab(tab1));

        // Assert:
        assertEquals(
                List.of(
                        new TestTabModelObserver.SplitTabRemovedEvent(
                                splitTabId, List.of(tab1, tab2))),
                modelObserver.mEvents);
        assertEquals(Collections.singletonList(null), tab1Observer.mSplitTabIdChanges);
        assertEquals(Collections.singletonList(null), tab2Observer.mSplitTabIdChanges);
        assertNull(tab1.getSplitTabId());
        assertNull(tab2.getSplitTabId());
        assertTrue(ThreadUtils.runOnUiThreadBlocking(mRegularModel::listSplits).isEmpty());
        assertNull(
                ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.getSplitTabData(splitTabId)));

        // Cleanup:
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRegularModel.removeObserver(modelObserver);
                    tab1.removeObserver(tab1Observer);
                    tab2.removeObserver(tab2Observer);
                    tab1.destroy();
                });
    }

    @Test
    @MediumTest
    public void testRemoveTab_NotSelected() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));
        ThreadUtils.runOnUiThreadBlocking(
                () -> mCollectionModel.setIndex(0, TabSelectionType.FROM_USER));
        assertEquals(tab0, getCurrentTab());

        CallbackHelper onTabRemovedHelper = new CallbackHelper();
        TabModelObserver observer =
                new TabModelObserver() {
                    @Override
                    public void tabRemoved(Tab tab) {
                        assertEquals("Incorrect tab removed.", tab1, tab);
                        onTabRemovedHelper.notifyCalled();
                    }

                    @Override
                    public void didSelectTab(Tab tab, @TabSelectionType int type, int lastId) {
                        // Should not be called as the selected tab is not removed.
                        fail("didSelectTab should not be called.");
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addObserver(observer);
                    mCollectionModel.removeTab(tab1);
                });

        onTabRemovedHelper.waitForOnly();

        assertEquals("Tab count is wrong.", 2, getCount());
        assertTabsInOrderAre(List.of(tab0, tab2));
        assertEquals("Selected tab should not change.", tab0, getCurrentTab());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab1.destroy();
                    mCollectionModel.removeObserver(observer);
                });
    }

    @Test
    @MediumTest
    public void testRemoveTab_SelectsNext() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));
        assertEquals(tab2, getCurrentTab());

        CallbackHelper onTabRemovedHelper = new CallbackHelper();
        CallbackHelper didSelectTabHelper = new CallbackHelper();
        TabModelObserver observer =
                new TabModelObserver() {
                    @Override
                    public void tabRemoved(Tab tab) {
                        assertEquals("Incorrect tab removed.", tab2, tab);
                        onTabRemovedHelper.notifyCalled();
                    }

                    @Override
                    public void didSelectTab(Tab tab, @TabSelectionType int type, int lastId) {
                        assertEquals("Incorrect tab selected.", tab1, tab);
                        assertEquals(
                                "Incorrect selection type.", TabSelectionType.FROM_CLOSE, type);
                        assertEquals("Incorrect last id.", tab2.getId(), lastId);
                        didSelectTabHelper.notifyCalled();
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addObserver(observer);
                    mCollectionModel.removeTab(tab2);
                });

        didSelectTabHelper.waitForOnly();
        onTabRemovedHelper.waitForOnly();

        assertEquals("Tab count is wrong.", 2, getCount());
        assertTabsInOrderAre(List.of(tab0, tab1));
        assertEquals("Incorrect tab is selected after removal.", tab1, getCurrentTab());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab2.destroy();
                    mCollectionModel.removeObserver(observer);
                });
    }

    @Test
    @MediumTest
    public void testCloseTab_Single() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));
        ThreadUtils.runOnUiThreadBlocking(
                () -> mCollectionModel.setIndex(1, TabSelectionType.FROM_USER));
        assertEquals(tab1, getCurrentTab());

        CallbackHelper willCloseTabsHelper = new CallbackHelper();
        CallbackHelper didRemoveTabForClosureHelper = new CallbackHelper();
        CallbackHelper onFinishingMultipleTabClosureHelper = new CallbackHelper();
        CallbackHelper onFinishingTabClosureHelper = new CallbackHelper();
        CallbackHelper didSelectTabHelper = new CallbackHelper();

        AtomicReference<List<Tab>> tabsInWillClose = new AtomicReference<>();
        AtomicReference<Boolean> isAllTabsInWillClose = new AtomicReference<>();
        AtomicReference<Boolean> allowUndoInWillClose = new AtomicReference<>();
        AtomicReference<Tab> tabInDidRemove = new AtomicReference<>();
        AtomicReference<List<Tab>> tabsInFinishingMultiple = new AtomicReference<>();
        AtomicReference<Tab> tabInFinishing = new AtomicReference<>();
        AtomicReference<Tab> tabInDidSelect = new AtomicReference<>();

        TabModelObserver observer =
                new TabModelObserver() {
                    @Override
                    public void willCloseTabs(
                            List<Tab> tabs, boolean isAllTabs, boolean allowUndo) {
                        tabsInWillClose.set(tabs);
                        isAllTabsInWillClose.set(isAllTabs);
                        allowUndoInWillClose.set(allowUndo);
                        willCloseTabsHelper.notifyCalled();
                    }

                    @Override
                    public void didRemoveTabForClosure(Tab tab) {
                        tabInDidRemove.set(tab);
                        didRemoveTabForClosureHelper.notifyCalled();
                    }

                    @Override
                    public void onFinishingMultipleTabClosure(
                            List<Tab> tabs, boolean saveToTabRestoreService) {
                        tabsInFinishingMultiple.set(tabs);
                        onFinishingMultipleTabClosureHelper.notifyCalled();
                    }

                    @Override
                    public void onFinishingTabClosure(Tab tab, @TabClosingSource int source) {
                        tabInFinishing.set(tab);
                        onFinishingTabClosureHelper.notifyCalled();
                    }

                    @Override
                    public void didSelectTab(Tab tab, @TabSelectionType int type, int lastId) {
                        tabInDidSelect.set(tab);
                        assertEquals(TabSelectionType.FROM_CLOSE, type);
                        assertEquals(tab1.getId(), lastId);
                        didSelectTabHelper.notifyCalled();
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addObserver(observer);
                    mCollectionModel.closeTabs(
                            TabClosureParams.closeTab(tab1).allowUndo(false).build());
                });

        willCloseTabsHelper.waitForOnly();
        didRemoveTabForClosureHelper.waitForOnly();
        onFinishingMultipleTabClosureHelper.waitForOnly();
        onFinishingTabClosureHelper.waitForOnly();
        didSelectTabHelper.waitForOnly();

        assertEquals("Incorrect tabs in willCloseTabs.", List.of(tab1), tabsInWillClose.get());
        assertFalse("isAllTabs should be false.", isAllTabsInWillClose.get());
        assertFalse("allowUndo should be false.", allowUndoInWillClose.get());
        assertEquals("Incorrect tab in didRemoveTabForClosure.", tab1, tabInDidRemove.get());
        assertEquals(
                "Incorrect tabs in onFinishingMultipleTabClosure.",
                List.of(tab1),
                tabsInFinishingMultiple.get());
        assertEquals("Incorrect tab in onFinishingTabClosure.", tab1, tabInFinishing.get());
        assertEquals("Incorrect tab selected.", tab2, tabInDidSelect.get());

        assertEquals("Tab count is wrong.", 2, getCount());
        assertTabsInOrderAre(List.of(tab0, tab2));
        assertEquals("Incorrect tab is selected after removal.", tab2, getCurrentTab());

        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.removeObserver(observer));
    }

    @Test
    @MediumTest
    public void testCloseTab_SingleTabInSplitView_NotifyObservers() {
        // Arrange:
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab1, tab2), visualData));
        assertNotNull(splitTabId);

        var modelObserver = new TestTabModelObserver();
        var tab1Observer = new TestTabObserver(tab1);
        var tab2Observer = new TestTabObserver(tab2);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRegularModel.addObserver(modelObserver);
                    tab1.addObserver(tab1Observer);
                    tab2.addObserver(tab2Observer);
                });
        assertTrue(modelObserver.mEvents.isEmpty());
        assertTrue(tab1Observer.mSplitTabIdChanges.isEmpty());
        assertTrue(tab2Observer.mSplitTabIdChanges.isEmpty());

        // Act:
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mRegularModel
                                .getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTab(tab1).allowUndo(false).build(),
                                        /* allowDialog= */ false));

        // Assert:
        assertEquals(
                List.of(
                        new TestTabModelObserver.SplitTabRemovedEvent(
                                splitTabId, List.of(tab1, tab2))),
                modelObserver.mEvents);
        assertEquals(Collections.singletonList(null), tab1Observer.mSplitTabIdChanges);
        assertEquals(Collections.singletonList(null), tab2Observer.mSplitTabIdChanges);
        assertNull(tab2.getSplitTabId());
        assertTrue(ThreadUtils.runOnUiThreadBlocking(mRegularModel::listSplits).isEmpty());

        // Cleanup:
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRegularModel.removeObserver(modelObserver);
                    tab1.removeObserver(tab1Observer);
                    tab2.removeObserver(tab2Observer);
                });
    }

    @Test
    @MediumTest
    public void testCloseTabs_PrecedingTabAndSplitView_OnSplitTabRemovedSeesFinalizedTabStates() {
        // Arrange: (tab0, [tab1 | tab2], tab3); make tab1 the active tab.
        Tab tab0 = getTabAt(/* index= */ 0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            SplitTabId id =
                                    mRegularModel.createSplit(List.of(tab1, tab2), visualData);
                            mRegularModel.setIndex(
                                    mRegularModel.indexOf(tab1), TabSelectionType.FROM_USER);
                            return id;
                        });
        assertNotNull(splitTabId);
        assertEquals(tab1, getCurrentTab());
        assertEquals(List.of(tab1, tab2), mRegularModel.getForegroundTabsSupplier().get());

        // Arrange: TabModelObserver to assert live states after closing tab0 and [tab1 | tab2].
        var tabsToRemove = List.of(tab0, tab1, tab2);
        var modelObserver =
                new TestTabModelObserver(
                        /* onSplitTabRemovedCallback= */ () -> {
                            assertEquals(1, mRegularModel.getCount());
                            assertEquals(
                                    Integer.valueOf(1), mRegularModel.getTabCountSupplier().get());

                            // Check both getTabById() (backed by mTabIdToTabs) and indexOf()
                            // (backed by cached mTabsList) to ensure both internal structures
                            // reflect the detached tabs before onSplitTabRemoved() fires.
                            for (Tab removedTab : tabsToRemove) {
                                assertNull(mRegularModel.getTabById(removedTab.getId()));
                                assertEquals(
                                        TabList.INVALID_TAB_INDEX,
                                        mRegularModel.indexOf(removedTab));
                            }
                            assertEquals(tab3, mRegularModel.getCurrentTabSupplier().get());
                            assertEquals(
                                    List.of(tab3), mRegularModel.getForegroundTabsSupplier().get());
                            assertNull(tab1.getSplitTabId());
                            assertNull(tab2.getSplitTabId());
                            assertTrue(mRegularModel.listSplits().isEmpty());
                            assertNull(mRegularModel.getSplitTabData(splitTabId));
                        });
        ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.addObserver(modelObserver));
        assertTrue(modelObserver.mEvents.isEmpty());

        // Act: close tab0 and [tab1 | tab2].
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mRegularModel
                                .getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTabs(tabsToRemove)
                                                .allowUndo(false)
                                                .build(),
                                        /* allowDialog= */ false));

        // Assert:
        assertEquals(
                List.of(
                        new TestTabModelObserver.SplitTabRemovedEvent(
                                splitTabId, List.of(tab1, tab2))),
                modelObserver.mEvents);
        assertTabsInOrderAre(List.of(tab3));
        assertTrue(ThreadUtils.runOnUiThreadBlocking(mRegularModel::listSplits).isEmpty());

        // Cleanup:
        ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.removeObserver(modelObserver));
    }

    @Test
    @MediumTest
    public void testCloseTab_CloseActiveTabInSplitView_SelectsPartnerOverAdjacentRight() {
        // Arrange: (tab0, [tab1 | tab2], tab3); make tab2 the active tab.
        Tab tab0 = getTabAt(/* index= */ 0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            SplitTabId id =
                                    mRegularModel.createSplit(List.of(tab1, tab2), visualData);
                            mRegularModel.setIndex(
                                    mRegularModel.indexOf(tab2), TabSelectionType.FROM_USER);
                            return id;
                        });
        assertNotNull(splitTabId);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));
        assertEquals(tab2, getCurrentTab());
        assertEquals(List.of(tab1, tab2), mRegularModel.getForegroundTabsSupplier().get());

        // Act: close tab2 (the active pane in Split View).
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mRegularModel
                                .getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTab(tab2).allowUndo(false).build(),
                                        /* allowDialog= */ false));

        // Assert: surviving partner tab1 is selected over adjacent right tab3.
        assertEquals(tab1, getCurrentTab());
        assertEquals(List.of(tab1), mRegularModel.getForegroundTabsSupplier().get());
        assertTabsInOrderAre(List.of(tab0, tab1, tab3));
    }

    @Test
    @MediumTest
    public void testCloseTabs_Multiple() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));
        ThreadUtils.runOnUiThreadBlocking(
                () -> mCollectionModel.setIndex(2, TabSelectionType.FROM_USER));
        assertEquals(tab2, getCurrentTab());

        CallbackHelper willCloseTabsHelper = new CallbackHelper();
        CallbackHelper didRemoveTabForClosureHelper = new CallbackHelper();
        CallbackHelper onFinishingMultipleTabClosureHelper = new CallbackHelper();
        CallbackHelper onFinishingTabClosureHelper = new CallbackHelper();
        CallbackHelper didSelectTabHelper = new CallbackHelper();

        List<Tab> tabsToClose = List.of(tab1, tab2);
        AtomicReference<List<Tab>> tabsInWillClose = new AtomicReference<>();
        AtomicReference<Boolean> isAllTabsInWillClose = new AtomicReference<>();
        AtomicReference<Boolean> allowUndoInWillClose = new AtomicReference<>();
        List<Tab> tabsInDidRemove = Collections.synchronizedList(new ArrayList<>());
        AtomicReference<List<Tab>> tabsInFinishingMultiple = new AtomicReference<>();
        List<Tab> tabsInFinishing = Collections.synchronizedList(new ArrayList<>());
        AtomicReference<Tab> tabInDidSelect = new AtomicReference<>();

        TabModelObserver observer =
                new TabModelObserver() {
                    @Override
                    public void willCloseTabs(
                            List<Tab> tabs, boolean isAllTabs, boolean allowUndo) {
                        tabsInWillClose.set(tabs);
                        isAllTabsInWillClose.set(isAllTabs);
                        allowUndoInWillClose.set(allowUndo);
                        willCloseTabsHelper.notifyCalled();
                    }

                    @Override
                    public void didRemoveTabForClosure(Tab tab) {
                        tabsInDidRemove.add(tab);
                        didRemoveTabForClosureHelper.notifyCalled();
                    }

                    @Override
                    public void onFinishingMultipleTabClosure(
                            List<Tab> tabs, boolean saveToTabRestoreService) {
                        tabsInFinishingMultiple.set(tabs);
                        onFinishingMultipleTabClosureHelper.notifyCalled();
                    }

                    @Override
                    public void onFinishingTabClosure(Tab tab, @TabClosingSource int source) {
                        tabsInFinishing.add(tab);
                        onFinishingTabClosureHelper.notifyCalled();
                    }

                    @Override
                    public void didSelectTab(Tab tab, @TabSelectionType int type, int lastId) {
                        tabInDidSelect.set(tab);
                        assertEquals(TabSelectionType.FROM_CLOSE, type);
                        assertEquals(tab2.getId(), lastId);
                        didSelectTabHelper.notifyCalled();
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addObserver(observer);
                    mCollectionModel.closeTabs(
                            TabClosureParams.closeTabs(tabsToClose).allowUndo(false).build());
                });

        willCloseTabsHelper.waitForOnly();
        didRemoveTabForClosureHelper.waitForCallback(0, 2);
        onFinishingMultipleTabClosureHelper.waitForOnly();
        onFinishingTabClosureHelper.waitForCallback(0, 2);
        didSelectTabHelper.waitForOnly();

        assertEquals("Incorrect tabs in willCloseTabs.", tabsToClose, tabsInWillClose.get());
        assertFalse("isAllTabs should be false.", isAllTabsInWillClose.get());
        assertFalse("allowUndo should be false.", allowUndoInWillClose.get());
        assertEquals(
                "Incorrect number of didRemoveTabForClosure calls.", 2, tabsInDidRemove.size());
        assertTrue(
                "Incorrect tabs in didRemoveTabForClosure.",
                tabsInDidRemove.containsAll(tabsToClose));
        assertEquals(
                "Incorrect tabs in onFinishingMultipleTabClosure.",
                tabsToClose,
                tabsInFinishingMultiple.get());
        assertEquals("Incorrect number of onFinishingTabClosure calls.", 2, tabsInFinishing.size());
        assertTrue(
                "Incorrect tabs in onFinishingTabClosure.",
                tabsInFinishing.containsAll(tabsToClose));
        assertEquals("Incorrect tab selected.", tab3, tabInDidSelect.get());

        assertEquals("Tab count is wrong.", 2, getCount());
        assertTabsInOrderAre(List.of(tab0, tab3));
        assertEquals("Incorrect tab is selected after removal.", tab3, getCurrentTab());

        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.removeObserver(observer));
    }

    @Test
    @MediumTest
    @RequiresRestart("Removing the last tab has divergent behavior on tablet and phone.")
    public void testCloseTabs_All() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        List<Tab> allTabs = List.of(tab0, tab1, tab2);
        assertTabsInOrderAre(allTabs);
        ThreadUtils.runOnUiThreadBlocking(
                () -> mCollectionModel.setIndex(1, TabSelectionType.FROM_USER));
        assertEquals(tab1, getCurrentTab());

        CallbackHelper willCloseTabsHelper = new CallbackHelper();
        CallbackHelper didRemoveTabForClosureHelper = new CallbackHelper();
        CallbackHelper onFinishingMultipleTabClosureHelper = new CallbackHelper();
        CallbackHelper onFinishingTabClosureHelper = new CallbackHelper();

        AtomicReference<List<Tab>> tabsInWillClose = new AtomicReference<>();
        AtomicReference<Boolean> isAllTabsInWillClose = new AtomicReference<>();
        AtomicReference<Boolean> allowUndoInWillClose = new AtomicReference<>();
        List<Tab> tabsInDidRemove = Collections.synchronizedList(new ArrayList<>());
        AtomicReference<List<Tab>> tabsInFinishingMultiple = new AtomicReference<>();
        List<Tab> tabsInFinishing = Collections.synchronizedList(new ArrayList<>());

        TabModelObserver observer =
                new TabModelObserver() {
                    @Override
                    public void willCloseTabs(
                            List<Tab> tabs, boolean isAllTabs, boolean allowUndo) {
                        tabsInWillClose.set(tabs);
                        isAllTabsInWillClose.set(isAllTabs);
                        allowUndoInWillClose.set(allowUndo);
                        willCloseTabsHelper.notifyCalled();
                    }

                    @Override
                    public void didRemoveTabForClosure(Tab tab) {
                        tabsInDidRemove.add(tab);
                        didRemoveTabForClosureHelper.notifyCalled();
                    }

                    @Override
                    public void onFinishingMultipleTabClosure(
                            List<Tab> tabs, boolean saveToTabRestoreService) {
                        tabsInFinishingMultiple.set(tabs);
                        onFinishingMultipleTabClosureHelper.notifyCalled();
                    }

                    @Override
                    public void onFinishingTabClosure(Tab tab, @TabClosingSource int source) {
                        tabsInFinishing.add(tab);
                        onFinishingTabClosureHelper.notifyCalled();
                    }

                    @Override
                    public void didSelectTab(Tab tab, @TabSelectionType int type, int lastId) {
                        fail("didSelectTab should not be called when closing all tabs.");
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addObserver(observer);
                    mCollectionModel.closeTabs(
                            TabClosureParams.closeAllTabs().allowUndo(false).build());
                });

        willCloseTabsHelper.waitForOnly();
        didRemoveTabForClosureHelper.waitForCallback(0, 3);
        onFinishingMultipleTabClosureHelper.waitForOnly();
        onFinishingTabClosureHelper.waitForCallback(0, 3);

        assertEquals("Incorrect tabs in willCloseTabs.", allTabs, tabsInWillClose.get());
        assertTrue("isAllTabs should be true.", isAllTabsInWillClose.get());
        assertFalse("allowUndo should be false.", allowUndoInWillClose.get());
        assertEquals(
                "Incorrect number of didRemoveTabForClosure calls.", 3, tabsInDidRemove.size());
        assertTrue(
                "Incorrect tabs in didRemoveTabForClosure.", tabsInDidRemove.containsAll(allTabs));
        assertEquals(
                "Incorrect tabs in onFinishingMultipleTabClosure.",
                allTabs,
                tabsInFinishingMultiple.get());
        assertEquals("Incorrect number of onFinishingTabClosure calls.", 3, tabsInFinishing.size());
        assertTrue(
                "Incorrect tabs in onFinishingTabClosure.", tabsInFinishing.containsAll(allTabs));

        assertEquals("Tab count should be 0.", 0, getCount());
        assertNull("Current tab should be null.", getCurrentTab());

        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.removeObserver(observer));
    }

    @Test
    @MediumTest
    public void testGetIterator() {
        Tab tab = getTabAt(0);
        List<Tab> allTabs = List.of(tab);
        assertTabsInOrderAre(allTabs);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Iterator<Tab> iterator = mCollectionModel.iterator();
                    assertTrue(iterator.hasNext());
                    assertEquals(iterator.next(), tab);
                    assertFalse(iterator.hasNext());
                });
    }

    @Test
    @MediumTest
    public void testGetIterator_multipleTabs() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    List<Tab> allTabs = List.of(tab0, tab1, tab2);
                    assertTabsInOrderAre(allTabs);

                    Iterator<Tab> iterator = mCollectionModel.iterator();
                    assertTrue(iterator.hasNext());
                    assertEquals(iterator.next(), tab0);
                    assertTrue(iterator.hasNext());
                    assertEquals(iterator.next(), tab1);
                    assertTrue(iterator.hasNext());
                    assertEquals(iterator.next(), tab2);
                    assertFalse(iterator.hasNext());
                });
    }

    @Test
    @MediumTest
    public void testAddTab_GroupedWithParent() {
        Tab parentTab = getTabAt(0);
        assertNull(parentTab.getTabGroupId());
        Tab childTab = createChildTab(parentTab);
        assertNotNull(parentTab.getTabGroupId());
        assertEquals(parentTab.getTabGroupId(), childTab.getTabGroupId());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    List<Tab> tabsInGroup =
                            mCollectionModel.getTabsInGroup(parentTab.getTabGroupId());
                    assertEquals(2, tabsInGroup.size());
                    assertTrue(tabsInGroup.contains(parentTab));
                    assertTrue(tabsInGroup.contains(childTab));
                    assertTabsInOrderAre(List.of(parentTab, childTab));
                });
    }

    @Test
    @MediumTest
    public void testAddTab_GroupedWithParent_ParentAlreadyInGroup() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        mergeListOfTabsToGroup(List.of(tab0, tab1), tab0);
        TabGroupId groupId = tab0.getTabGroupId();
        assertNotNull(groupId);
        Tab childTab = createChildTab(tab0);
        assertEquals(groupId, childTab.getTabGroupId());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    List<Tab> tabsInGroup = mCollectionModel.getTabsInGroup(groupId);
                    assertEquals(3, tabsInGroup.size());
                    assertTrue(tabsInGroup.contains(childTab));
                    assertTabsInOrderAre(List.of(tab0, childTab, tab1));
                });
    }

    @Test
    @MediumTest
    public void testCreateSingleTabGroup() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        List<Tab> tabs = List.of(tab0, tab1);
        assertTabsInOrderAre(tabs);

        CallbackHelper didMergeTabToGroupHelper = new CallbackHelper();
        CallbackHelper onTabGroupCreatedHelper = new CallbackHelper();

        TabGroupObserver observer =
                new TabGroupObserver() {
                    @Override
                    public void didMergeTabToGroup(Tab movedTab, boolean isDestinationTab) {
                        assertEquals(tab0, movedTab);
                        assertTrue(isDestinationTab);
                        didMergeTabToGroupHelper.notifyCalled();
                    }

                    @Override
                    public void onTabGroupCreated(TabGroupId tabGroupId) {
                        assertEquals(tab0.getTabGroupId(), tabGroupId);
                        onTabGroupCreatedHelper.notifyCalled();
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addTabGroupObserver(observer);
                    try {
                        mCollectionModel.createSingleTabGroup(tab0);
                        assertNotNull(tab0.getTabGroupId());
                        List<Tab> tabsInGroup =
                                mCollectionModel.getTabsInGroup(tab0.getTabGroupId());
                        assertEquals(1, tabsInGroup.size());
                        assertEquals(tab0, tabsInGroup.get(0));
                    } finally {
                        mCollectionModel.removeTabGroupObserver(observer);
                    }
                });

        didMergeTabToGroupHelper.waitForOnly();
        onTabGroupCreatedHelper.waitForOnly();

        assertTabsInOrderAre(tabs);
    }

    @Test
    @MediumTest
    public void testGetAllTabGroupIdsAndCount() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertNotNull(tab0);
                    assertNotNull(tab1);

                    assertTrue(
                            "Initially, getAllTabGroupIds should be empty.",
                            mCollectionModel.getAllTabGroupIds().isEmpty());
                    assertEquals(
                            "Initially, getTabGroupCount should be 0.",
                            0,
                            mCollectionModel.getTabGroupCount());

                    mCollectionModel.createSingleTabGroup(tab0);
                    TabGroupId groupId0 = tab0.getTabGroupId();
                    assertNotNull(groupId0);

                    Set<TabGroupId> groupIds = mCollectionModel.getAllTabGroupIds();
                    assertEquals("Should be 1 group.", 1, groupIds.size());
                    assertTrue("Set should contain group 0 id.", groupIds.contains(groupId0));
                    assertEquals(
                            "getTabGroupCount should be 1.",
                            1,
                            mCollectionModel.getTabGroupCount());

                    mCollectionModel.createSingleTabGroup(tab1);
                    TabGroupId groupId1 = tab1.getTabGroupId();
                    assertNotNull(groupId1);

                    groupIds = mCollectionModel.getAllTabGroupIds();
                    assertEquals("Should be 2 groups.", 2, groupIds.size());
                    assertTrue("Set should contain group 0 id.", groupIds.contains(groupId0));
                    assertTrue("Set should contain group 1 id.", groupIds.contains(groupId1));
                    assertEquals(
                            "getTabGroupCount should be 2.",
                            2,
                            mCollectionModel.getTabGroupCount());

                    // Group 0 should be removed as it's now empty.
                    mCollectionModel.moveTabOutOfGroupInDirection(
                            tab0.getId(), /* trailing= */ false);
                    assertNull(tab0.getTabGroupId());

                    groupIds = mCollectionModel.getAllTabGroupIds();
                    assertEquals("Should be 1 group left.", 1, groupIds.size());
                    assertFalse("Set should not contain group 0 id.", groupIds.contains(groupId0));
                    assertTrue("Set should still contain group 1 id.", groupIds.contains(groupId1));
                    assertEquals(
                            "getTabGroupCount should be 1.",
                            1,
                            mCollectionModel.getTabGroupCount());
                    assertFalse(mCollectionModel.detachedTabGroupExists(groupId0));

                    // Group 1 should be removed as it's now also empty.
                    mCollectionModel.moveTabOutOfGroupInDirection(
                            tab1.getId(), /* trailing= */ false);
                    assertNull(tab1.getTabGroupId());

                    assertTrue(
                            "getAllTabGroupIds should be empty again.",
                            mCollectionModel.getAllTabGroupIds().isEmpty());
                    assertEquals(
                            "getTabGroupCount should be 0 again.",
                            0,
                            mCollectionModel.getTabGroupCount());
                    assertFalse(mCollectionModel.detachedTabGroupExists(groupId1));
                });
    }

    @Test
    @MediumTest
    public void testMoveTabOutOfGroupLastTab_Trailing() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.createSingleTabGroup(tab1));
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        TabGroupId tab1GroupId = tab1.getTabGroupId();
        assertNotNull(tab1GroupId);

        CallbackHelper willMoveTabOutOfGroupHelper = new CallbackHelper();
        CallbackHelper didMoveTabOutOfGroupHelper = new CallbackHelper();
        CallbackHelper didRemoveTabGroupHelper = new CallbackHelper();

        TabGroupObserver observer =
                new TabGroupObserver() {
                    @Override
                    public void willMoveTabOutOfGroup(Tab movedTab) {
                        assertEquals(tab1, movedTab);
                        willMoveTabOutOfGroupHelper.notifyCalled();
                    }

                    @Override
                    public void didMoveTabOutOfGroup(Tab movedTab, TabGroupId oldTabGroupId) {
                        assertEquals(tab1, movedTab);
                        assertEquals(tab1GroupId, oldTabGroupId);
                        didMoveTabOutOfGroupHelper.notifyCalled();
                    }

                    @Override
                    public void didRemoveTabGroup(
                            TabGroupId tabGroupId, @DidRemoveTabGroupReason int reason) {
                        assertEquals(tab1GroupId, tabGroupId);
                        assertEquals(DidRemoveTabGroupReason.UNGROUP, reason);
                        didRemoveTabGroupHelper.notifyCalled();
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addTabGroupObserver(observer);
                    try {
                        mCollectionModel.moveTabOutOfGroupInDirection(
                                tab1.getId(), /* trailing= */ true);
                        assertNull(tab1.getTabGroupId());
                    } finally {
                        mCollectionModel.removeTabGroupObserver(observer);
                    }
                });

        willMoveTabOutOfGroupHelper.waitForOnly();
        didMoveTabOutOfGroupHelper.waitForOnly();
        didRemoveTabGroupHelper.waitForOnly();

        assertTabsInOrderAre(List.of(tab0, tab1, tab2));
    }

    @Test
    @MediumTest
    public void testMoveGroupToIndex_BasicObserver() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        mergeListOfTabsToGroup(List.of(tab1, tab2), tab1);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));
        TabGroupId groupId = tab1.getTabGroupId();
        assertNotNull(groupId);

        CallbackHelper willMoveTabGroupHelper = new CallbackHelper();
        CallbackHelper onTabGroupMovedHelper = new CallbackHelper();

        TabGroupObserver groupObserver =
                new TabGroupObserver() {
                    @Override
                    public void willMoveTabGroup(TabGroupId tabGroupId) {
                        assertEquals(groupId, tabGroupId);
                        willMoveTabGroupHelper.notifyCalled();
                    }

                    @Override
                    public void onTabGroupMoved(
                            TabGroupId tabGroupId, int tabModelOldIndex, int tabModelNewIndex) {
                        assertEquals(groupId, tabGroupId);
                        assertEquals(1, tabModelOldIndex);
                        assertEquals(2, tabModelNewIndex);
                        onTabGroupMovedHelper.notifyCalled();
                    }
                };
        TabModelObserver modelObserver =
                new TabModelObserver() {
                    @Override
                    public void didMoveTab(Tab tab, int newIndex, int oldIndex) {
                        assertTrue(tab == tab1 || tab == tab2);
                        if (tab == tab1) {
                            assertEquals(2, newIndex);
                            assertEquals(1, oldIndex);
                        } else { // tab2
                            assertEquals(3, newIndex);
                            assertEquals(2, oldIndex);
                        }
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addTabGroupObserver(groupObserver);
                    mCollectionModel.addObserver(modelObserver);
                    try {
                        // Move group to the end.
                        mCollectionModel.moveGroupToIndex(groupId, 4);
                    } finally {
                        mCollectionModel.removeTabGroupObserver(groupObserver);
                        mCollectionModel.removeObserver(modelObserver);
                    }
                });

        willMoveTabGroupHelper.waitForOnly();
        onTabGroupMovedHelper.waitForOnly();

        assertTabsInOrderAre(List.of(tab0, tab3, tab1, tab2));
    }

    @Test
    @MediumTest
    public void testMoveGroupToIndex_Advanced() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        Tab tab4 = createTab();
        Tab tab5 = createTab();
        Tab tab6 = createTab();
        Tab tab7 = createTab();
        mergeListOfTabsToGroup(List.of(tab1, tab2), tab1);
        mergeListOfTabsToGroup(List.of(tab4, tab5, tab6), tab4);

        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3, tab4, tab5, tab6, tab7));
        assertNull(tab0.getTabGroupId());
        TabGroupId groupId1 = tab1.getTabGroupId();
        assertNotNull(groupId1);
        assertEquals(groupId1, tab2.getTabGroupId());
        assertNull(tab3.getTabGroupId());
        TabGroupId groupId2 = tab4.getTabGroupId();
        assertNotNull(groupId2);
        assertNotEquals(groupId1, groupId2);
        assertEquals(groupId2, tab5.getTabGroupId());
        assertEquals(groupId2, tab6.getTabGroupId());
        assertNull(tab7.getTabGroupId());

        moveGroupToIndex(groupId1, 0);
        assertTabsInOrderAre(List.of(tab1, tab2, tab0, tab3, tab4, tab5, tab6, tab7));

        // Moving to an index inside the group does not result in change.
        moveGroupToIndex(groupId1, 1);
        assertTabsInOrderAre(List.of(tab1, tab2, tab0, tab3, tab4, tab5, tab6, tab7));

        moveGroupToIndex(groupId1, 2);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3, tab4, tab5, tab6, tab7));

        // Moving to an index inside the group does not result in change.
        moveGroupToIndex(groupId1, 1);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3, tab4, tab5, tab6, tab7));
        moveGroupToIndex(groupId1, 2);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3, tab4, tab5, tab6, tab7));

        moveGroupToIndex(groupId1, 3);
        assertTabsInOrderAre(List.of(tab0, tab3, tab1, tab2, tab4, tab5, tab6, tab7));

        moveGroupToIndex(groupId1, 4);
        assertTabsInOrderAre(List.of(tab0, tab3, tab1, tab2, tab4, tab5, tab6, tab7));

        moveGroupToIndex(groupId1, 5);
        assertTabsInOrderAre(List.of(tab0, tab3, tab1, tab2, tab4, tab5, tab6, tab7));

        moveGroupToIndex(groupId1, 6);
        assertTabsInOrderAre(List.of(tab0, tab3, tab4, tab5, tab6, tab1, tab2, tab7));

        moveGroupToIndex(groupId1, 1);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3, tab4, tab5, tab6, tab7));

        moveGroupToIndex(groupId1, 50);
        assertTabsInOrderAre(List.of(tab0, tab3, tab4, tab5, tab6, tab7, tab1, tab2));
    }

    @Test
    @MediumTest
    public void testMoveTab_InGroup() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));

        mergeListOfTabsToGroup(List.of(tab1, tab2), tab1);
        TabGroupId groupId = tab1.getTabGroupId();
        assertNotNull(groupId);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));

        // Move tab1 within the group.
        moveTab(tab1, 2);
        assertTabsInOrderAre(List.of(tab0, tab2, tab1, tab3));
        assertEquals(groupId, tab1.getTabGroupId());
        assertEquals(groupId, tab2.getTabGroupId());

        // Try to move tab1 outside the group to the beginning. It should be constrained to the
        // start of the group.
        moveTab(tab1, 0);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));
        assertEquals(groupId, tab1.getTabGroupId());
        assertEquals(groupId, tab2.getTabGroupId());

        // Try to move tab1 outside the group to the end. It should be constrained to the end of
        // the group.
        moveTab(tab1, 4);
        assertTabsInOrderAre(List.of(tab0, tab2, tab1, tab3));
        assertEquals(groupId, tab1.getTabGroupId());
        assertEquals(groupId, tab2.getTabGroupId());

        // Try to move tabs into the group. They should get pushed to the nearest edge.
        moveTab(tab0, 1);
        assertTabsInOrderAre(List.of(tab0, tab2, tab1, tab3));

        moveTab(tab0, 2);
        assertTabsInOrderAre(List.of(tab2, tab1, tab0, tab3));

        moveTab(tab3, 0);
        assertTabsInOrderAre(List.of(tab3, tab2, tab1, tab0));

        // Merge tabs into the group. They should get put at the end.
        mergeListOfTabsToGroup(List.of(tab3), tab1);
        assertTabsInOrderAre(List.of(tab2, tab1, tab3, tab0));
        assertEquals(groupId, tab3.getTabGroupId());

        mergeListOfTabsToGroup(List.of(tab0), tab1);
        assertTabsInOrderAre(List.of(tab2, tab1, tab3, tab0));
        assertEquals(groupId, tab0.getTabGroupId());
    }

    @Test
    @MediumTest
    public void testMoveTabOutOfGroup_FromMultiTabGroup() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        mergeListOfTabsToGroup(List.of(tab0, tab1), tab0);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));
        TabGroupId groupId = tab0.getTabGroupId();
        assertNotNull(groupId);

        CallbackHelper willMoveOutOfGroup = new CallbackHelper();
        CallbackHelper didMoveOutOfGroup = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabGroupObserver observer =
                            new TabGroupObserver() {
                                @Override
                                public void willMoveTabOutOfGroup(Tab movedTab) {
                                    assertEquals(tab0, movedTab);
                                    willMoveOutOfGroup.notifyCalled();
                                }

                                @Override
                                public void didMoveTabOutOfGroup(
                                        Tab movedTab, TabGroupId oldTabGroupId) {
                                    assertEquals(tab0, movedTab);
                                    assertEquals(groupId, oldTabGroupId);
                                    didMoveOutOfGroup.notifyCalled();
                                }

                                @Override
                                public void didRemoveTabGroup(
                                        TabGroupId tabGroupId,
                                        @DidRemoveTabGroupReason int reason) {
                                    fail("didRemoveTabGroup should not be called.");
                                }
                            };
                    mCollectionModel.addTabGroupObserver(observer);
                    try {
                        mCollectionModel.moveTabOutOfGroupInDirection(
                                tab0.getId(), /* trailing= */ false);
                    } finally {
                        mCollectionModel.removeTabGroupObserver(observer);
                    }

                    assertNull(tab0.getTabGroupId());
                    assertNotNull(tab1.getTabGroupId());
                    assertEquals(groupId, tab1.getTabGroupId());
                    assertTrue(mCollectionModel.containsTabGroup(groupId));
                    assertEquals(1, mCollectionModel.getTabsInGroup(groupId).size());
                    assertTabsInOrderAre(List.of(tab0, tab1, tab2));
                });
        willMoveOutOfGroup.waitForOnly();
        didMoveOutOfGroup.waitForOnly();
    }

    @Test
    @MediumTest
    public void testPinTabInGroup() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();

        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.createSingleTabGroup(tab1));
        TabGroupId groupId = tab1.getTabGroupId();
        assertNotNull(groupId);
        assertTabsInOrderAre(List.of(tab0, tab1));

        CallbackHelper willMoveOutOfGroup = new CallbackHelper();
        CallbackHelper didMoveOutOfGroup = new CallbackHelper();
        CallbackHelper didRemoveGroup = new CallbackHelper();
        TabGroupObserver groupObserver =
                new TabGroupObserver() {
                    @Override
                    public void willMoveTabOutOfGroup(Tab movedTab) {
                        assertEquals(tab1, movedTab);
                        willMoveOutOfGroup.notifyCalled();
                    }

                    @Override
                    public void didMoveTabOutOfGroup(Tab movedTab, TabGroupId oldTabGroupId) {
                        assertEquals(tab1, movedTab);
                        assertEquals(groupId, oldTabGroupId);
                        didMoveOutOfGroup.notifyCalled();
                    }

                    @Override
                    public void didRemoveTabGroup(
                            TabGroupId tabGroupId, @DidRemoveTabGroupReason int reason) {
                        assertEquals(groupId, tabGroupId);
                        assertEquals(DidRemoveTabGroupReason.UNGROUP, reason);
                        didRemoveGroup.notifyCalled();
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addTabGroupObserver(groupObserver);
                    try {
                        mRegularModel.pinTab(tab1.getId(), /* showUngroupDialog= */ false);
                    } finally {
                        mCollectionModel.removeTabGroupObserver(groupObserver);
                    }
                });

        willMoveOutOfGroup.waitForOnly();
        didMoveOutOfGroup.waitForOnly();
        didRemoveGroup.waitForOnly();

        assertTrue(tab1.getIsPinned());
        assertNull(tab1.getTabGroupId());
        assertTabsInOrderAre(List.of(tab1, tab0));
    }

    @Test
    @MediumTest
    public void testPinTabInGroup_Accept() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.createSingleTabGroup(tab1));
        assertNotNull(tab1.getTabGroupId());
        assertTabsInOrderAre(List.of(tab0, tab1));

        ActionConfirmationDialogFacility dialog = new ActionConfirmationDialogFacility();
        dialog.declarePositiveButton(R.string.delete_tab_group_action);
        dialog.declareStopShowingCheckBox();
        mInitialPageStation
                .runOnUiThreadTo(
                        () -> mCollectionModel.pinTab(tab1.getId(), /* showUngroupDialog= */ true))
                .enterFacility(dialog);
        dialog.clickConfirm();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(tab1.getIsPinned());
                    assertNull(tab1.getTabGroupId());
                    assertTabsInOrderAre(List.of(tab1, tab0));
                });
    }

    @Test
    @MediumTest
    public void testPinTabInGroup_Reject() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.createSingleTabGroup(tab1));
        assertNotNull(tab1.getTabGroupId());
        assertTabsInOrderAre(List.of(tab0, tab1));

        ActionConfirmationDialogFacility dialog = new ActionConfirmationDialogFacility();
        dialog.declareNegativeButton(R.string.cancel);
        dialog.declareStopShowingCheckBox();
        mInitialPageStation
                .runOnUiThreadTo(
                        () -> mCollectionModel.pinTab(tab1.getId(), /* showUngroupDialog= */ true))
                .enterFacility(dialog);
        dialog.clickCancel();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(tab1.getIsPinned());
                    assertNotNull(tab1.getTabGroupId());
                    assertTabsInOrderAre(List.of(tab0, tab1));
                });
    }

    @Test
    @MediumTest
    public void testPinTabInMultiTabGroup() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        mergeListOfTabsToGroup(List.of(tab0, tab1), tab0);
        TabGroupId groupId = tab0.getTabGroupId();
        assertNotNull(groupId);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        CallbackHelper willMoveOutOfGroup = new CallbackHelper();
        CallbackHelper didMoveOutOfGroup = new CallbackHelper();
        TabGroupObserver groupObserver =
                new TabGroupObserver() {
                    @Override
                    public void willMoveTabOutOfGroup(Tab movedTab) {
                        assertEquals(tab0, movedTab);
                        willMoveOutOfGroup.notifyCalled();
                    }

                    @Override
                    public void didMoveTabOutOfGroup(Tab movedTab, TabGroupId oldTabGroupId) {
                        assertEquals(tab0, movedTab);
                        assertEquals(groupId, oldTabGroupId);
                        didMoveOutOfGroup.notifyCalled();
                    }

                    @Override
                    public void didRemoveTabGroup(
                            TabGroupId tabGroupId, @DidRemoveTabGroupReason int reason) {
                        fail("didRemoveTabGroup should not be called.");
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addTabGroupObserver(groupObserver);
                    try {
                        mRegularModel.pinTab(tab0.getId(), /* showUngroupDialog= */ false);
                    } finally {
                        mCollectionModel.removeTabGroupObserver(groupObserver);
                    }

                    assertTrue(tab0.getIsPinned());
                    assertNull(tab0.getTabGroupId());
                    assertNotNull(tab1.getTabGroupId());
                    assertEquals(groupId, tab1.getTabGroupId());
                    assertTrue(mCollectionModel.containsTabGroup(groupId));
                    assertEquals(1, mCollectionModel.getTabsInGroup(groupId).size());
                    assertTabsInOrderAre(List.of(tab0, tab1, tab2));
                });
        willMoveOutOfGroup.waitForOnly();
        didMoveOutOfGroup.waitForOnly();
    }

    @Test
    @MediumTest
    @UiThreadTest
    public void testTabGroupVisualData() throws Exception {
        Tab tab0 = getTabAt(0);
        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.createSingleTabGroup(tab0));
        TabGroupId tabGroupId = tab0.getTabGroupId();
        assertNotNull(tabGroupId);

        // Verify that a suggested color is saved when a group is created.
        int storedColor =
                TabGroupVisualDataStore.getTabGroupColor(mCollectionModel.getProfile(), tabGroupId);
        assertNotEquals(TabGroupColorUtils.INVALID_COLOR_ID, storedColor);

        final String testTitle = "Test Title";
        CallbackHelper titleChangedHelper = new CallbackHelper();
        TabGroupObserver titleObserver =
                new TabGroupObserver() {
                    @Override
                    public void didChangeTabGroupTitle(TabGroupId id, String newTitle) {
                        assertEquals(tabGroupId, id);
                        assertEquals(testTitle, newTitle);
                        titleChangedHelper.notifyCalled();
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addTabGroupObserver(titleObserver);
                    try {
                        mCollectionModel.setTabGroupTitle(tabGroupId, testTitle);
                        assertEquals(testTitle, mCollectionModel.getTabGroupTitle(tabGroupId));
                    } finally {
                        mCollectionModel.removeTabGroupObserver(titleObserver);
                    }
                });
        titleChangedHelper.waitForOnly("setTabGroupTitle failed");

        CallbackHelper titleDeletedHelper = new CallbackHelper();
        TabGroupObserver titleDeleteObserver =
                new TabGroupObserver() {
                    @Override
                    public void didChangeTabGroupTitle(TabGroupId id, String newTitle) {
                        assertEquals(tabGroupId, id);
                        assertEquals(UNSET_TAB_GROUP_TITLE, newTitle);
                        titleDeletedHelper.notifyCalled();
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addTabGroupObserver(titleDeleteObserver);
                    try {
                        mCollectionModel.deleteTabGroupTitle(tabGroupId);
                        assertEquals(
                                UNSET_TAB_GROUP_TITLE,
                                mCollectionModel.getTabGroupTitle(tabGroupId));
                    } finally {
                        mCollectionModel.removeTabGroupObserver(titleDeleteObserver);
                    }
                });
        titleDeletedHelper.waitForOnly("deleteTabGroupTitle failed");

        final int testColor = TabGroupColorId.BLUE;
        CallbackHelper colorChangedHelper = new CallbackHelper();
        TabGroupObserver colorObserver =
                new TabGroupObserver() {
                    @Override
                    public void didChangeTabGroupColor(TabGroupId id, int newColor) {
                        assertEquals(tabGroupId, id);
                        assertEquals(testColor, newColor);
                        colorChangedHelper.notifyCalled();
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addTabGroupObserver(colorObserver);
                    try {
                        mCollectionModel.setTabGroupColor(tabGroupId, testColor);
                        assertEquals(testColor, mCollectionModel.getTabGroupColor(tabGroupId));
                        assertEquals(
                                testColor,
                                mCollectionModel.getTabGroupColorWithFallback(tabGroupId));
                    } finally {
                        mCollectionModel.removeTabGroupObserver(colorObserver);
                    }
                });
        colorChangedHelper.waitForOnly("setTabGroupColor failed");

        CallbackHelper collapsedChangedHelper = new CallbackHelper();
        TabGroupObserver collapsedObserver =
                new TabGroupObserver() {
                    @Override
                    public void didChangeTabGroupCollapsed(
                            TabGroupId id, boolean isCollapsed, boolean animate) {
                        assertEquals(tabGroupId, id);
                        assertTrue(isCollapsed);
                        assertFalse(animate);
                        collapsedChangedHelper.notifyCalled();
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addTabGroupObserver(collapsedObserver);
                    try {
                        mCollectionModel.setTabGroupCollapsed(
                                tabGroupId, /* isCollapsed= */ true, /* animate= */ false);
                        assertTrue(mCollectionModel.getTabGroupCollapsed(tabGroupId));
                    } finally {
                        mCollectionModel.removeTabGroupObserver(collapsedObserver);
                    }
                });
        collapsedChangedHelper.waitForOnly("setTabGroupCollapsed true failed");

        CallbackHelper collapsedDeletedHelper = new CallbackHelper();
        TabGroupObserver collapsedDeleteObserver =
                new TabGroupObserver() {
                    @Override
                    public void didChangeTabGroupCollapsed(
                            TabGroupId id, boolean isCollapsed, boolean animate) {
                        assertEquals(tabGroupId, id);
                        assertFalse(isCollapsed);
                        assertFalse(animate);
                        collapsedDeletedHelper.notifyCalled();
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addTabGroupObserver(collapsedDeleteObserver);
                    try {
                        mCollectionModel.setTabGroupCollapsed(tabGroupId, /* isCollapsed= */ false);
                        assertFalse(mCollectionModel.getTabGroupCollapsed(tabGroupId));
                    } finally {
                        mCollectionModel.removeTabGroupObserver(collapsedDeleteObserver);
                    }
                });
        collapsedDeletedHelper.waitForOnly("setTabGroupCollapsed failed");
    }

    @Test
    @MediumTest
    public void testSetIndex_ExpandsCollapsedTabGroup() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabGroupId tabGroupId = mCollectionModel.createTabGroup(List.of(tab1, tab2));
                    assertNotNull(tabGroupId);
                    mCollectionModel.setIndex(
                            mCollectionModel.indexOf(tab0), TabSelectionType.FROM_USER);
                    mCollectionModel.setTabGroupCollapsed(tabGroupId, /* isCollapsed= */ true);
                    assertTrue(mCollectionModel.getTabGroupCollapsed(tabGroupId));

                    mCollectionModel.setIndex(
                            mCollectionModel.indexOf(tab2), TabSelectionType.FROM_USER);
                    assertEquals(tab2, mCollectionModel.getCurrentTabSupplier().get());
                    assertFalse(
                            "Selecting a tab should expand its collapsed group.",
                            mCollectionModel.getTabGroupCollapsed(tabGroupId));
                });
    }

    @Test
    @MediumTest
    public void testCloseTab_InGroupThatWasCollapsed_SelectsTabInSameGroup() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        Tab tab4 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3, tab4));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabGroupId groupA = mCollectionModel.createTabGroup(List.of(tab1, tab2));
                    TabGroupId groupB = mCollectionModel.createTabGroup(List.of(tab3, tab4));
                    assertNotNull(groupA);
                    assertNotNull(groupB);
                    mCollectionModel.setIndex(
                            mCollectionModel.indexOf(tab0), TabSelectionType.FROM_USER);
                    mCollectionModel.setTabGroupCollapsed(groupA, /* isCollapsed= */ true);

                    // Select the last tab in the collapsed group, then close it.
                    mCollectionModel.setIndex(
                            mCollectionModel.indexOf(tab2), TabSelectionType.FROM_USER);
                    mCollectionModel.closeTabs(
                            TabClosureParams.closeTab(tab2).allowUndo(false).build());

                    assertEquals(
                            "Expected the remaining tab in the same group to be selected.",
                            tab1,
                            mCollectionModel.getCurrentTabSupplier().get());
                });
    }

    @Test
    @MediumTest
    @UiThreadTest
    public void testSetTabGroupVisualData() {
        Tab tab0 = getTabAt(0);
        mCollectionModel.createSingleTabGroup(tab0);
        TabGroupId tabGroupId = tab0.getTabGroupId();
        assertNotNull(tabGroupId);

        final String newTitle = "Visual Data Title";
        final int newColor = TabGroupColorId.RED;
        final boolean newCollapsed = true;

        CallbackHelper titleCallback = new CallbackHelper();
        CallbackHelper colorCallback = new CallbackHelper();
        CallbackHelper collapsedCallback = new CallbackHelper();

        TabGroupObserver observer =
                new TabGroupObserver() {
                    @Override
                    public void didChangeTabGroupTitle(TabGroupId groupTitleId, String groupTitle) {
                        if (!tabGroupId.equals(groupTitleId)) return;

                        assertEquals(newTitle, groupTitle);
                        titleCallback.notifyCalled();
                    }

                    @Override
                    public void didChangeTabGroupColor(TabGroupId groupColorId, int groupColor) {
                        if (!tabGroupId.equals(groupColorId)) return;

                        assertEquals(newColor, groupColor);
                        colorCallback.notifyCalled();
                    }

                    @Override
                    public void didChangeTabGroupCollapsed(
                            TabGroupId groupCollapsedId, boolean isCollapsed, boolean animate) {
                        if (!tabGroupId.equals(groupCollapsedId)) return;

                        assertEquals(newCollapsed, isCollapsed);
                        assertFalse(animate);
                        collapsedCallback.notifyCalled();
                    }
                };

        mCollectionModel.addTabGroupObserver(observer);

        try {
            mCollectionModel.setTabGroupVisualData(tabGroupId, newTitle, newColor, newCollapsed);

            assertEquals(
                    newTitle,
                    TabGroupVisualDataStore.getTabGroupTitle(
                            mCollectionModel.getProfile(), tabGroupId));
            assertEquals(
                    newColor,
                    TabGroupVisualDataStore.getTabGroupColor(
                            mCollectionModel.getProfile(), tabGroupId));
            assertEquals(
                    newCollapsed,
                    TabGroupVisualDataStore.getTabGroupCollapsed(
                            mCollectionModel.getProfile(), tabGroupId));

            assertEquals(newTitle, mCollectionModel.getTabGroupTitle(tabGroupId));
            assertEquals(newColor, mCollectionModel.getTabGroupColor(tabGroupId));
            assertEquals(newCollapsed, mCollectionModel.getTabGroupCollapsed(tabGroupId));

            assertEquals(1, titleCallback.getCallCount());
            assertEquals(1, colorCallback.getCallCount());
            assertEquals(1, collapsedCallback.getCallCount());
        } finally {
            mCollectionModel.removeTabGroupObserver(observer);
        }
    }

    @Test
    @MediumTest
    @UiThreadTest
    public void testSetTabGroupVisualData_NoOpWhenUnchanged() {
        Tab tab0 = getTabAt(0);
        mCollectionModel.createSingleTabGroup(tab0);
        TabGroupId tabGroupId = tab0.getTabGroupId();
        assertNotNull(tabGroupId);

        final String title = "Initial Title";
        final int color = TabGroupColorId.BLUE;
        final boolean collapsed = false;

        mCollectionModel.setTabGroupVisualData(tabGroupId, title, color, collapsed);

        CallbackHelper callbackHelper = new CallbackHelper();
        TabGroupObserver observer =
                new TabGroupObserver() {
                    @Override
                    public void didChangeTabGroupTitle(TabGroupId groupTitleId, String groupTitle) {
                        callbackHelper.notifyCalled();
                    }

                    @Override
                    public void didChangeTabGroupColor(TabGroupId groupColorId, int groupColor) {
                        callbackHelper.notifyCalled();
                    }

                    @Override
                    public void didChangeTabGroupCollapsed(
                            TabGroupId groupCollapsedId, boolean isCollapsed, boolean animate) {
                        callbackHelper.notifyCalled();
                    }
                };
        mCollectionModel.addTabGroupObserver(observer);

        try {
            mCollectionModel.setTabGroupVisualData(tabGroupId, title, color, collapsed);
            assertEquals(
                    "Observers should not be called when values are unchanged",
                    0,
                    callbackHelper.getCallCount());

            mCollectionModel.setTabGroupTitle(tabGroupId, title);
            assertEquals(0, callbackHelper.getCallCount());

            mCollectionModel.setTabGroupColor(tabGroupId, color);
            assertEquals(0, callbackHelper.getCallCount());

            mCollectionModel.setTabGroupCollapsed(tabGroupId, collapsed, /* animate= */ false);
            assertEquals(0, callbackHelper.getCallCount());

            mCollectionModel.setTabGroupTitle(tabGroupId, "New Title");
            assertEquals(
                    "Observer should be called exactly once for the changed title",
                    1,
                    callbackHelper.getCallCount());
        } finally {
            mCollectionModel.removeTabGroupObserver(observer);
        }
    }

    @Test
    @MediumTest
    @UiThreadTest
    public void testSetTabGroupVisualData_FlushesCacheEvenIfUnchanged() {
        Tab tab0 = getTabAt(0);
        mCollectionModel.createSingleTabGroup(tab0);
        TabGroupId tabGroupId = tab0.getTabGroupId();
        assertNotNull(tabGroupId);

        String staleTitle = "Stale Title";
        mCollectionModel.setTabGroupTitle(tabGroupId, staleTitle);

        String freshTitle = "Fresh Title";
        when(mTabGroupCollectionData.getTabGroupId()).thenReturn(tabGroupId);
        when(mTabGroupCollectionData.getTitle()).thenReturn(freshTitle);
        when(mTabGroupCollectionData.getColor()).thenReturn(TabGroupColorId.GREY);
        when(mTabGroupCollectionData.isCollapsed()).thenReturn(false);

        TabGroupVisualDataStore.cacheGroups(
                mCollectionModel.getProfile(),
                new TabGroupCollectionData[] {mTabGroupCollectionData});

        assertEquals(
                freshTitle,
                TabGroupVisualDataStore.getTabGroupTitle(
                        mCollectionModel.getProfile(), tabGroupId));

        mCollectionModel.setTabGroupTitle(tabGroupId, freshTitle);

        TabGroupVisualDataStore.removeCachedGroups(
                mCollectionModel.getProfile(),
                new TabGroupCollectionData[] {mTabGroupCollectionData});

        assertEquals(
                "SharedPreferences should be updated to match the cache/input",
                freshTitle,
                TabGroupVisualDataStore.getTabGroupTitle(
                        mCollectionModel.getProfile(), tabGroupId));
    }

    @Test
    @MediumTest
    @UiThreadTest
    public void testSetTabGroupTitle_Delete() {
        Tab tab0 = getTabAt(0);
        mCollectionModel.createSingleTabGroup(tab0);
        TabGroupId tabGroupId = tab0.getTabGroupId();
        assertNotNull(tabGroupId);

        String title = "My Title";
        mCollectionModel.setTabGroupTitle(tabGroupId, title);
        assertEquals(
                "Native title should be set", title, mCollectionModel.getTabGroupTitle(tabGroupId));
        assertEquals(
                "Store title should be set",
                title,
                TabGroupVisualDataStore.getTabGroupTitle(
                        mCollectionModel.getProfile(), tabGroupId));

        mCollectionModel.setTabGroupTitle(tabGroupId, UNSET_TAB_GROUP_TITLE);

        assertEquals(
                "Native title should be cleared (unset)",
                UNSET_TAB_GROUP_TITLE,
                mCollectionModel.getTabGroupTitle(tabGroupId));

        assertEquals(
                "Store title should be deleted (unset)",
                UNSET_TAB_GROUP_TITLE,
                TabGroupVisualDataStore.getTabGroupTitle(
                        mCollectionModel.getProfile(), tabGroupId));
    }

    @Test
    @MediumTest
    @UiThreadTest
    public void testSetTabGroupTitle_RevertUpdate() {
        Tab tab0 = getTabAt(0);
        mCollectionModel.createSingleTabGroup(tab0);
        TabGroupId tabGroupId = tab0.getTabGroupId();
        assertNotNull(tabGroupId);

        final String titleA = "Title A";
        final String titleB = "Title B";

        mCollectionModel.setTabGroupTitle(tabGroupId, titleA);
        assertEquals(titleA, mCollectionModel.getTabGroupTitle(tabGroupId));

        mCollectionModel.setTabGroupTitle(tabGroupId, titleB);
        assertEquals(titleB, mCollectionModel.getTabGroupTitle(tabGroupId));

        mCollectionModel.setTabGroupTitle(tabGroupId, titleA);

        assertEquals(
                "Title should be reverted to A",
                titleA,
                mCollectionModel.getTabGroupTitle(tabGroupId));
    }

    @Test
    @MediumTest
    @UiThreadTest
    public void testSetTabGroupTitle_RevertUpdateWithStaleCache() {
        Tab tab0 = getTabAt(0);
        mCollectionModel.createSingleTabGroup(tab0);
        TabGroupId tabGroupId = tab0.getTabGroupId();
        assertNotNull(tabGroupId);

        final String titleA = "Title A";
        final String titleB = "Title B";

        mCollectionModel.setTabGroupTitle(tabGroupId, titleA);
        assertEquals(titleA, mCollectionModel.getTabGroupTitle(tabGroupId));

        when(mTabGroupCollectionData.getTabGroupId()).thenReturn(tabGroupId);
        when(mTabGroupCollectionData.getTitle()).thenReturn(titleA);
        when(mTabGroupCollectionData.getColor()).thenReturn(TabGroupColorId.GREY);
        when(mTabGroupCollectionData.isCollapsed()).thenReturn(false);

        TabGroupVisualDataStore.cacheGroups(
                mCollectionModel.getProfile(),
                new TabGroupCollectionData[] {mTabGroupCollectionData});

        try {
            mCollectionModel.setTabGroupTitle(tabGroupId, titleB);

            assertEquals(
                    "Native should be updated to B",
                    titleB,
                    mCollectionModel.getTabGroupTitle(tabGroupId));

            mCollectionModel.setTabGroupTitle(tabGroupId, titleA);

            assertEquals(
                    "Native should be reverted to A",
                    titleA,
                    mCollectionModel.getTabGroupTitle(tabGroupId));

        } finally {
            TabGroupVisualDataStore.removeCachedGroups(
                    mCollectionModel.getProfile(),
                    new TabGroupCollectionData[] {mTabGroupCollectionData});
        }
    }

    @Test
    @MediumTest
    @UiThreadTest
    public void testSetTabGroupVisualData_InvalidColorId() {
        Tab tab0 = getTabAt(0);
        mCollectionModel.createSingleTabGroup(tab0);
        TabGroupId tabGroupId = tab0.getTabGroupId();
        assertNotNull(tabGroupId);

        final String newTitle = "Visual Data Title";
        final int newColor = TabGroupColorUtils.INVALID_COLOR_ID;
        final boolean newCollapsed = true;

        CallbackHelper colorCallback = new CallbackHelper();

        TabGroupObserver observer =
                new TabGroupObserver() {
                    @Override
                    public void didChangeTabGroupColor(TabGroupId groupColorId, int groupColor) {
                        if (!tabGroupId.equals(groupColorId)) return;

                        assertEquals(TabGroupColorId.GREY, groupColor);
                        colorCallback.notifyCalled();
                    }
                };

        mCollectionModel.addTabGroupObserver(observer);

        try {
            mCollectionModel.setTabGroupVisualData(tabGroupId, newTitle, newColor, newCollapsed);

            assertEquals(
                    TabGroupColorUtils.INVALID_COLOR_ID,
                    TabGroupVisualDataStore.getTabGroupColor(
                            mCollectionModel.getProfile(), tabGroupId));

            assertEquals(TabGroupColorId.GREY, mCollectionModel.getTabGroupColor(tabGroupId));

            assertEquals(1, colorCallback.getCallCount());
        } finally {
            mCollectionModel.removeTabGroupObserver(observer);
        }
    }

    @Test
    @MediumTest
    @UiThreadTest
    public void testSetTabGroupVisualData_EmptyTitle() {
        Tab tab0 = getTabAt(0);
        mCollectionModel.createSingleTabGroup(tab0);
        TabGroupId tabGroupId = tab0.getTabGroupId();
        assertNotNull(tabGroupId);

        mCollectionModel.setTabGroupTitle(tabGroupId, "Some Title");

        final String newTitle = "";
        final int newColor = TabGroupColorId.RED;
        final boolean newCollapsed = true;

        CallbackHelper titleCallback = new CallbackHelper();

        TabGroupObserver observer =
                new TabGroupObserver() {
                    @Override
                    public void didChangeTabGroupTitle(TabGroupId groupTitleId, String groupTitle) {
                        if (!tabGroupId.equals(groupTitleId)) return;

                        assertEquals(UNSET_TAB_GROUP_TITLE, groupTitle);
                        titleCallback.notifyCalled();
                    }
                };

        mCollectionModel.addTabGroupObserver(observer);

        try {
            mCollectionModel.setTabGroupVisualData(tabGroupId, newTitle, newColor, newCollapsed);

            assertEquals(
                    UNSET_TAB_GROUP_TITLE,
                    TabGroupVisualDataStore.getTabGroupTitle(
                            mCollectionModel.getProfile(), tabGroupId));

            assertEquals(UNSET_TAB_GROUP_TITLE, mCollectionModel.getTabGroupTitle(tabGroupId));

            assertEquals(1, titleCallback.getCallCount());
        } finally {
            mCollectionModel.removeTabGroupObserver(observer);
        }
    }

    @Test
    @MediumTest
    @UiThreadTest
    public void testSetTabGroupVisualData_FlushesCacheEvenIfUnchanged_AllProperties() {
        Tab tab0 = getTabAt(0);
        mCollectionModel.createSingleTabGroup(tab0);
        TabGroupId tabGroupId = tab0.getTabGroupId();
        assertNotNull(tabGroupId);

        final String title = "Cached Title";
        final int color = TabGroupColorId.RED;
        final boolean collapsed = true;

        when(mTabGroupCollectionData.getTabGroupId()).thenReturn(tabGroupId);
        when(mTabGroupCollectionData.getTitle()).thenReturn(title);
        when(mTabGroupCollectionData.getColor()).thenReturn(color);
        when(mTabGroupCollectionData.isCollapsed()).thenReturn(collapsed);

        TabGroupVisualDataStore.cacheGroups(
                mCollectionModel.getProfile(),
                new TabGroupCollectionData[] {mTabGroupCollectionData});

        try {
            mCollectionModel.setTabGroupVisualData(tabGroupId, title, color, collapsed);

            assertFalse(
                    TabGroupVisualDataStore.isTabGroupCachedForRestore(
                            mCollectionModel.getProfile(), tabGroupId));

            assertEquals(
                    "SharedPreferences should be updated to match the cache/input",
                    title,
                    TabGroupVisualDataStore.getTabGroupTitle(
                            mCollectionModel.getProfile(), tabGroupId));
            assertEquals(
                    "SharedPreferences should be updated to match the cache/input",
                    color,
                    TabGroupVisualDataStore.getTabGroupColor(
                            mCollectionModel.getProfile(), tabGroupId));
            assertEquals(
                    "SharedPreferences should be updated to match the cache/input",
                    collapsed,
                    TabGroupVisualDataStore.getTabGroupCollapsed(
                            mCollectionModel.getProfile(), tabGroupId));
        } finally {
            TabGroupVisualDataStore.removeCachedGroups(
                    mCollectionModel.getProfile(),
                    new TabGroupCollectionData[] {mTabGroupCollectionData});
        }
    }

    @Test
    @MediumTest
    public void testCloseTabGroup_VisualDataRemoved() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        createTab();
        mergeListOfTabsToGroup(List.of(tab0, tab1), tab0);
        TabGroupId groupId = tab0.getTabGroupId();
        assertNotNull(groupId);

        CallbackHelper didRemoveTabGroupHelper = new CallbackHelper();
        TabGroupObserver observer =
                new TabGroupObserver() {
                    @Override
                    public void didRemoveTabGroup(
                            TabGroupId tabGroupId, @DidRemoveTabGroupReason int reason) {
                        assertEquals(groupId, tabGroupId);
                        assertEquals(DidRemoveTabGroupReason.CLOSE, reason);
                        didRemoveTabGroupHelper.notifyCalled();
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.addTabGroupObserver(observer));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    String title = "Test title";
                    mCollectionModel.setTabGroupTitle(groupId, title);
                    mCollectionModel.setTabGroupColor(groupId, TabGroupColorId.BLUE);
                    mCollectionModel.setTabGroupCollapsed(
                            groupId, /* isCollapsed= */ true, /* animate= */ false);

                    assertEquals(
                            title,
                            TabGroupVisualDataStore.getTabGroupTitle(
                                    mCollectionModel.getProfile(), groupId));
                    assertEquals(
                            TabGroupColorId.BLUE,
                            TabGroupVisualDataStore.getTabGroupColor(
                                    mCollectionModel.getProfile(), groupId));
                    assertTrue(
                            TabGroupVisualDataStore.getTabGroupCollapsed(
                                    mCollectionModel.getProfile(), groupId));

                    mCollectionModel.closeTabs(
                            TabClosureParams.closeTabs(List.of(tab0, tab1))
                                    .allowUndo(false)
                                    .build());

                    assertFalse(mCollectionModel.containsTabGroup(groupId));
                    assertEquals(
                            UNSET_TAB_GROUP_TITLE,
                            TabGroupVisualDataStore.getTabGroupTitle(
                                    mCollectionModel.getProfile(), groupId));
                    assertEquals(
                            TabGroupColorUtils.INVALID_COLOR_ID,
                            TabGroupVisualDataStore.getTabGroupColor(
                                    mCollectionModel.getProfile(), groupId));
                    assertFalse(
                            TabGroupVisualDataStore.getTabGroupCollapsed(
                                    mCollectionModel.getProfile(), groupId));
                });

        didRemoveTabGroupHelper.waitForOnly();
        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.removeTabGroupObserver(observer));
    }

    @Test
    @MediumTest
    public void testRepresentativeTabLogic() {
        // Setup: tab0, {tab1, tab3} (in group), tab2
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab1, tab3),
                            tab1,
                            /* notify= */ TabGroupMergeNotificationType.DONT_NOTIFY);
                });
        assertTabsInOrderAre(List.of(tab0, tab1, tab3, tab2));
        TabGroupId tab1GroupId = tab1.getTabGroupId();
        assertNotNull(tab1GroupId);

        List<Tab> representativeTabs =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mCollectionModel.getRepresentativeTabList());
        assertEquals(3, representativeTabs.size());
        assertEquals(tab0, representativeTabs.get(0));
        assertEquals(tab3, representativeTabs.get(1));
        assertEquals(tab2, representativeTabs.get(2));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(3, mCollectionModel.getIndividualTabAndGroupCount());

                    assertEquals(tab0, mCollectionModel.getRepresentativeTabAt(0));
                    assertEquals(tab3, mCollectionModel.getRepresentativeTabAt(1));
                    assertEquals(tab2, mCollectionModel.getRepresentativeTabAt(2));
                    assertNull(mCollectionModel.getRepresentativeTabAt(3));
                    assertNull(mCollectionModel.getRepresentativeTabAt(-1));
                    assertEquals(0, mCollectionModel.representativeIndexOf(tab0));
                    assertEquals(1, mCollectionModel.representativeIndexOf(tab1));
                    assertEquals(1, mCollectionModel.representativeIndexOf(tab3));
                    assertEquals(2, mCollectionModel.representativeIndexOf(tab2));
                    assertEquals(
                            TabList.INVALID_TAB_INDEX,
                            mCollectionModel.representativeIndexOf(null));
                });
    }

    @Test
    @MediumTest
    public void testGetGroupLastShownTabId() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.createSingleTabGroup(tab0);
                    TabGroupId tab0GroupId = tab0.getTabGroupId();
                    assertNotNull(tab0GroupId);

                    assertEquals(
                            tab0.getId(), mCollectionModel.getGroupLastShownTabId(tab0GroupId));

                    mCollectionModel.setIndex(1, TabSelectionType.FROM_USER);
                    assertEquals(tab1, mCollectionModel.getCurrentTabSupplier().get());
                    assertEquals(
                            tab0.getId(), mCollectionModel.getGroupLastShownTabId(tab0GroupId));

                    assertEquals(Tab.INVALID_TAB_ID, mCollectionModel.getGroupLastShownTabId(null));
                    assertEquals(
                            Tab.INVALID_TAB_ID,
                            mCollectionModel.getGroupLastShownTabId(TabGroupId.generateNew()));
                });
    }

    @Test
    @MediumTest
    public void testGetLazyAllTabGroupIds() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        Tab tab4 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3, tab4));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Create group 1 with tab0, tab1.
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab0, tab1),
                            tab0,
                            /* notify= */ TabGroupMergeNotificationType.DONT_NOTIFY);
                    TabGroupId groupId1 = tab0.getTabGroupId();
                    assertNotNull(groupId1);

                    // Create group 2 with tab2, tab3.
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab2, tab3),
                            tab2,
                            /* notify= */ TabGroupMergeNotificationType.DONT_NOTIFY);
                    TabGroupId groupId2 = tab2.getTabGroupId();
                    assertNotNull(groupId2);

                    // Case 1: No exclusions, no pending closures. (Fast path)
                    Set<TabGroupId> allGroupIds =
                            mCollectionModel
                                    .getLazyAllTabGroupIds(
                                            Collections.emptyList(),
                                            /* includePendingClosures= */ false)
                                    .get();
                    assertEquals(2, allGroupIds.size());
                    assertTrue(allGroupIds.contains(groupId1));
                    assertTrue(allGroupIds.contains(groupId2));

                    // Case 2: No exclusions, with pending closures. (Slow path, but same result)
                    allGroupIds =
                            mCollectionModel
                                    .getLazyAllTabGroupIds(
                                            Collections.emptyList(),
                                            /* includePendingClosures= */ true)
                                    .get();
                    assertEquals(2, allGroupIds.size());
                    assertTrue(allGroupIds.contains(groupId1));
                    assertTrue(allGroupIds.contains(groupId2));

                    // Case 3: Exclude one tab from a group.
                    Set<TabGroupId> groupIdsWithExclusion =
                            mCollectionModel
                                    .getLazyAllTabGroupIds(
                                            List.of(tab0), /* includePendingClosures= */ false)
                                    .get();
                    assertEquals(2, groupIdsWithExclusion.size());
                    assertTrue(groupIdsWithExclusion.contains(groupId1));
                    assertTrue(groupIdsWithExclusion.contains(groupId2));

                    // Case 4: Exclude all tabs from a group.
                    groupIdsWithExclusion =
                            mCollectionModel
                                    .getLazyAllTabGroupIds(
                                            List.of(tab0, tab1),
                                            /* includePendingClosures= */ false)
                                    .get();
                    assertEquals(1, groupIdsWithExclusion.size());
                    assertFalse(groupIdsWithExclusion.contains(groupId1));
                    assertTrue(groupIdsWithExclusion.contains(groupId2));

                    // Case 5: Exclude all tabs from a group, with pending closures.
                    groupIdsWithExclusion =
                            mCollectionModel
                                    .getLazyAllTabGroupIds(
                                            List.of(tab0, tab1), /* includePendingClosures= */ true)
                                    .get();
                    assertEquals(1, groupIdsWithExclusion.size());
                    assertFalse(groupIdsWithExclusion.contains(groupId1));
                    assertTrue(groupIdsWithExclusion.contains(groupId2));

                    // Case 6: Exclude an ungrouped tab.
                    groupIdsWithExclusion =
                            mCollectionModel
                                    .getLazyAllTabGroupIds(
                                            List.of(tab4), /* includePendingClosures= */ false)
                                    .get();
                    assertEquals(2, groupIdsWithExclusion.size());
                    assertTrue(groupIdsWithExclusion.contains(groupId1));
                    assertTrue(groupIdsWithExclusion.contains(groupId2));
                });
    }

    @Test
    @MediumTest
    public void testMergeListOfTabsToGroup_CreateNewGroup() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1));

        CallbackHelper onTabGroupCreatedHelper = new CallbackHelper();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabGroupObserver observer =
                            new TabGroupObserver() {
                                @Override
                                public void onTabGroupCreated(TabGroupId tabGroupId) {
                                    assertEquals(tab0.getTabGroupId(), tabGroupId);
                                    onTabGroupCreatedHelper.notifyCalled();
                                }
                            };
                    mCollectionModel.addTabGroupObserver(observer);
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab0, tab1),
                            tab0,
                            /* notify= */ TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                    mCollectionModel.removeTabGroupObserver(observer);

                    assertNotNull(tab0.getTabGroupId());
                    assertEquals(tab0.getTabGroupId(), tab1.getTabGroupId());
                    assertTabsInOrderAre(List.of(tab0, tab1));
                    assertEquals(2, mCollectionModel.getTabsInGroup(tab0.getTabGroupId()).size());
                });

        onTabGroupCreatedHelper.waitForOnly();
    }

    @Test
    @MediumTest
    public void testMergeListOfTabsToGroup_MergeIntoExistingGroup() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Create a group with tab0 and tab1.
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab0, tab1),
                            tab0,
                            /* notify= */ TabGroupMergeNotificationType.DONT_NOTIFY);
                    TabGroupId groupId = tab0.getTabGroupId();
                    assertNotNull(groupId);

                    // Merge tab2 into the group.
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab2),
                            tab0,
                            /* notify= */ TabGroupMergeNotificationType.DONT_NOTIFY);

                    assertEquals(groupId, tab2.getTabGroupId());
                    assertTabsInOrderAre(List.of(tab0, tab1, tab2));
                    assertEquals(3, mCollectionModel.getTabsInGroup(groupId).size());
                });
    }

    @Test
    @MediumTest
    public void testMergeListOfTabsToGroup_MergeGroupIntoGroup() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();

        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));

        CallbackHelper didRemoveTabGroupHelper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Create group 1 with tab0, tab1.
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab0, tab1),
                            tab0,
                            /* notify= */ TabGroupMergeNotificationType.DONT_NOTIFY);
                    TabGroupId groupId1 = tab0.getTabGroupId();
                    assertNotNull(groupId1);

                    // Create group 2 with tab2, tab3.
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab2, tab3),
                            tab2,
                            /* notify= */ TabGroupMergeNotificationType.DONT_NOTIFY);
                    TabGroupId groupId2 = tab2.getTabGroupId();
                    assertNotNull(groupId2);

                    TabGroupObserver observer =
                            new TabGroupObserver() {
                                @Override
                                public void didRemoveTabGroup(
                                        TabGroupId tabGroupId,
                                        @DidRemoveTabGroupReason int reason) {
                                    assertEquals(groupId1, tabGroupId);
                                    assertEquals(DidRemoveTabGroupReason.MERGE, reason);
                                    didRemoveTabGroupHelper.notifyCalled();
                                }
                            };
                    mCollectionModel.addTabGroupObserver(observer);

                    // Merge group 1 into group 2.
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab0, tab1),
                            tab2,
                            /* notify= */ TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);

                    mCollectionModel.removeTabGroupObserver(observer);

                    assertEquals(groupId2, tab0.getTabGroupId());
                    assertEquals(groupId2, tab1.getTabGroupId());
                    assertEquals(4, mCollectionModel.getTabsInGroup(groupId2).size());
                    assertFalse(mCollectionModel.containsTabGroup(groupId1));
                    assertTabsInOrderAre(List.of(tab2, tab3, tab0, tab1));
                });

        didRemoveTabGroupHelper.waitForOnly();
    }

    @Test
    @MediumTest
    public void testMergeListOfTabsToGroup_AdoptGroupId() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Create a group with tab1.
                    mCollectionModel.createSingleTabGroup(tab1);
                    TabGroupId groupId = tab1.getTabGroupId();
                    assertNotNull(groupId);

                    // Merge tab0 and tab1, with tab0 as destination. tab0 is not in a group.
                    // The new group should adopt tab1's group ID.
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab0, tab1),
                            tab0,
                            /* notify= */ TabGroupMergeNotificationType.DONT_NOTIFY);

                    assertEquals(groupId, tab0.getTabGroupId());
                    assertEquals(groupId, tab1.getTabGroupId());
                    assertEquals(2, mCollectionModel.getTabsInGroup(groupId).size());
                    assertTabsInOrderAre(List.of(tab0, tab1, tab2));
                });
    }

    @Test
    @MediumTest
    public void testCreateTabGroupForTabGroupSync() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabGroupId newGroupId = TabGroupId.generateNew();
                    mCollectionModel.createTabGroupForTabGroupSync(List.of(tab0, tab1), newGroupId);

                    assertEquals(newGroupId, tab0.getTabGroupId());
                    assertEquals(newGroupId, tab1.getTabGroupId());
                    List<Tab> tabsInGroup = mCollectionModel.getTabsInGroup(newGroupId);
                    assertEquals(2, tabsInGroup.size());
                    assertTrue(tabsInGroup.containsAll(List.of(tab0, tab1)));
                });
    }

    @Test
    @MediumTest
    public void testCreateTabGroupForTabGroupSync_FirstTabUngroupedSecondTabGrouped() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabGroupId newGroupId = TabGroupId.generateNew();
                    mCollectionModel.createTabGroupForTabGroupSync(List.of(tab1), newGroupId);

                    mCollectionModel.createTabGroupForTabGroupSync(List.of(tab0, tab1), newGroupId);

                    assertEquals(newGroupId, tab0.getTabGroupId());
                    assertEquals(newGroupId, tab1.getTabGroupId());
                    List<Tab> tabsInGroup = mCollectionModel.getTabsInGroup(newGroupId);
                    assertEquals(2, tabsInGroup.size());
                    assertTrue(tabsInGroup.containsAll(List.of(tab0, tab1)));
                });
    }

    @Test
    @MediumTest
    public void testMergeListOfTabsToGroup_SingleToSingle() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab0),
                            tab1,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);

                    assertNotNull(tab1.getTabGroupId());
                    assertEquals(tab1.getTabGroupId(), tab0.getTabGroupId());
                    assertEquals(2, mCollectionModel.getTabsInGroup(tab1.getTabGroupId()).size());
                    assertTabsInOrderAre(List.of(tab1, tab0));
                });
    }

    @Test
    @MediumTest
    public void testMergeListOfTabsToGroup_SingleToGroup() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab1, tab2), tab1, TabGroupMergeNotificationType.DONT_NOTIFY);
                    TabGroupId groupId = tab1.getTabGroupId();
                    assertNotNull(groupId);

                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab0),
                            tab1,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);

                    assertEquals(groupId, tab0.getTabGroupId());
                    assertEquals(3, mCollectionModel.getTabsInGroup(groupId).size());
                    assertTabsInOrderAre(List.of(tab1, tab2, tab0));
                });
    }

    @Test
    @MediumTest
    public void testMergeListOfTabsToGroup_GroupToSingle() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab0, tab1), tab0, TabGroupMergeNotificationType.DONT_NOTIFY);
                    TabGroupId groupId = tab0.getTabGroupId();
                    assertNotNull(groupId);

                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab0, tab1),
                            tab2,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);

                    assertEquals(groupId, tab2.getTabGroupId());
                    assertEquals(3, mCollectionModel.getTabsInGroup(groupId).size());
                    assertTabsInOrderAre(List.of(tab2, tab0, tab1));
                });
    }

    @Test
    @MediumTest
    public void testMergeListOfTabsToGroupInternal_MergeWithIndex() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        Tab tab4 = createTab();
        Tab tab5 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3, tab4, tab5));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.mergeListOfTabsToGroupInternal(
                            List.of(tab2, tab3),
                            tab2,
                            TabGroupMergeNotificationType.DONT_NOTIFY,
                            null,
                            null);
                    TabGroupId groupId = tab2.getTabGroupId();
                    assertNotNull(groupId);

                    mCollectionModel.mergeListOfTabsToGroupInternal(
                            List.of(tab1, tab5),
                            tab2,
                            TabGroupMergeNotificationType.DONT_NOTIFY,
                            /* indexInGroup= */ 1,
                            null);

                    assertEquals(
                            "mTab1 should have joined the group.", groupId, tab1.getTabGroupId());
                    assertEquals(
                            "mTab4 should have joined the group.", groupId, tab5.getTabGroupId());
                    assertTabsInOrderAre(List.of(tab0, tab2, tab1, tab5, tab3, tab4));
                });
    }

    @Test
    @MediumTest
    public void testMergeListOfTabsToGroupInternal_MergeToFront() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        Tab tab4 = createTab();
        Tab tab5 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3, tab4, tab5));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.mergeListOfTabsToGroupInternal(
                            List.of(tab2, tab3),
                            tab2,
                            TabGroupMergeNotificationType.DONT_NOTIFY,
                            null,
                            null);
                    TabGroupId groupId = tab2.getTabGroupId();
                    assertNotNull(groupId);

                    mCollectionModel.mergeListOfTabsToGroupInternal(
                            List.of(tab1, tab5),
                            tab2,
                            TabGroupMergeNotificationType.DONT_NOTIFY,
                            /* indexInGroup= */ 0,
                            null);

                    assertEquals(
                            "mTab1 should have joined the group.", groupId, tab1.getTabGroupId());
                    assertEquals(
                            "mTab4 should have joined the group.", groupId, tab5.getTabGroupId());
                    assertTabsInOrderAre(List.of(tab0, tab1, tab5, tab2, tab3, tab4));
                });
    }

    @Test
    @MediumTest
    public void testMergeListOfTabsToExistingGroup() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        Tab tab4 = createTab();
        Tab tab5 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3, tab4, tab5));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab2, tab3),
                            tab2,
                            /* notify= */ TabGroupMergeNotificationType.DONT_NOTIFY);
                    TabGroupId groupId = tab2.getTabGroupId();
                    assertNotNull(groupId);

                    // Merging into a non-existent group should no-op.
                    mCollectionModel.mergeListOfTabsToExistingGroup(
                            List.of(tab1),
                            TabGroupId.generateNew(),
                            /* indexInGroup= */ null,
                            TabGroupMergeNotificationType.DONT_NOTIFY);
                    assertNull(tab1.getTabGroupId());
                    assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3, tab4, tab5));

                    // Append tab5 to the end of the existing group.
                    mCollectionModel.mergeListOfTabsToExistingGroup(
                            List.of(tab5),
                            groupId,
                            /* indexInGroup= */ null,
                            TabGroupMergeNotificationType.DONT_NOTIFY);
                    assertEquals(groupId, tab5.getTabGroupId());
                    assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3, tab5, tab4));

                    // Insert tab1 at index 1 in the existing group.
                    mCollectionModel.mergeListOfTabsToExistingGroup(
                            List.of(tab1),
                            groupId,
                            /* indexInGroup= */ 1,
                            TabGroupMergeNotificationType.DONT_NOTIFY);
                    assertEquals(groupId, tab1.getTabGroupId());
                    assertTabsInOrderAre(List.of(tab0, tab2, tab1, tab3, tab5, tab4));
                });
    }

    @Test
    @MediumTest
    public void testMergeListOfTabsToGroupInternal_MergeTabsWhereTheyAre() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        Tab tab4 = createTab();
        Tab tab5 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3, tab4, tab5));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.mergeListOfTabsToGroupInternal(
                            List.of(tab1, tab2, tab3, tab4, tab5),
                            tab1,
                            TabGroupMergeNotificationType.DONT_NOTIFY,
                            null,
                            null);
                    TabGroupId groupId = tab1.getTabGroupId();
                    assertNotNull(groupId);

                    mCollectionModel.mergeListOfTabsToGroupInternal(
                            List.of(tab2, tab3, tab4),
                            tab2,
                            TabGroupMergeNotificationType.DONT_NOTIFY,
                            /* indexInGroup= */ 2,
                            null);

                    assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3, tab4, tab5));
                });
    }

    @Test
    @MediumTest
    public void testMergeListOfTabsToGroupInternal_CreateGroupAndShowUndoSnackbar()
            throws TimeoutException {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        Tab tab4 = createTab();
        Tab tab5 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3, tab4, tab5));

        AtomicReference<UndoGroupMetadata> undoGroupMetadataRef = new AtomicReference<>();
        CallbackHelper showUndoSnackbarHelper = new CallbackHelper();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabGroupObserver observer =
                            new TabGroupObserver() {
                                @Override
                                public void showUndoGroupSnackbar(
                                        UndoGroupMetadata undoGroupMetadata) {
                                    undoGroupMetadataRef.set(undoGroupMetadata);
                                    showUndoSnackbarHelper.notifyCalled();
                                }
                            };
                    mCollectionModel.addTabGroupObserver(observer);

                    mCollectionModel.mergeListOfTabsToGroupInternal(
                            List.of(tab1, tab2, tab3, tab4, tab5),
                            tab1,
                            TabGroupMergeNotificationType.NOTIFY_ALWAYS,
                            null,
                            null);
                    TabGroupId groupId = tab1.getTabGroupId();
                    assertNotNull(groupId);

                    mCollectionModel.removeTabGroupObserver(observer);
                });

        showUndoSnackbarHelper.waitForOnly();
        assertNotNull(undoGroupMetadataRef.get());
    }

    @Test
    @MediumTest
    public void testUndoGroupOperation_MergeGroupIntoGroup() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));

        AtomicReference<UndoGroupMetadata> undoGroupMetadataRef = new AtomicReference<>();
        CallbackHelper showUndoSnackbarHelper = new CallbackHelper();
        final String group1Title = "Group 1";
        final int group1Color = TabGroupColorId.BLUE;
        final String group2Title = "Group 2";
        final int group2Color = TabGroupColorId.RED;

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Create group 1 with tab0, tab1.
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab0, tab1),
                            tab0,
                            /* notify= */ TabGroupMergeNotificationType.DONT_NOTIFY);
                    TabGroupId groupId1 = tab0.getTabGroupId();
                    assertNotNull(groupId1);
                    mCollectionModel.setTabGroupTitle(groupId1, group1Title);
                    mCollectionModel.setTabGroupColor(groupId1, group1Color);

                    // Create group 2 with tab2, tab3.
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab2, tab3),
                            tab2,
                            /* notify= */ TabGroupMergeNotificationType.DONT_NOTIFY);
                    TabGroupId groupId2 = tab2.getTabGroupId();
                    assertNotNull(groupId2);
                    mCollectionModel.setTabGroupTitle(groupId2, group2Title);
                    mCollectionModel.setTabGroupColor(groupId2, group2Color);

                    assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));

                    TabGroupObserver observer =
                            new TabGroupObserver() {
                                @Override
                                public void showUndoGroupSnackbar(
                                        UndoGroupMetadata undoGroupMetadata) {
                                    undoGroupMetadataRef.set(undoGroupMetadata);
                                    showUndoSnackbarHelper.notifyCalled();
                                }
                            };
                    mCollectionModel.addTabGroupObserver(observer);

                    // Merge group 1 into group 2.
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab0, tab1),
                            tab2,
                            /* notify= */ TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);

                    mCollectionModel.removeTabGroupObserver(observer);

                    assertEquals(groupId2, tab0.getTabGroupId());
                    assertEquals(groupId2, tab1.getTabGroupId());
                    assertEquals(4, mCollectionModel.getTabsInGroup(groupId2).size());
                    assertTrue(mCollectionModel.detachedTabGroupExists(groupId1));
                    // The group is detached, but not closed yet. The containsTabGroup check is
                    // based on number of tabs so it will be false.
                    assertFalse(mCollectionModel.containsTabGroup(groupId1));
                    assertTabsInOrderAre(List.of(tab2, tab3, tab0, tab1));
                });

        showUndoSnackbarHelper.waitForOnly();
        assertNotNull(undoGroupMetadataRef.get());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.performUndoGroupOperation(undoGroupMetadataRef.get());

                    // State should be restored.
                    TabGroupId groupId1 = tab0.getTabGroupId();
                    TabGroupId groupId2 = tab2.getTabGroupId();
                    assertNotNull(groupId1);
                    assertNotNull(groupId2);
                    assertNotEquals(groupId1, groupId2);
                    assertEquals(groupId1, tab1.getTabGroupId());
                    assertEquals(groupId2, tab3.getTabGroupId());
                    assertEquals(2, mCollectionModel.getTabsInGroup(groupId1).size());
                    assertEquals(2, mCollectionModel.getTabsInGroup(groupId2).size());
                    assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));

                    // Visual data should be restored.
                    assertEquals(group1Title, mCollectionModel.getTabGroupTitle(groupId1));
                    assertEquals(group1Color, mCollectionModel.getTabGroupColor(groupId1));
                    assertEquals(group2Title, mCollectionModel.getTabGroupTitle(groupId2));
                    assertEquals(group2Color, mCollectionModel.getTabGroupColor(groupId2));
                });
    }

    @Test
    @MediumTest
    public void testUndoGroupOperation_GroupIntoSingleTab() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        Tab tab4 = createTab();
        Tab tab5 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3, tab4, tab5));

        AtomicReference<UndoGroupMetadata> undoGroupMetadataRef = new AtomicReference<>();
        CallbackHelper showUndoSnackbarHelper = new CallbackHelper();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Create group with tab1, tab2.
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab2, tab3, tab4),
                            tab2,
                            /* notify= */ TabGroupMergeNotificationType.DONT_NOTIFY);
                    TabGroupId groupId = tab2.getTabGroupId();
                    assertNotNull(groupId);
                    assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3, tab4, tab5));

                    TabGroupObserver observer =
                            new TabGroupObserver() {
                                @Override
                                public void showUndoGroupSnackbar(
                                        UndoGroupMetadata undoGroupMetadata) {
                                    undoGroupMetadataRef.set(undoGroupMetadata);
                                    showUndoSnackbarHelper.notifyCalled();
                                }
                            };
                    mCollectionModel.addTabGroupObserver(observer);

                    // Merge group into the tab.
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab2, tab3, tab4),
                            tab0,
                            /* notify= */ TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);

                    mCollectionModel.removeTabGroupObserver(observer);

                    assertEquals(groupId, tab0.getTabGroupId());
                    assertEquals(4, mCollectionModel.getTabsInGroup(groupId).size());
                    assertTabsInOrderAre(List.of(tab0, tab2, tab3, tab4, tab1, tab5));
                });

        showUndoSnackbarHelper.waitForOnly();
        assertNotNull(undoGroupMetadataRef.get());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.performUndoGroupOperation(undoGroupMetadataRef.get());

                    // State should be restored.
                    TabGroupId groupId = tab2.getTabGroupId();
                    assertNull(tab0.getTabGroupId());
                    assertNull(tab1.getTabGroupId());
                    assertNull(tab5.getTabGroupId());
                    assertNotNull(groupId);
                    assertEquals(groupId, tab3.getTabGroupId());
                    assertEquals(groupId, tab4.getTabGroupId());
                    assertEquals(3, mCollectionModel.getTabsInGroup(groupId).size());
                    assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3, tab4, tab5));
                });
    }

    @Test
    @MediumTest
    public void testUndoGroupOperation_SingleTabIntoGroup() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        AtomicReference<UndoGroupMetadata> undoGroupMetadataRef = new AtomicReference<>();
        CallbackHelper showUndoSnackbarHelper = new CallbackHelper();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Create group with tab1, tab2.
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab1, tab2),
                            tab1,
                            /* notify= */ TabGroupMergeNotificationType.DONT_NOTIFY);
                    TabGroupId groupId = tab1.getTabGroupId();
                    assertNotNull(groupId);
                    assertTabsInOrderAre(List.of(tab0, tab1, tab2));

                    TabGroupObserver observer =
                            new TabGroupObserver() {
                                @Override
                                public void showUndoGroupSnackbar(
                                        UndoGroupMetadata undoGroupMetadata) {
                                    undoGroupMetadataRef.set(undoGroupMetadata);
                                    showUndoSnackbarHelper.notifyCalled();
                                }
                            };
                    mCollectionModel.addTabGroupObserver(observer);

                    // Merge tab0 into the group.
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab0),
                            tab1,
                            /* notify= */ TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);

                    mCollectionModel.removeTabGroupObserver(observer);

                    assertEquals(groupId, tab0.getTabGroupId());
                    assertEquals(3, mCollectionModel.getTabsInGroup(groupId).size());
                    assertTabsInOrderAre(List.of(tab1, tab2, tab0));
                });

        showUndoSnackbarHelper.waitForOnly();
        assertNotNull(undoGroupMetadataRef.get());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.performUndoGroupOperation(undoGroupMetadataRef.get());

                    // State should be restored.
                    TabGroupId groupId = tab1.getTabGroupId();
                    assertNull(tab0.getTabGroupId());
                    assertNotNull(groupId);
                    assertEquals(groupId, tab2.getTabGroupId());
                    assertEquals(2, mCollectionModel.getTabsInGroup(groupId).size());
                    assertTabsInOrderAre(List.of(tab0, tab1, tab2));
                });
    }

    @Test
    @MediumTest
    public void testUndoGroupOperation_MergeListOfTabsToExistingGroup() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        Tab tab4 = createTab();
        Tab tab5 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3, tab4, tab5));

        AtomicReference<UndoGroupMetadata> undoGroupMetadataRef = new AtomicReference<>();
        CallbackHelper showUndoSnackbarHelper = new CallbackHelper();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Create group with tab2, tab3.
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab2, tab3),
                            tab2,
                            /* notify= */ TabGroupMergeNotificationType.DONT_NOTIFY);
                    TabGroupId groupId = tab2.getTabGroupId();
                    assertNotNull(groupId);
                    assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3, tab4, tab5));

                    TabGroupObserver observer =
                            new TabGroupObserver() {
                                @Override
                                public void showUndoGroupSnackbar(
                                        UndoGroupMetadata undoGroupMetadata) {
                                    undoGroupMetadataRef.set(undoGroupMetadata);
                                    showUndoSnackbarHelper.notifyCalled();
                                }
                            };
                    mCollectionModel.addTabGroupObserver(observer);

                    // Merge tab1 and tab4 into the existing group at index 1.
                    mCollectionModel.mergeListOfTabsToExistingGroup(
                            List.of(tab1, tab4),
                            groupId,
                            /* indexInGroup= */ 1,
                            /* notify= */ TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);

                    mCollectionModel.removeTabGroupObserver(observer);

                    assertEquals(groupId, tab1.getTabGroupId());
                    assertEquals(groupId, tab4.getTabGroupId());
                    assertEquals(4, mCollectionModel.getTabsInGroup(groupId).size());
                    assertTabsInOrderAre(List.of(tab0, tab2, tab1, tab4, tab3, tab5));
                });

        showUndoSnackbarHelper.waitForOnly();
        assertNotNull(undoGroupMetadataRef.get());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.performUndoGroupOperation(undoGroupMetadataRef.get());

                    // State should be restored: tab1 and tab4 are ungrouped, tab2 and tab3 remain
                    // grouped.
                    TabGroupId groupId = tab2.getTabGroupId();
                    assertNull(tab0.getTabGroupId());
                    assertNull(tab1.getTabGroupId());
                    assertNotNull(groupId);
                    assertEquals(groupId, tab3.getTabGroupId());
                    assertNull(tab4.getTabGroupId());
                    assertNull(tab5.getTabGroupId());
                    assertEquals(2, mCollectionModel.getTabsInGroup(groupId).size());
                    assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3, tab4, tab5));
                });
    }

    @Test
    @MediumTest
    public void testUndoGroupOperationExpired() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        AtomicReference<UndoGroupMetadata> undoGroupMetadataRef = new AtomicReference<>();
        AtomicReference<TabGroupId> groupId1Ref = new AtomicReference<>();
        CallbackHelper showUndoSnackbarHelper = new CallbackHelper();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Create group 1 with tab0.
                    mCollectionModel.createSingleTabGroup(tab0);
                    TabGroupId groupId1 = tab0.getTabGroupId();
                    groupId1Ref.set(groupId1);
                    assertNotNull(groupId1);
                    mCollectionModel.setTabGroupTitle(groupId1, GROUP_1_TITLE);

                    // Create group 2 with tab1.
                    mCollectionModel.createSingleTabGroup(tab1);
                    TabGroupId groupId2 = tab1.getTabGroupId();
                    assertNotNull(groupId2);

                    TabGroupObserver observer =
                            new TabGroupObserver() {
                                @Override
                                public void showUndoGroupSnackbar(
                                        UndoGroupMetadata undoGroupMetadata) {
                                    undoGroupMetadataRef.set(undoGroupMetadata);
                                    showUndoSnackbarHelper.notifyCalled();
                                }
                            };
                    mCollectionModel.addTabGroupObserver(observer);

                    // Merge group 1 into group 2.
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab0),
                            tab1,
                            TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                    mCollectionModel.removeTabGroupObserver(observer);

                    // Group 1 is now detached. Its title should still be available.
                    assertEquals(GROUP_1_TITLE, mCollectionModel.getTabGroupTitle(groupId1));
                });

        showUndoSnackbarHelper.waitForOnly();
        assertNotNull(undoGroupMetadataRef.get());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(mCollectionModel.detachedTabGroupExists(groupId1Ref.get()));

                    mCollectionModel.undoGroupOperationExpired(undoGroupMetadataRef.get());
                    assertFalse(mCollectionModel.detachedTabGroupExists(groupId1Ref.get()));
                });
    }

    @Test
    @MediumTest
    public void testUndoGroupSnackbarController_ThrottlingExpiresDetachedGroup() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        AtomicReference<TabGroupId> groupId1Ref = new AtomicReference<>();
        AtomicReference<TabGroupId> groupId2Ref = new AtomicReference<>();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    createSingleTabGroupWithTitle(tab0, GROUP_1_TITLE, groupId1Ref);
                    createSingleTabGroupWithTitle(tab1, GROUP_2_TITLE, groupId2Ref);
                    createSingleTabGroupWithTitle(tab2, /* title= */ null, /* groupIdRef= */ null);

                    // Instantiate UndoGroupSnackbarController and start throttling.
                    UndoGroupSnackbarController controller =
                            new UndoGroupSnackbarController(
                                    mActivityTestRule.getActivity(),
                                    mTabModelSelector,
                                    mActivityTestRule.getActivity().getSnackbarManager());
                    try {
                        controller.startThrottling();

                        // 1. Merge group 1 into group 2 (undoable operation).
                        mCollectionModel.mergeListOfTabsToGroup(
                                List.of(tab0),
                                tab1,
                                TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                        assertTrue(mCollectionModel.detachedTabGroupExists(groupId1Ref.get()));

                        // 2. Merge group 2 into group 3 while throttled.
                        // Replacing pending metadata while throttled must automatically expire
                        // group 1.
                        mCollectionModel.mergeListOfTabsToGroup(
                                List.of(tab0, tab1),
                                tab2,
                                TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                        assertFalse(mCollectionModel.detachedTabGroupExists(groupId1Ref.get()));
                        assertTrue(mCollectionModel.detachedTabGroupExists(groupId2Ref.get()));
                    } finally {
                        // 3. Destroying the controller while throttled must expire group 2.
                        controller.destroy();
                    }
                    assertFalse(mCollectionModel.detachedTabGroupExists(groupId2Ref.get()));

                    // Verify tab0 and tab1 remain permanently merged in group 3.
                    assertEquals(tab2.getTabGroupId(), tab0.getTabGroupId());
                    assertEquals(tab2.getTabGroupId(), tab1.getTabGroupId());
                });
    }

    @Test
    @MediumTest
    public void testUndoGroupSnackbarController_DismissSnackbars_ExpiresDetachedGroup()
            throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        AtomicReference<TabGroupId> groupId1Ref = new AtomicReference<>();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    createSingleTabGroupWithTitle(tab0, GROUP_1_TITLE, groupId1Ref);
                    createSingleTabGroupWithTitle(tab1, /* title= */ null, /* groupIdRef= */ null);

                    // Instantiate UndoGroupSnackbarController and start throttling.
                    UndoGroupSnackbarController controller =
                            new UndoGroupSnackbarController(
                                    mActivityTestRule.getActivity(),
                                    mTabModelSelector,
                                    mActivityTestRule.getActivity().getSnackbarManager());
                    try {
                        controller.startThrottling();

                        // Merge group 1 into group 2 (undoable operation).
                        mCollectionModel.mergeListOfTabsToGroup(
                                List.of(tab0),
                                tab1,
                                TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                        assertTrue(mCollectionModel.detachedTabGroupExists(groupId1Ref.get()));

                        // Moving a tab out of the group triggers willMoveTabOutOfGroup ->
                        // dismissSnackbars().
                        // This must automatically expire the pending detached group 1.
                        mCollectionModel.moveTabOutOfGroupInDirection(
                                tab0.getId(), /* trailing= */ true);
                        assertFalse(mCollectionModel.detachedTabGroupExists(groupId1Ref.get()));

                        // Verify tab0 was permanently moved out of the group and tab1 remains in
                        // group 2.
                        assertNull(tab0.getTabGroupId());
                        assertNotNull(tab1.getTabGroupId());
                    } finally {
                        controller.destroy();
                    }
                });
    }

    @Test
    @MediumTest
    public void testUndoGroupSnackbarController_StopThrottling_ShowsSnackbar() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1));

        AtomicReference<TabGroupId> groupId1Ref = new AtomicReference<>();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    createSingleTabGroupWithTitle(tab0, GROUP_1_TITLE, groupId1Ref);
                    createSingleTabGroupWithTitle(tab1, /* title= */ null, /* groupIdRef= */ null);

                    // Instantiate UndoGroupSnackbarController and start throttling.
                    UndoGroupSnackbarController controller =
                            new UndoGroupSnackbarController(
                                    mActivityTestRule.getActivity(),
                                    mTabModelSelector,
                                    mActivityTestRule.getActivity().getSnackbarManager());
                    try {
                        int token = controller.startThrottling();

                        // Merge group 1 into group 2 (undoable operation).
                        mCollectionModel.mergeListOfTabsToGroup(
                                List.of(tab0),
                                tab1,
                                TabGroupMergeNotificationType.NOTIFY_IF_NOT_NEW_GROUP);
                        assertTrue(mCollectionModel.detachedTabGroupExists(groupId1Ref.get()));

                        // Stop throttling. The snackbar should be shown and the detached group
                        // must NOT be expired.
                        controller.stopThrottling(token);
                        assertTrue(
                                "Detached group must remain alive when un-throttled so the user can"
                                        + " undo.",
                                mCollectionModel.detachedTabGroupExists(groupId1Ref.get()));
                    } finally {
                        controller.destroy();
                    }
                });
    }

    @Test
    @MediumTest
    public void testAddTabsToGroup_CreateNewGroup() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabGroupId newGroupId =
                            mCollectionModel.addTabsToGroup(null, List.of(tab0, tab1));
                    assertNotNull(newGroupId);
                    assertEquals(newGroupId, tab0.getTabGroupId());
                    assertEquals(newGroupId, tab1.getTabGroupId());
                    assertNull(tab2.getTabGroupId());
                    assertEquals(2, mCollectionModel.getTabsInGroup(newGroupId).size());
                    assertTabsInOrderAre(List.of(tab0, tab1, tab2));
                });
    }

    @Test
    @MediumTest
    public void testAddTabsToGroup_AddToExistingGroup() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.createSingleTabGroup(tab0);
                    TabGroupId groupId = tab0.getTabGroupId();
                    assertNotNull(groupId);

                    TabGroupId returnedGroupId =
                            mCollectionModel.addTabsToGroup(groupId, List.of(tab1, tab2));
                    assertEquals(groupId, returnedGroupId);
                    assertEquals(groupId, tab0.getTabGroupId());
                    assertEquals(groupId, tab1.getTabGroupId());
                    assertEquals(groupId, tab2.getTabGroupId());
                    assertEquals(3, mCollectionModel.getTabsInGroup(groupId).size());
                    assertTabsInOrderAre(List.of(tab0, tab1, tab2));
                });
    }

    @Test
    @MediumTest
    public void testAddTabsToGroup_MoveFromAnotherGroup() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.createSingleTabGroup(tab0);
                    TabGroupId groupId1 = tab0.getTabGroupId();
                    assertNotNull(groupId1);

                    mCollectionModel.createSingleTabGroup(tab1);
                    TabGroupId groupId2 = tab1.getTabGroupId();
                    assertNotNull(groupId2);
                    assertNotEquals(groupId1, groupId2);

                    TabGroupId returnedGroupId =
                            mCollectionModel.addTabsToGroup(groupId1, List.of(tab1));
                    assertEquals(groupId1, returnedGroupId);
                    assertEquals(groupId1, tab0.getTabGroupId());
                    assertEquals(groupId1, tab1.getTabGroupId());
                    assertNull(tab2.getTabGroupId());
                    assertEquals(2, mCollectionModel.getTabsInGroup(groupId1).size());
                    assertFalse(mCollectionModel.containsTabGroup(groupId2));
                    assertTabsInOrderAre(List.of(tab0, tab1, tab2));
                });
    }

    @Test
    @MediumTest
    public void testAddTabsToGroup_EmptyList() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabGroupId newGroupId =
                            mCollectionModel.addTabsToGroup(null, Collections.emptyList());
                    assertNull(newGroupId);

                    mCollectionModel.createSingleTabGroup(tab0);
                    TabGroupId groupId = tab0.getTabGroupId();
                    assertNotNull(groupId);

                    TabGroupId returnedGroupId =
                            mCollectionModel.addTabsToGroup(groupId, Collections.emptyList());
                    assertNull(returnedGroupId);
                    assertEquals(1, mCollectionModel.getTabsInGroup(groupId).size());
                });
    }

    @Test
    @MediumTest
    public void testAddTabsToGroup_SomeTabsAlreadyInGroup() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.createSingleTabGroup(tab0);
                    TabGroupId groupId = tab0.getTabGroupId();
                    assertNotNull(groupId);

                    TabGroupId returnedGroupId =
                            mCollectionModel.addTabsToGroup(groupId, List.of(tab0, tab1));
                    assertEquals(groupId, returnedGroupId);
                    assertEquals(groupId, tab0.getTabGroupId());
                    assertEquals(groupId, tab1.getTabGroupId());
                    assertNull(tab2.getTabGroupId());
                    assertEquals(2, mCollectionModel.getTabsInGroup(groupId).size());
                    assertTabsInOrderAre(List.of(tab0, tab1, tab2));
                });
    }

    @Test
    @MediumTest
    public void testAddTabsToGroup_AddToNonExistentGroup() {
        Tab tab0 = getTabAt(0);
        assertTabsInOrderAre(List.of(tab0));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabGroupId nonExistentGroupId = TabGroupId.generateNew();
                    TabGroupId returnedGroupId =
                            mCollectionModel.addTabsToGroup(nonExistentGroupId, List.of(tab0));
                    assertNull(returnedGroupId);
                    assertNull(tab0.getTabGroupId());
                });
    }

    private void assertTabsInOrderAre(List<Tab> tabs) {
        assertEquals(
                "Mismatched tab count",
                (long) tabs.size(),
                (long) ThreadUtils.runOnUiThreadBlocking(mRegularModel::getCount));
        for (int i = 0; i < tabs.size(); i++) {
            Tab expected = tabs.get(i);
            Tab actual = getTabAt(i);
            assertEquals(
                    "Mismatched tabs at "
                            + i
                            + " expected, "
                            + expected.getId()
                            + " was, "
                            + actual.getId(),
                    expected,
                    actual);
        }
    }

    private int getCount() {
        return ThreadUtils.runOnUiThreadBlocking(mCollectionModel::getCount);
    }

    private Tab getCurrentTab() {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> mCollectionModel.getCurrentTabSupplier().get());
    }

    private Tab getTabAt(int index) {
        return ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.getTabAt(index));
    }

    private void moveGroupToIndex(TabGroupId groupId, int index) {
        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.moveGroupToIndex(groupId, index));
    }

    private void moveTab(Tab tab, int index) {
        ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.moveTab(tab.getId(), index));
    }

    private Tab createTab() {
        return mActivityTestRule.loadUrlInNewTab(mTestUrl, /* incognito= */ false);
    }

    private void verifyCacheInSync() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    List<Tab> cacheTabs = mCollectionModel.getAllTabs();
                    List<Tab> nativeTabs = mCollectionModel.getAllTabsFromNativeForTesting();
                    assertEquals(
                            "Cache and Native tabs size mismatch",
                            nativeTabs.size(),
                            cacheTabs.size());
                    for (int i = 0; i < nativeTabs.size(); i++) {
                        assertEquals(
                                "Tab mismatch at index " + i, nativeTabs.get(i), cacheTabs.get(i));
                    }
                });
    }

    private void mergeListOfTabsToGroup(List<Tab> tabs, Tab destinationTab) {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mCollectionModel.mergeListOfTabsToGroup(
                                tabs,
                                destinationTab,
                                /* notify= */ TabGroupMergeNotificationType.DONT_NOTIFY));
    }

    @Test
    @MediumTest
    public void testMergeActivatedTabToGroup_UpdatesLastShownTabId() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));
        assertEquals(tab2, getCurrentTab());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab0, tab1),
                            tab0,
                            /* notify= */ TabGroupMergeNotificationType.DONT_NOTIFY);
                    TabGroupId groupId = tab0.getTabGroupId();
                    assertNotNull(groupId);

                    assertEquals(tab0.getId(), mCollectionModel.getGroupLastShownTabId(groupId));

                    mCollectionModel.mergeListOfTabsToGroup(
                            List.of(tab2),
                            tab0,
                            /* notify= */ TabGroupMergeNotificationType.DONT_NOTIFY);

                    assertEquals(tab2.getId(), mCollectionModel.getGroupLastShownTabId(groupId));
                });
    }

    private Tab createChildTab(Tab parentTab) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    return mRegularModel
                            .getTabCreator()
                            .createNewTab(
                                    new LoadUrlParams(mTestUrl),
                                    TabLaunchType.FROM_LONGPRESS_FOREGROUND_IN_GROUP,
                                    parentTab);
                });
    }

    private TabGroupId createSingleTabGroupWithTitle(
            Tab tab, @Nullable String title, @Nullable AtomicReference<TabGroupId> groupIdRef) {
        mCollectionModel.createSingleTabGroup(tab);
        TabGroupId groupId = tab.getTabGroupId();
        assertNotNull("Tab group ID must not be null after creation.", groupId);
        if (title != null) {
            mCollectionModel.setTabGroupTitle(groupId, title);
        }
        if (groupIdRef != null) {
            groupIdRef.set(groupId);
        }
        return groupId;
    }

    private void verifyPinOrUnpin(Tab changedTab, boolean isPinned, boolean willMove)
            throws Exception {
        CallbackHelper didChangePinStateHelper = new CallbackHelper();
        CallbackHelper didMoveTabHelper = new CallbackHelper();
        TabModelObserver observer =
                new TabModelObserver() {
                    @Override
                    public void didChangePinState(Tab tab) {
                        assertEquals(changedTab, tab);
                        didChangePinStateHelper.notifyCalled();
                    }

                    @Override
                    public void didMoveTab(Tab tab, int newIndex, int oldIndex) {
                        assertEquals(changedTab, tab);
                        if (willMove) {
                            didMoveTabHelper.notifyCalled();
                        } else {
                            fail("didMoveTab should not be called.");
                        }
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRegularModel.addObserver(observer);
                    if (isPinned) {
                        mRegularModel.pinTab(changedTab.getId(), /* showUngroupDialog= */ false);
                    } else {
                        mRegularModel.unpinTab(changedTab.getId());
                    }
                    mRegularModel.removeObserver(observer);
                    assertEquals(isPinned, changedTab.getIsPinned());
                });

        didChangePinStateHelper.waitForOnly();
        if (willMove) {
            didMoveTabHelper.waitForOnly();
        }
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTab_Undo() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1));
        assertEquals(tab1, getCurrentTab());

        CallbackHelper onTabPendingClosure = new CallbackHelper();
        CallbackHelper willUndoTabClosure = new CallbackHelper();
        CallbackHelper onTabCloseUndone = new CallbackHelper();
        CallbackHelper didSelectOnCloseHelper = new CallbackHelper();
        CallbackHelper didSelectOnUndoHelper = new CallbackHelper();
        TabModelObserver observer =
                new TabModelObserver() {
                    @Override
                    public void onTabClosePending(
                            List<Tab> tabs, boolean isAllTabs, @TabClosingSource int source) {
                        assertEquals(TabClosingSource.UNKNOWN, source);
                        assertEquals(1, tabs.size());
                        assertEquals(tab1, tabs.get(0));
                        onTabPendingClosure.notifyCalled();
                    }

                    @Override
                    public void willUndoTabClosure(List<Tab> tabs, boolean isAllTabs) {
                        assertEquals(1, tabs.size());
                        assertEquals(tab1, tabs.get(0));
                        willUndoTabClosure.notifyCalled();
                    }

                    @Override
                    public void tabClosureUndone(Tab tab) {
                        assertEquals(tab1, tab);
                        onTabCloseUndone.notifyCalled();
                    }

                    @Override
                    public void didSelectTab(Tab tab, @TabSelectionType int type, int lastId) {
                        if (didSelectOnCloseHelper.getCallCount() == 0) {
                            // First event: Caused by closing tab1, selecting tab0.
                            assertEquals(tab0, tab);
                            assertEquals(TabSelectionType.FROM_CLOSE, type);
                            assertEquals(tab1.getId(), lastId);
                            didSelectOnCloseHelper.notifyCalled();
                        } else {
                            // Second event: Caused by UndoRefocusHelper re-selecting the restored
                            // tab1.
                            assertEquals(tab1, tab);
                            assertEquals(tab0.getId(), lastId);
                            didSelectOnUndoHelper.notifyCalled();
                        }
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addObserver(observer);
                    mCollectionModel.closeTabs(TabClosureParams.closeTab(tab1).build());
                });

        onTabPendingClosure.waitForOnly();
        didSelectOnCloseHelper.waitForOnly();

        assertEquals(1, getCount());
        assertTabsInOrderAre(List.of(tab0));
        assertEquals(tab0, getCurrentTab());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(mCollectionModel.isClosurePending(tab1.getId()));
                    mCollectionModel.cancelTabClosure(tab1.getId());
                });
        willUndoTabClosure.waitForOnly();
        onTabCloseUndone.waitForOnly();
        didSelectOnUndoHelper.waitForOnly();
        ThreadUtils.runOnUiThreadBlocking(
                () -> assertFalse(mCollectionModel.isClosurePending(tab1.getId())));
        assertEquals(2, getCount());
        assertTabsInOrderAre(List.of(tab0, tab1));
        assertEquals(tab1, getCurrentTab());

        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.removeObserver(observer));
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTab_UndoPinnedTab() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        ThreadUtils.runOnUiThreadBlocking(() -> tab0.setIsPinned(true));
        assertTabsInOrderAre(List.of(tab0, tab1));
        assertEquals(tab1, getCurrentTab());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.closeTabs(TabClosureParams.closeTab(tab0).build());
                });
        assertTabsInOrderAre(List.of(tab1));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(mCollectionModel.isClosurePending(tab0.getId()));
                    mCollectionModel.cancelTabClosure(tab0.getId());
                });
        assertEquals(2, getCount());
        assertTabsInOrderAre(List.of(tab0, tab1));
        assertTrue(getTabAt(0).getIsPinned());
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTab_UndoGroupedTab() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createChildTab(tab0);
        TabGroupId tabGroupId = tab0.getTabGroupId();
        assertNotNull(tabGroupId);
        assertEquals(tabGroupId, tab1.getTabGroupId());
        assertTabsInOrderAre(List.of(tab0, tab1));
        assertEquals(tab1, getCurrentTab());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.closeTabs(TabClosureParams.closeTab(tab0).build());
                });
        assertTabsInOrderAre(List.of(tab1));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(mCollectionModel.isClosurePending(tab0.getId()));
                    mCollectionModel.cancelTabClosure(tab0.getId());
                });
        assertEquals(2, getCount());
        assertTabsInOrderAre(List.of(tab0, tab1));
        assertEquals(tabGroupId, getTabAt(0).getTabGroupId());
        assertEquals(tabGroupId, getTabAt(1).getTabGroupId());
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTab_UndoLastTabInGroup_VisualDataRestored() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        mergeListOfTabsToGroup(List.of(tab0, tab1), tab0);
        TabGroupId tabGroupId = tab0.getTabGroupId();
        assertNotNull(tabGroupId);
        final String title = "Test Title";
        final int color = TabGroupColorId.BLUE;
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.setTabGroupTitle(tabGroupId, title);
                    mCollectionModel.setTabGroupColor(tabGroupId, color);

                    mCollectionModel.closeTabs(
                            TabClosureParams.closeTabs(List.of(tab0, tab1))
                                    .allowUndo(true)
                                    .build());
                });
        assertEquals(1, getCount());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.cancelTabClosure(tab0.getId());
                    mCollectionModel.cancelTabClosure(tab1.getId());
                    assertEquals(title, mCollectionModel.getTabGroupTitle(tabGroupId));
                    assertEquals(color, mCollectionModel.getTabGroupColor(tabGroupId));
                });
        assertEquals(3, getCount());
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));
        assertEquals(tabGroupId, getTabAt(0).getTabGroupId());
        assertEquals(tabGroupId, getTabAt(1).getTabGroupId());
    }

    @Test
    @MediumTest
    @RequiresRestart("Removing the last tab has divergent behavior on tablet and phone.")
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTab_UndoLastTab() throws Exception {
        assertEquals(1, getCount());
        Tab tab0 = getCurrentTab();

        CallbackHelper onTabPendingClosure = new CallbackHelper();
        CallbackHelper willUndoTabClosure = new CallbackHelper();
        CallbackHelper onTabCloseUndone = new CallbackHelper();
        CallbackHelper didSelectTabHelper = new CallbackHelper();
        TabModelObserver observer =
                new TabModelObserver() {
                    @Override
                    public void onTabClosePending(
                            List<Tab> tabs, boolean isAllTabs, @TabClosingSource int source) {
                        assertEquals(TabClosingSource.GRID_TAB_SWITCHER, source);
                        assertEquals(1, tabs.size());
                        assertEquals(tab0, tabs.get(0));
                        onTabPendingClosure.notifyCalled();
                    }

                    @Override
                    public void willUndoTabClosure(List<Tab> tabs, boolean isAllTabs) {
                        assertEquals(1, tabs.size());
                        assertEquals(tab0, tabs.get(0));
                        willUndoTabClosure.notifyCalled();
                    }

                    @Override
                    public void tabClosureUndone(Tab tab) {
                        assertEquals(tab0, tab);
                        onTabCloseUndone.notifyCalled();
                    }

                    @Override
                    public void didSelectTab(Tab tab, @TabSelectionType int type, int lastId) {
                        // Only validate and notify for the first call.
                        if (didSelectTabHelper.getCallCount() > 0) return;

                        assertEquals(tab0, tab);
                        assertEquals(TabSelectionType.FROM_UNDO, type);
                        assertEquals(0, lastId);
                        didSelectTabHelper.notifyCalled();
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addObserver(observer);
                    mCollectionModel.closeTabs(
                            TabClosureParams.closeTab(tab0)
                                    .tabClosingSource(TabClosingSource.GRID_TAB_SWITCHER)
                                    .build());
                });

        onTabPendingClosure.waitForOnly();
        assertEquals(0, getCount());
        assertNull(getCurrentTab());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(mCollectionModel.isClosurePending(tab0.getId()));
                    mCollectionModel.cancelTabClosure(tab0.getId());
                });

        willUndoTabClosure.waitForOnly();
        onTabCloseUndone.waitForOnly();
        didSelectTabHelper.waitForOnly();

        ThreadUtils.runOnUiThreadBlocking(
                () -> assertFalse(mCollectionModel.isClosurePending(tab0.getId())));
        assertEquals(1, getCount());
        assertEquals(tab0, getCurrentTab());

        // Exit the tab switcher to fulfill AutoResetCtaTransitTestRule for future tests.
        ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        LayoutTestUtils.waitForHubLayout(cta);
        clickFirstCardFromTabSwitcher(cta);
        LayoutTestUtils.waitForBrowsingLayout(cta);

        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.removeObserver(observer));
    }

    @Test
    @MediumTest
    public void testGetTabsNavigatedInTimeWindow() {
        Tab tab1 = getTabAt(0);
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        Tab tab4 = createTab();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabTestUtils.setLastNavigationCommittedTimestampMillis(tab1, 200);
                    TabTestUtils.setLastNavigationCommittedTimestampMillis(tab2, 50);
                    TabTestUtils.setLastNavigationCommittedTimestampMillis(tab3, 100);
                    TabTestUtils.setLastNavigationCommittedTimestampMillis(tab4, 10);

                    assertEquals(
                            List.of(tab2, tab4),
                            mCollectionModel.getTabsNavigatedInTimeWindow(10, 100));
                });
    }

    @Test
    @MediumTest
    public void testCloseTabsNavigatedInTimeWindow() {
        Tab tab1 = getTabAt(0);
        Tab tab2 = createTab();
        Tab tab3 = createTab();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabTestUtils.setLastNavigationCommittedTimestampMillis(tab1, 200);
                    TabTestUtils.setLastNavigationCommittedTimestampMillis(tab2, 30);
                    TabTestUtils.setLastNavigationCommittedTimestampMillis(tab3, 20);
                });

        assertEquals(3, getCount());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.closeTabsNavigatedInTimeWindow(20, 50);
                });

        assertEquals(1, getCount());
        assertEquals(tab1, getTabAt(0));
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTab_Commit() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.closeTabs(TabClosureParams.closeTab(tab1).build());
                    assertTrue(mCollectionModel.isClosurePending(tab1.getId()));
                });
        assertEquals(1, getCount());

        CallbackHelper onTabClosureCommitted = new CallbackHelper();
        TabModelObserver observer =
                new TabModelObserver() {
                    @Override
                    public void tabClosureCommitted(Tab tab) {
                        assertEquals(tab1, tab);
                        onTabClosureCommitted.notifyCalled();
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addObserver(observer);
                    mCollectionModel.commitTabClosure(tab1.getId());
                });

        onTabClosureCommitted.waitForOnly();

        ThreadUtils.runOnUiThreadBlocking(
                () -> assertFalse(mCollectionModel.isClosurePending(tab1.getId())));
        assertTrue(tab1.isDestroyed());

        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.removeObserver(observer));
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTab_UponExitNotUndoable() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1));
        assertEquals(tab1, getCurrentTab());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.closeTabs(
                            TabClosureParams.closeTab(tab1).allowUndo(true).uponExit(true).build());
                });

        assertEquals(1, getCount());
        assertTabsInOrderAre(List.of(tab0));
        assertEquals(tab0, getCurrentTab());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(mCollectionModel.isClosurePending(tab1.getId()));
                });
        assertTrue(tab1.isDestroyed());
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTabs_UndoMultiple() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));
        ThreadUtils.runOnUiThreadBlocking(
                () -> mCollectionModel.setIndex(2, TabSelectionType.FROM_USER));
        assertEquals(tab2, getCurrentTab());

        List<Tab> tabsToClose = List.of(tab1, tab2);
        Set<Tab> tabsToCloseSet = new HashSet<>(tabsToClose);
        CallbackHelper pendingClosureHelper = new CallbackHelper();
        CallbackHelper willUndoTabClosure = new CallbackHelper();
        CallbackHelper tabClosureUndoneHelper = new CallbackHelper();

        TabModelObserver observer =
                new TabModelObserver() {
                    @Override
                    public void onTabClosePending(
                            List<Tab> tabs, boolean isAllTabs, @TabClosingSource int source) {
                        assertEquals(tabsToClose, tabs);
                        assertFalse(isAllTabs);
                        pendingClosureHelper.notifyCalled();
                    }

                    @Override
                    public void willUndoTabClosure(List<Tab> tabs, boolean isAllTabs) {
                        assertTrue(tabsToCloseSet.containsAll(tabs));
                        assertFalse(isAllTabs);
                        willUndoTabClosure.notifyCalled();
                    }

                    @Override
                    public void onTabCloseUndone(List<Tab> tabs, boolean isAllTabs) {
                        fail(
                                "onTabCloseUndone should not be called with closure refactor"
                                        + " disabled.");
                    }

                    @Override
                    public void tabClosureUndone(Tab tab) {
                        assertTrue(tabsToCloseSet.contains(tab));
                        tabClosureUndoneHelper.notifyCalled();
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addObserver(observer);
                    mCollectionModel.closeTabs(TabClosureParams.closeTabs(tabsToClose).build());
                });

        pendingClosureHelper.waitForOnly();
        assertEquals(2, getCount());
        assertTabsInOrderAre(List.of(tab0, tab3));
        assertEquals(tab3, getCurrentTab());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(mCollectionModel.isClosurePending(tab1.getId()));
                    assertTrue(mCollectionModel.isClosurePending(tab2.getId()));
                    for (Tab tabToClose : tabsToClose) {
                        mCollectionModel.cancelTabClosure(tabToClose.getId());
                    }
                });
        willUndoTabClosure.waitForCallback(0, 2);
        tabClosureUndoneHelper.waitForCallback(0, 2);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(mCollectionModel.isClosurePending(tab1.getId()));
                    assertFalse(mCollectionModel.isClosurePending(tab2.getId()));
                });
        assertEquals(4, getCount());
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));

        assertEquals(tab2, getCurrentTab());
        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.removeObserver(observer));
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTabs_CommitMultiple() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        List<Tab> tabsToClose = List.of(tab0, tab1);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.closeTabs(
                            TabClosureParams.closeTabs(tabsToClose).allowUndo(true).build());
                    assertTrue(mCollectionModel.isClosurePending(tab0.getId()));
                    assertTrue(mCollectionModel.isClosurePending(tab1.getId()));
                });
        assertTabsInOrderAre(List.of(tab2));

        CallbackHelper onTabClosureCommitted = new CallbackHelper();
        TabModelObserver observer =
                new TabModelObserver() {
                    @Override
                    public void tabClosureCommitted(Tab tab) {
                        // This may be called for either tab0 or tab1.
                        assertTrue(tabsToClose.contains(tab));
                        onTabClosureCommitted.notifyCalled();
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addObserver(observer);
                    mCollectionModel.commitAllTabClosures();
                });
        onTabClosureCommitted.waitForCallback(0, 2);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(mCollectionModel.isClosurePending(tab0.getId()));
                    assertFalse(mCollectionModel.isClosurePending(tab1.getId()));
                });
        assertTrue(tab0.isDestroyed());
        assertTrue(tab1.isDestroyed());
        assertEquals(1, getCount());
        assertTabsInOrderAre(List.of(tab2));

        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.removeObserver(observer));
    }

    @Test
    @MediumTest
    @RequiresRestart("Removing the last tab has divergent behavior on tablet and phone.")
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseAllTabs_Undo() throws Exception {
        ChromeTabbedActivity cta = mActivityTestRule.getActivity();
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        List<Tab> allTabs = List.of(tab0, tab1, tab2);
        Set<Tab> allTabSet = new HashSet<>(allTabs);
        assertTabsInOrderAre(allTabs);
        assertEquals(3, getCount());

        CallbackHelper willCloseTabsHelper = new CallbackHelper();
        CallbackHelper willUndoTabClosure = new CallbackHelper();
        CallbackHelper tabClosureUndoneHelper = new CallbackHelper();
        TabModelObserver observer =
                new TabModelObserver() {
                    @Override
                    public void willCloseTabs(
                            List<Tab> tabs, boolean isAllTabs, boolean allowUndo) {
                        assertEquals(allTabs, tabs);
                        assertTrue(isAllTabs);
                        assertTrue(allowUndo);
                        willCloseTabsHelper.notifyCalled();
                    }

                    @Override
                    public void willUndoTabClosure(List<Tab> tabs, boolean isAllTabs) {
                        assertTrue(allTabSet.containsAll(tabs));
                        willUndoTabClosure.notifyCalled();
                    }

                    @Override
                    public void onTabCloseUndone(List<Tab> tabs, boolean isAllTabs) {
                        fail(
                                "onTabCloseUndone should not be called with closure refactor"
                                        + " disabled.");
                    }

                    @Override
                    public void tabClosureUndone(Tab tab) {
                        assertTrue(allTabSet.contains(tab));
                        tabClosureUndoneHelper.notifyCalled();
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.addObserver(observer));

        TabUiTestHelper.enterTabSwitcher(cta);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.closeTabs(
                            TabClosureParams.closeAllTabs()
                                    .tabClosingSource(TabClosingSource.GRID_TAB_SWITCHER)
                                    .build());
                });

        willCloseTabsHelper.waitForOnly();

        assertEquals(0, getCount());
        assertNull(getCurrentTab());
        assertFalse(tab0.isDestroyed());
        assertFalse(tab1.isDestroyed());
        assertFalse(tab2.isDestroyed());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(mCollectionModel.getComprehensiveModel().getCount() > 0);
                    for (Tab tabToClose : allTabs) {
                        mCollectionModel.cancelTabClosure(tabToClose.getId());
                    }
                });
        willUndoTabClosure.waitForCallback(0, 3);
        tabClosureUndoneHelper.waitForCallback(0, 3);

        assertNotNull(getCurrentTab());
        assertEquals(3, getCount());

        // Exit the tab switcher to fulfill AutoResetCtaTransitTestRule for future tests.
        TabUiTestHelper.clickNthCardFromTabSwitcher(mActivityTestRule.getActivity(), 0);
        LayoutTestUtils.waitForBrowsingLayout(cta);

        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.removeObserver(observer));
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTabGroup_UndoableHiding() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        List<Tab> groupTabs = List.of(tab0, tab1);
        mergeListOfTabsToGroup(groupTabs, tab0);
        TabGroupId tabGroupId = tab0.getTabGroupId();
        assertNotNull(tabGroupId);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));
        // Select a tab outside the group to be closed.
        ThreadUtils.runOnUiThreadBlocking(
                () -> mCollectionModel.setIndex(2, TabSelectionType.FROM_USER));
        assertEquals(tab2, getCurrentTab());

        CallbackHelper willCloseTabGroupHelper = new CallbackHelper();
        CallbackHelper onTabPendingClosureHelper = new CallbackHelper();
        CallbackHelper tabClosureUndoneHelper = new CallbackHelper();
        AtomicBoolean hidingInWillClose = new AtomicBoolean();

        TabGroupObserver groupObserver =
                new TabGroupObserver() {
                    @Override
                    public void willCloseTabGroup(TabGroupId id, boolean hiding) {
                        assertEquals(tabGroupId, id);
                        hidingInWillClose.set(hiding);
                        willCloseTabGroupHelper.notifyCalled();
                    }
                };

        TabModelObserver modelObserver =
                new TabModelObserver() {
                    @Override
                    public void onTabClosePending(
                            List<Tab> tabs,
                            boolean isAllTabs,
                            @TabClosingSource int closingSource) {
                        assertEquals(2, tabs.size());
                        assertTrue(new HashSet<>(tabs).equals(new HashSet<>(groupTabs)));
                        onTabPendingClosureHelper.notifyCalled();
                    }

                    @Override
                    public void tabClosureUndone(Tab tab) {
                        tabClosureUndoneHelper.notifyCalled();
                    }
                };

        String groupTitle = "Test Group";
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addTabGroupObserver(groupObserver);
                    mCollectionModel.addObserver(modelObserver);
                    mCollectionModel.setTabGroupTitle(tabGroupId, groupTitle);
                    mCollectionModel.closeTabs(
                            TabClosureParams.closeTabs(groupTabs)
                                    .allowUndo(true)
                                    .hideTabGroups(true)
                                    .build());
                });

        willCloseTabGroupHelper.waitForOnly();
        onTabPendingClosureHelper.waitForOnly();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(hidingInWillClose.get());
                    assertTrue(mCollectionModel.isTabGroupHiding(tabGroupId));
                    assertTrue(mCollectionModel.detachedTabGroupExists(tabGroupId));
                    assertFalse(mCollectionModel.containsTabGroup(tabGroupId));
                    assertTrue(mCollectionModel.isClosurePending(tab0.getId()));
                    assertTrue(mCollectionModel.isClosurePending(tab1.getId()));
                });

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.cancelTabClosure(tab1.getId());
                    mCollectionModel.cancelTabClosure(tab0.getId());
                });
        tabClosureUndoneHelper.waitForCallback(0, 2);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(mCollectionModel.containsTabGroup(tabGroupId));
                    assertEquals(tab1.getId(), mCollectionModel.getGroupLastShownTabId(tabGroupId));
                    assertFalse(mCollectionModel.isTabGroupHiding(tabGroupId));
                    assertFalse(mCollectionModel.detachedTabGroupExists(tabGroupId));
                    assertFalse(mCollectionModel.isClosurePending(tab0.getId()));
                    assertFalse(mCollectionModel.isClosurePending(tab1.getId()));
                    assertEquals(tabGroupId, tab0.getTabGroupId());
                    assertEquals(tabGroupId, tab1.getTabGroupId());
                    assertEquals(groupTitle, mCollectionModel.getTabGroupTitle(tabGroupId));

                    mCollectionModel.removeTabGroupObserver(groupObserver);
                    mCollectionModel.removeObserver(modelObserver);
                });
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTabGroup_CommitHiding() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        List<Tab> groupTabs = List.of(tab0, tab1);
        mergeListOfTabsToGroup(groupTabs, tab0);
        TabGroupId tabGroupId = tab0.getTabGroupId();
        assertNotNull(tabGroupId);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        CallbackHelper willCloseTabGroupHelper = new CallbackHelper();
        AtomicBoolean hidingInWillClose = new AtomicBoolean();

        TabGroupObserver groupObserver =
                new TabGroupObserver() {
                    @Override
                    public void willCloseTabGroup(TabGroupId id, boolean hiding) {
                        assertEquals(tabGroupId, id);
                        hidingInWillClose.set(hiding);
                        willCloseTabGroupHelper.notifyCalled();
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addTabGroupObserver(groupObserver);
                    mCollectionModel.closeTabs(
                            TabClosureParams.closeTabs(groupTabs)
                                    .allowUndo(true)
                                    .hideTabGroups(true)
                                    .build());
                });

        willCloseTabGroupHelper.waitForOnly();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(hidingInWillClose.get());
                    assertTrue(mCollectionModel.isTabGroupHiding(tabGroupId));
                    assertTrue(mCollectionModel.detachedTabGroupExists(tabGroupId));
                });

        // Commit the closure
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.commitTabClosure(tab0.getId());
                    mCollectionModel.commitTabClosure(tab1.getId());
                });

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(mCollectionModel.isTabGroupHiding(tabGroupId));
                    assertFalse(mCollectionModel.detachedTabGroupExists(tabGroupId));
                    assertFalse(mCollectionModel.isClosurePending(tab0.getId()));
                    assertFalse(mCollectionModel.isClosurePending(tab1.getId()));
                    assertTrue(tab0.isDestroyed());
                    assertTrue(tab1.isDestroyed());

                    mCollectionModel.removeTabGroupObserver(groupObserver);
                });
        assertEquals(1, getCount());
        assertTabsInOrderAre(List.of(tab2));
    }

    @Test
    @MediumTest
    public void testCloseTabGroup_NotUndoableHiding() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        List<Tab> groupTabs = List.of(tab0, tab1);
        mergeListOfTabsToGroup(groupTabs, tab0);
        TabGroupId tabGroupId = tab0.getTabGroupId();
        assertNotNull(tabGroupId);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        CallbackHelper willCloseTabGroupHelper = new CallbackHelper();
        AtomicBoolean hidingInWillClose = new AtomicBoolean();

        TabGroupObserver groupObserver =
                new TabGroupObserver() {
                    @Override
                    public void willCloseTabGroup(TabGroupId id, boolean hiding) {
                        assertEquals(tabGroupId, id);
                        hidingInWillClose.set(hiding);
                        willCloseTabGroupHelper.notifyCalled();
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addTabGroupObserver(groupObserver);
                    mCollectionModel.closeTabs(
                            TabClosureParams.closeTabs(groupTabs)
                                    .allowUndo(false)
                                    .hideTabGroups(true)
                                    .build());
                });

        willCloseTabGroupHelper.waitForOnly();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(hidingInWillClose.get());
                    assertFalse(mCollectionModel.isTabGroupHiding(tabGroupId));
                    assertFalse(mCollectionModel.detachedTabGroupExists(tabGroupId));
                    assertTrue(tab0.isDestroyed());
                    assertTrue(tab1.isDestroyed());

                    mCollectionModel.removeTabGroupObserver(groupObserver);
                });
        assertEquals(1, getCount());
        assertTabsInOrderAre(List.of(tab2));
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTabGroup_Partial() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        List<Tab> groupTabs = List.of(tab0, tab1, tab2);
        mergeListOfTabsToGroup(groupTabs, tab0);
        TabGroupId tabGroupId = tab0.getTabGroupId();
        assertNotNull(tabGroupId);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        TabGroupObserver groupObserver =
                new TabGroupObserver() {
                    @Override
                    public void willCloseTabGroup(TabGroupId id, boolean hiding) {
                        fail("willCloseTabGroup should not be called for partial closure.");
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> mCollectionModel.addTabGroupObserver(groupObserver));
        try {
            ThreadUtils.runOnUiThreadBlocking(
                    () ->
                            mCollectionModel.closeTabs(
                                    TabClosureParams.closeTabs(List.of(tab0, tab1))
                                            .allowUndo(true)
                                            .hideTabGroups(true)
                                            .build()));

            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        assertTrue(mCollectionModel.isClosurePending(tab0.getId()));
                        assertTrue(mCollectionModel.isClosurePending(tab1.getId()));
                        assertFalse(mCollectionModel.isTabGroupHiding(tabGroupId));
                        assertTrue(mCollectionModel.containsTabGroup(tabGroupId));
                        assertFalse(mCollectionModel.detachedTabGroupExists(tabGroupId));
                    });
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> mCollectionModel.removeTabGroupObserver(groupObserver));
        }
        assertEquals(1, getCount());
        assertTabsInOrderAre(List.of(tab2));
        assertEquals(tabGroupId, tab2.getTabGroupId());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.commitTabClosure(tab0.getId());
                    mCollectionModel.commitTabClosure(tab1.getId());
                });
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTabGroup_Partial_Rework() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        List<Tab> groupTabs = List.of(tab0, tab1, tab2);
        mergeListOfTabsToGroup(groupTabs, tab0);
        TabGroupId tabGroupId = tab0.getTabGroupId();
        assertNotNull(tabGroupId);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        TabGroupObserver groupObserver =
                new TabGroupObserver() {
                    @Override
                    public void willCloseTabGroup(TabGroupId id, boolean hiding) {
                        fail("willCloseTabGroup should not be called for partial closure.");
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> mCollectionModel.addTabGroupObserver(groupObserver));
        try {
            ThreadUtils.runOnUiThreadBlocking(
                    () ->
                            mCollectionModel.closeTabs(
                                    TabClosureParams.closeTabs(List.of(tab0, tab1))
                                            .allowUndo(true)
                                            .hideTabGroups(true)
                                            .build()));

            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        assertFalse(mCollectionModel.isClosurePending(tab0.getId()));
                        assertFalse(mCollectionModel.isClosurePending(tab1.getId()));
                        assertTrue(tab0.isDestroyed());
                        assertTrue(tab1.isDestroyed());
                        assertFalse(mCollectionModel.isTabGroupHiding(tabGroupId));
                        assertTrue(mCollectionModel.containsTabGroup(tabGroupId));
                        assertFalse(mCollectionModel.detachedTabGroupExists(tabGroupId));
                    });
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> mCollectionModel.removeTabGroupObserver(groupObserver));
        }
        assertEquals(1, getCount());
        assertTabsInOrderAre(List.of(tab2));
        assertEquals(tabGroupId, tab2.getTabGroupId());
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTabGroup_HidingDisabled() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        List<Tab> groupTabs = List.of(tab0, tab1);
        mergeListOfTabsToGroup(groupTabs, tab0);
        TabGroupId tabGroupId = tab0.getTabGroupId();
        assertNotNull(tabGroupId);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        CallbackHelper willCloseTabGroupHelper = new CallbackHelper();
        // Should get reset to false.
        AtomicBoolean hidingInWillClose = new AtomicBoolean(true);

        TabGroupObserver groupObserver =
                new TabGroupObserver() {
                    @Override
                    public void willCloseTabGroup(TabGroupId id, boolean hiding) {
                        assertEquals(tabGroupId, id);
                        hidingInWillClose.set(hiding);
                        willCloseTabGroupHelper.notifyCalled();
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> mCollectionModel.addTabGroupObserver(groupObserver));
        try {
            ThreadUtils.runOnUiThreadBlocking(
                    () ->
                            mCollectionModel.closeTabs(
                                    TabClosureParams.closeTabs(groupTabs)
                                            .hideTabGroups(false)
                                            .build()));

            willCloseTabGroupHelper.waitForOnly();

            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        assertFalse(hidingInWillClose.get());
                        assertFalse(mCollectionModel.isTabGroupHiding(tabGroupId));
                        // A detached group is still created for undo.
                        assertTrue(mCollectionModel.detachedTabGroupExists(tabGroupId));

                        mCollectionModel.commitTabClosure(tab0.getId());
                        mCollectionModel.commitTabClosure(tab1.getId());

                        assertFalse(mCollectionModel.detachedTabGroupExists(tabGroupId));
                    });
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> mCollectionModel.removeTabGroupObserver(groupObserver));
        }
        assertEquals(1, getCount());
        assertTabsInOrderAre(List.of(tab2));
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCloseTabGroup_HidingDisabled_Rework() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        List<Tab> groupTabs = List.of(tab0, tab1);
        mergeListOfTabsToGroup(groupTabs, tab0);
        TabGroupId tabGroupId = tab0.getTabGroupId();
        assertNotNull(tabGroupId);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2));

        CallbackHelper willCloseTabGroupHelper = new CallbackHelper();
        // Should get reset to false.
        AtomicBoolean hidingInWillClose = new AtomicBoolean(true);

        TabGroupObserver groupObserver =
                new TabGroupObserver() {
                    @Override
                    public void willCloseTabGroup(TabGroupId id, boolean hiding) {
                        assertEquals(tabGroupId, id);
                        hidingInWillClose.set(hiding);
                        willCloseTabGroupHelper.notifyCalled();
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> mCollectionModel.addTabGroupObserver(groupObserver));
        try {
            ThreadUtils.runOnUiThreadBlocking(
                    () ->
                            mCollectionModel.closeTabs(
                                    TabClosureParams.closeTabs(groupTabs)
                                            .hideTabGroups(false)
                                            .build()));

            willCloseTabGroupHelper.waitForOnly();

            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        assertFalse(hidingInWillClose.get());
                        assertFalse(mCollectionModel.isTabGroupHiding(tabGroupId));
                        assertFalse(mCollectionModel.detachedTabGroupExists(tabGroupId));
                        assertTrue(tab0.isDestroyed());
                        assertTrue(tab1.isDestroyed());
                    });
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> mCollectionModel.removeTabGroupObserver(groupObserver));
        }
        assertEquals(1, getCount());
        assertTabsInOrderAre(List.of(tab2));
    }

    @Test
    @MediumTest
    public void testContainsTabGroup() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        mergeListOfTabsToGroup(List.of(tab0, tab1), tab0);
        TabGroupId tabGroupId = tab0.getTabGroupId();
        assertNotNull(tabGroupId);
        assertTabsInOrderAre(List.of(tab0, tab1));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Invalid group id returns false.
                    TabGroupId invalidId = TabGroupId.generateNew();
                    assertFalse(mCollectionModel.containsTabGroup(invalidId));

                    // Valid group id returns true.
                    assertTrue(mCollectionModel.containsTabGroup(tabGroupId));
                });
    }

    @Test
    @MediumTest
    public void testListTabGroups() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(mCollectionModel.listTabGroups().isEmpty());

                    mCollectionModel.createSingleTabGroup(tab0);
                    TabGroupId groupId0 = tab0.getTabGroupId();
                    assertNotNull(groupId0);

                    List<TabGroupId> groupIds = mCollectionModel.listTabGroups();
                    assertEquals("Should be 1 group.", 1, groupIds.size());
                    assertThat(groupIds).containsExactly(groupId0);

                    mCollectionModel.createSingleTabGroup(tab1);
                    TabGroupId groupId1 = tab1.getTabGroupId();
                    assertNotNull(groupId1);

                    groupIds = mCollectionModel.listTabGroups();
                    assertEquals("Should be 2 groups.", 2, groupIds.size());
                    // Order is not guaranteed by the underlying API.
                    assertThat(groupIds).containsExactly(groupId0, groupId1);
                });
    }

    @Test
    @MediumTest
    public void testCreateTabGroup() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        List<Tab> tabs = List.of(tab0, tab1);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(mCollectionModel.listTabGroups().isEmpty());

                    TabGroupId groupId = mCollectionModel.createTabGroup(tabs);
                    assertNotNull(groupId);

                    assertTrue(mCollectionModel.containsTabGroup(groupId));
                    assertEquals(groupId, tab0.getTabGroupId());
                    assertEquals(groupId, tab1.getTabGroupId());

                    List<TabGroupId> groupIds = mCollectionModel.listTabGroups();
                    assertEquals(1, groupIds.size());
                    assertThat(groupIds).containsExactly(groupId);
                });
    }

    @Test
    @MediumTest
    public void testGetTabGroupTabIndices() {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        List<Tab> tabs = List.of(tab0, tab1, tab2);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabGroupId groupId = mCollectionModel.createTabGroup(tabs);
                    assertNotNull(groupId);

                    int[] tabIndices = mCollectionModel.getTabGroupTabIndices(groupId);
                    assertEquals(2, tabIndices.length);
                    // The list contains the range 0 to 3, as the end is non-inclusive.
                    assertEquals(0, tabIndices[0]);
                    assertEquals(3, tabIndices[1]);
                });
    }

    @Test
    @MediumTest
    public void testOnTabGroupRemovingNotification() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        List<Tab> tabs = List.of(tab0, tab1);

        AtomicReference<TabGroupId> createdTabGroupId = new AtomicReference<>();
        CallbackHelper onTabGroupRemoving = new CallbackHelper();
        TabGroupObserver observer =
                new TabGroupObserver() {
                    @Override
                    public void onTabGroupRemoving(TabGroupId groupId) {
                        assertFalse(groupId.isEmpty());
                        assertEquals(groupId, createdTabGroupId.get());
                        onTabGroupRemoving.notifyCalled();
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addTabGroupObserver(observer);
                    createdTabGroupId.set(mCollectionModel.createTabGroup(tabs));
                    // Closing the tabs will remove the tab group.
                    mCollectionModel.closeTabs(
                            TabClosureParams.closeTabs(tabs).allowUndo(false).build());
                });

        onTabGroupRemoving.waitForOnly();

        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.removeTabGroupObserver(observer));
    }

    @Test
    @MediumTest
    public void testOnTabGroupVisualsChangedNotification() throws Exception {
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        List<Tab> tabs = List.of(tab0, tab1);

        AtomicReference<TabGroupId> tabGroupId = new AtomicReference<>();
        CallbackHelper onTabGroupVisualsChanged = new CallbackHelper();
        TabGroupObserver observer =
                new TabGroupObserver() {
                    @Override
                    public void onTabGroupVisualsChanged(TabGroupId groupId) {
                        assertFalse(groupId.isEmpty());
                        assertEquals(groupId, tabGroupId.get());
                        onTabGroupVisualsChanged.notifyCalled();
                    }
                };

        // Create a tab group, then change its title.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addTabGroupObserver(observer);
                    tabGroupId.set(mCollectionModel.createTabGroup(tabs));
                    mCollectionModel.setTabGroupTitle(tabGroupId.get(), "New Title");
                });

        // The callback is called.
        onTabGroupVisualsChanged.waitForNext();

        // Set the tab group color.
        ThreadUtils.runOnUiThreadBlocking(
                () -> mCollectionModel.setTabGroupColor(tabGroupId.get(), TabGroupColorId.BLUE));

        // The callback is called.
        onTabGroupVisualsChanged.waitForNext();

        // Set the tab group collapsed state.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mCollectionModel.setTabGroupCollapsed(
                                tabGroupId.get(), /* isCollapsed= */ true));

        // The callback is called.
        onTabGroupVisualsChanged.waitForNext();

        // Set all the visual data at once.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mCollectionModel.setTabGroupVisualData(
                                tabGroupId.get(),
                                "Other Title",
                                TabGroupColorId.RED,
                                /* isCollapsed= */ false));

        // The callback is called.
        onTabGroupVisualsChanged.waitForNext();

        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.removeTabGroupObserver(observer));
    }

    @Test
    @MediumTest
    public void testIsClosingAllTabs() throws Exception {
        createTab();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(mCollectionModel.isClosingAllTabs());
                });

        CallbackHelper willCloseTabsHelper = new CallbackHelper();
        TabModelObserver allTabsObserver =
                new TabModelObserver() {
                    @Override
                    public void willCloseTabs(
                            List<Tab> tabs, boolean isAllTabs, boolean allowUndo) {
                        assertTrue(isAllTabs);
                        assertTrue(mCollectionModel.isClosingAllTabs());
                        willCloseTabsHelper.notifyCalled();
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addObserver(allTabsObserver);
                    mCollectionModel.closeTabs(
                            TabClosureParams.closeAllTabs().allowUndo(false).build());
                });

        willCloseTabsHelper.waitForOnly();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(mCollectionModel.isClosingAllTabs());
                    mCollectionModel.removeObserver(allTabsObserver);
                });
    }

    @Test
    @MediumTest
    public void testIsClosingAllTabsIsFalse() throws Exception {
        Tab tab0 = getTabAt(0);
        createTab();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(mCollectionModel.isClosingAllTabs());
                });

        CallbackHelper willCloseTabsHelper = new CallbackHelper();
        TabModelObserver observer =
                new TabModelObserver() {
                    @Override
                    public void willCloseTabs(
                            List<Tab> tabs, boolean isAllTabs, boolean allowUndo) {
                        assertFalse(isAllTabs);
                        assertFalse(mCollectionModel.isClosingAllTabs());
                        willCloseTabsHelper.notifyCalled();
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mCollectionModel.addObserver(observer);
                    mCollectionModel.closeTabs(
                            TabClosureParams.closeTab(tab0).allowUndo(false).build());
                });

        willCloseTabsHelper.waitForOnly();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(mCollectionModel.isClosingAllTabs());
                    mCollectionModel.removeObserver(observer);
                });
    }

    @Test
    @MediumTest
    public void testCacheSyncAfterOperations() throws Exception {
        // Initial state
        verifyCacheInSync();

        // 1. Add multiple tabs
        Tab tab0 =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.getCurrentTabSupplier().get());
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        verifyCacheInSync();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));

        // 2. Move a tab
        moveTab(tab1, 3);
        verifyCacheInSync();
        assertTabsInOrderAre(List.of(tab0, tab2, tab3, tab1));

        // 3. Group tabs
        mergeListOfTabsToGroup(List.of(tab2, tab3), tab2);
        verifyCacheInSync();
        TabGroupId groupId = ThreadUtils.runOnUiThreadBlocking(() -> tab2.getTabGroupId());
        assertNotNull(groupId);

        // 4. Move a tab group (triggers optimized moveTabGroup)
        // Current state: tab0, [tab2, tab3], tab1
        // Move group to after tab1 (tab1 is at tab index 3) -> tab0, tab1, [tab2, tab3]
        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.moveGroupToIndex(groupId, 3));
        verifyCacheInSync();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));

        // Edge Case: Move group to its own current index (2) -> no-op
        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.moveGroupToIndex(groupId, 2));
        verifyCacheInSync();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));

        // Edge Case: Move group to an index inside its own range (3) -> no-op
        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.moveGroupToIndex(groupId, 3));
        verifyCacheInSync();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));

        // Move group back to index 0 -> [tab2, tab3], tab0, tab1
        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.moveGroupToIndex(groupId, 0));
        verifyCacheInSync();
        assertTabsInOrderAre(List.of(tab2, tab3, tab0, tab1));

        // 5. Remove a tab from group
        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.removeTab(tab3));
        verifyCacheInSync();
        assertTabsInOrderAre(List.of(tab2, tab0, tab1));

        // 6. Remove remaining tabs
        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.removeTab(tab2));
        verifyCacheInSync();
        assertTabsInOrderAre(List.of(tab0, tab1));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab2.destroy();
                    tab3.destroy();
                });
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.ENABLE_ANDROID_SPLIT_VIEW)
    public void testCreateSplit_FeatureFlagDisabled_SplitNotCreated() {
        // Arrange:
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);

        // Act:
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab1, tab2), visualData));

        // Assert:
        assertNull(splitTabId);
        assertNull(tab1.getSplitTabId());
        assertNull(tab2.getSplitTabId());
        assertTrue(ThreadUtils.runOnUiThreadBlocking(mRegularModel::listSplits).isEmpty());
    }

    @Test
    @MediumTest
    public void testCreateSplit_RejectInvalidTabs() {
        // Arrange:
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        Tab closedTab = createTab();
        Tab pinnedTab = createTab();
        Tab groupedTab = createTab();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Pending-closure tabs are removed from TabModel.
                    mRegularModel
                            .getTabRemover()
                            .closeTabs(
                                    TabClosureParams.closeTab(closedTab).allowUndo(true).build(),
                                    /* allowDialog= */ false);
                    mRegularModel.pinTab(pinnedTab.getId(), /* showUngroupDialog= */ false);
                    mRegularModel.createSingleTabGroup(groupedTab);
                });
        assertTrue(pinnedTab.getIsPinned());
        assertNotNull(groupedTab.getTabGroupId());
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);

        // Act & Assert:
        // Fewer than two tabs.
        assertNull(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(), visualData)));
        assertNull(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab1), visualData)));

        // More than two tabs.
        assertNull(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab1, tab2, tab3), visualData)));

        // Two identical tabs.
        assertNull(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab1, tab1), visualData)));

        // Tab not in TabModel.
        assertNull(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab1, closedTab), visualData)));

        // TODO(crbug.com/585322252): Support creating a Split View with pinned or grouped tabs.
        // Pinned tab.
        assertNull(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(pinnedTab, tab1), visualData)));

        // Grouped tab.
        assertNull(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(groupedTab, tab1), visualData)));
        assertTrue(ThreadUtils.runOnUiThreadBlocking(mRegularModel::listSplits).isEmpty());

        // Tab already in a Split View.
        SplitTabId existingSplitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab1, tab2), visualData));
        assertNotNull(existingSplitTabId);
        assertNull(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab1, tab3), visualData)));
        assertEquals(existingSplitTabId, tab1.getSplitTabId());
        assertEquals(existingSplitTabId, tab2.getSplitTabId());
        assertNull(tab3.getSplitTabId());
        assertEquals(
                Set.of(existingSplitTabId),
                ThreadUtils.runOnUiThreadBlocking(mRegularModel::listSplits));
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCreateSplit_CommitPendingClosures() {
        // Arrange:
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab closedTab = createTab();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mRegularModel
                                .getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTab(closedTab)
                                                .allowUndo(true)
                                                .build(),
                                        /* allowDialog= */ false));
        assertTrue(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.isClosurePending(closedTab.getId())));
        assertFalse(closedTab.isDestroyed());
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);

        // Act:
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab1, tab2), visualData));

        // Assert:
        assertNotNull(splitTabId);
        assertFalse(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.isClosurePending(closedTab.getId())));
        assertTrue(closedTab.isDestroyed());
    }

    @Test
    @MediumTest
    public void testCreateSplit_AdjacentTabs_CreateSplitAndNotifyObservers() {
        // Arrange:
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab otherTab = createTab();
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        assertNull(tab1.getSplitTabId());
        assertNull(tab2.getSplitTabId());
        assertNull(otherTab.getSplitTabId());
        assertTrue(ThreadUtils.runOnUiThreadBlocking(mRegularModel::listSplits).isEmpty());

        var modelObserver = new TestTabModelObserver();
        var tab1Observer = new TestTabObserver(tab1);
        var tab2Observer = new TestTabObserver(tab2);
        var otherTabObserver = new TestTabObserver(otherTab);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRegularModel.addObserver(modelObserver);
                    tab1.addObserver(tab1Observer);
                    tab2.addObserver(tab2Observer);
                    otherTab.addObserver(otherTabObserver);
                });
        assertTrue(modelObserver.mEvents.isEmpty());
        assertTrue(tab1Observer.mSplitTabIdChanges.isEmpty());
        assertTrue(tab2Observer.mSplitTabIdChanges.isEmpty());
        assertTrue(otherTabObserver.mSplitTabIdChanges.isEmpty());

        // Act:
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab1, tab2), visualData));

        // Assert:
        assertNotNull(splitTabId);
        assertEquals(splitTabId, tab1.getSplitTabId());
        assertEquals(splitTabId, tab2.getSplitTabId());
        assertNull(otherTab.getSplitTabId());
        assertEquals(
                Set.of(splitTabId), ThreadUtils.runOnUiThreadBlocking(mRegularModel::listSplits));

        var expectedSplitTabData = new SplitTabData(splitTabId, List.of(tab1, tab2), visualData);
        assertEquals(
                expectedSplitTabData,
                ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.getSplitTabData(splitTabId)));
        assertEquals(
                List.of(
                        new TestTabModelObserver.SplitTabAddedEvent(
                                splitTabId, List.of(tab1, tab2), visualData)),
                modelObserver.mEvents);
        assertEquals(List.of(splitTabId), tab1Observer.mSplitTabIdChanges);
        assertEquals(List.of(splitTabId), tab2Observer.mSplitTabIdChanges);
        assertTrue(otherTabObserver.mSplitTabIdChanges.isEmpty());

        // Cleanup:
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRegularModel.removeObserver(modelObserver);
                    tab1.removeObserver(tab1Observer);
                    tab2.removeObserver(tab2Observer);
                    otherTab.removeObserver(otherTabObserver);
                });
    }

    @Test
    @MediumTest
    public void testCreateSplit_NonadjacentTabs_SecondTabIsAfterFirstTab_NotifyObservers() {
        // Arrange:
        Tab tab0 = getTabAt(/* index= */ 0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);

        var modelObserver = new TestTabModelObserver();
        Callback<@Nullable SplitTabId> tabObserverCallback =
                splitId -> {
                    // Both tabs are in the Split View when either is notified.
                    assertNotNull(splitId);
                    assertEquals(splitId, tab1.getSplitTabId());
                    assertEquals(splitId, tab3.getSplitTabId());
                    assertEquals(Set.of(splitId), mRegularModel.listSplits());
                    assertEquals(
                            new SplitTabData(splitId, List.of(tab1, tab3), visualData),
                            mRegularModel.getSplitTabData(splitId));

                    // Tabs are already in correct order when either tab in Split View is notified.
                    assertTabsInOrderAre(List.of(tab0, tab1, tab3, tab2));

                    // TabModelObserver was notified before TabObserver.
                    assertEquals(
                            List.of(
                                    new TestTabModelObserver.DidMoveTabEvent(
                                            tab3, /* newIndex= */ 2, /* oldIndex= */ 3),
                                    new TestTabModelObserver.SplitTabAddedEvent(
                                            splitId, List.of(tab1, tab3), visualData)),
                            modelObserver.mEvents);
                };
        var tab1Observer = new TestTabObserver(tab1, tabObserverCallback);
        var tab3Observer = new TestTabObserver(tab3, tabObserverCallback);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRegularModel.addObserver(modelObserver);
                    tab1.addObserver(tab1Observer);
                    tab3.addObserver(tab3Observer);
                });
        assertTrue(modelObserver.mEvents.isEmpty());
        assertTrue(tab1Observer.mSplitTabIdChanges.isEmpty());
        assertTrue(tab3Observer.mSplitTabIdChanges.isEmpty());

        // Act:
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab1, tab3), visualData));

        // Assert:
        assertNotNull(splitTabId);
        assertTabsInOrderAre(List.of(tab0, tab1, tab3, tab2));
        assertEquals(
                Set.of(splitTabId), ThreadUtils.runOnUiThreadBlocking(mRegularModel::listSplits));

        var expectedSplitTabData = new SplitTabData(splitTabId, List.of(tab1, tab3), visualData);
        assertEquals(
                expectedSplitTabData,
                ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.getSplitTabData(splitTabId)));
        assertEquals(
                List.of(
                        new TestTabModelObserver.DidMoveTabEvent(
                                tab3, /* newIndex= */ 2, /* oldIndex= */ 3),
                        new TestTabModelObserver.SplitTabAddedEvent(
                                splitTabId, List.of(tab1, tab3), visualData)),
                modelObserver.mEvents);
        assertEquals(List.of(splitTabId), tab1Observer.mSplitTabIdChanges);
        assertEquals(List.of(splitTabId), tab3Observer.mSplitTabIdChanges);

        // Cleanup:
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRegularModel.removeObserver(modelObserver);
                    tab1.removeObserver(tab1Observer);
                    tab3.removeObserver(tab3Observer);
                });
    }

    @Test
    @MediumTest
    public void testCreateSplit_NonadjacentTabs_SecondTabIsBeforeFirstTab_NotifyObservers() {
        // Arrange:
        Tab tab0 = getTabAt(/* index= */ 0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.STACKED, SplitTabVisualData.DEFAULT_SPLIT_RATIO);

        var modelObserver = new TestTabModelObserver();
        var tab3Observer = new TestTabObserver(tab3);
        var tab1Observer = new TestTabObserver(tab1);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRegularModel.addObserver(modelObserver);
                    tab3.addObserver(tab3Observer);
                    tab1.addObserver(tab1Observer);
                });
        assertTrue(modelObserver.mEvents.isEmpty());
        assertTrue(tab3Observer.mSplitTabIdChanges.isEmpty());
        assertTrue(tab1Observer.mSplitTabIdChanges.isEmpty());

        // Act:
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab3, tab1), visualData));

        // Assert:
        assertNotNull(splitTabId);
        assertTabsInOrderAre(List.of(tab0, tab2, tab3, tab1));
        assertEquals(
                Set.of(splitTabId), ThreadUtils.runOnUiThreadBlocking(mRegularModel::listSplits));

        var expectedSplitTabData = new SplitTabData(splitTabId, List.of(tab3, tab1), visualData);
        assertEquals(
                expectedSplitTabData,
                ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.getSplitTabData(splitTabId)));
        assertEquals(
                List.of(
                        new TestTabModelObserver.DidMoveTabEvent(
                                tab1, /* newIndex= */ 3, /* oldIndex= */ 1),
                        new TestTabModelObserver.SplitTabAddedEvent(
                                splitTabId, List.of(tab3, tab1), visualData)),
                modelObserver.mEvents);
        assertEquals(List.of(splitTabId), tab3Observer.mSplitTabIdChanges);
        assertEquals(List.of(splitTabId), tab1Observer.mSplitTabIdChanges);

        // Cleanup:
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRegularModel.removeObserver(modelObserver);
                    tab3.removeObserver(tab3Observer);
                    tab1.removeObserver(tab1Observer);
                });
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCreateSplit_ResetPendingTabClosureState() {
        // Arrange:
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);

        // Act:
        // Creating a non-adjacent split that reorders tabs to [tab0, tab1, tab3, tab2]. This should
        // reset PendingTabClosureManager's rewound list, so if we close tab2 then undo it, tab2
        // should be restored at index 3.
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab1, tab3), visualData));
        assertNotNull(splitTabId);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mRegularModel
                                .getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTab(tab2).allowUndo(true).build(),
                                        /* allowDialog= */ false));
        ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.cancelTabClosure(tab2.getId()));

        // Assert:
        assertTabsInOrderAre(List.of(tab0, tab1, tab3, tab2));
    }

    @Test
    @MediumTest
    public void testSplitView_IncognitoTabModel() {
        // Arrange:
        IncognitoNewTabPageStation incognitoPage =
                mInitialPageStation.openNewIncognitoTabOrWindowFast();
        TabModel incognitoModel =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> incognitoPage.getTabModelSelector().getModel(/* incognito= */ true));
        Tab incognitoTab1 = ThreadUtils.runOnUiThreadBlocking(incognitoPage::getTab);
        Tab incognitoTab2 =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                incognitoModel
                                        .getTabCreator()
                                        .createNewTab(
                                                new LoadUrlParams("about:blank"),
                                                TabLaunchType.FROM_CHROME_UI,
                                                /* parent= */ null));
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        var modelObserver = new TestTabModelObserver();
        var tab1Observer = new TestTabObserver(incognitoTab1);
        var tab2Observer = new TestTabObserver(incognitoTab2);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    incognitoModel.addObserver(modelObserver);
                    incognitoTab1.addObserver(tab1Observer);
                    incognitoTab2.addObserver(tab2Observer);
                });
        assertTrue(modelObserver.mEvents.isEmpty());
        assertTrue(tab1Observer.mSplitTabIdChanges.isEmpty());
        assertTrue(tab2Observer.mSplitTabIdChanges.isEmpty());

        // Act & Assert: createSplit
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                incognitoModel.createSplit(
                                        List.of(incognitoTab1, incognitoTab2), visualData));
        assertNotNull(splitTabId);
        assertEquals(splitTabId, incognitoTab1.getSplitTabId());
        assertEquals(splitTabId, incognitoTab2.getSplitTabId());
        assertEquals(
                Set.of(splitTabId), ThreadUtils.runOnUiThreadBlocking(incognitoModel::listSplits));
        assertTrue(ThreadUtils.runOnUiThreadBlocking(mRegularModel::listSplits).isEmpty());

        var expectedSplitTabData =
                new SplitTabData(splitTabId, List.of(incognitoTab1, incognitoTab2), visualData);
        assertEquals(
                expectedSplitTabData,
                ThreadUtils.runOnUiThreadBlocking(
                        () -> incognitoModel.getSplitTabData(splitTabId)));
        assertEquals(
                List.of(
                        new TestTabModelObserver.SplitTabAddedEvent(
                                splitTabId, List.of(incognitoTab1, incognitoTab2), visualData)),
                modelObserver.mEvents);
        assertEquals(List.of(splitTabId), tab1Observer.mSplitTabIdChanges);
        assertEquals(List.of(splitTabId), tab2Observer.mSplitTabIdChanges);

        // Act & Assert: setSplitTabVisualData
        var updatedVisualData =
                new SplitTabVisualData(SplitTabLayout.STACKED, visualData.getSplitRatio() + 0.1);
        ThreadUtils.runOnUiThreadBlocking(
                () -> incognitoModel.setSplitTabVisualData(splitTabId, updatedVisualData));
        SplitTabData updatedSplitTabData =
                ThreadUtils.runOnUiThreadBlocking(() -> incognitoModel.getSplitTabData(splitTabId));
        assertNotNull(updatedSplitTabData);
        assertEquals(updatedVisualData, updatedSplitTabData.visualData);
        assertEquals(
                List.of(
                        new TestTabModelObserver.SplitTabAddedEvent(
                                splitTabId, List.of(incognitoTab1, incognitoTab2), visualData),
                        new TestTabModelObserver.SplitTabVisualsChangedEvent(
                                splitTabId, visualData, updatedVisualData)),
                modelObserver.mEvents);

        // Act & Assert: reverseSplit
        ThreadUtils.runOnUiThreadBlocking(() -> incognitoModel.reverseSplit(splitTabId));
        assertEquals(
                new SplitTabData(
                        splitTabId, List.of(incognitoTab2, incognitoTab1), updatedVisualData),
                ThreadUtils.runOnUiThreadBlocking(
                        () -> incognitoModel.getSplitTabData(splitTabId)));
        assertEquals(
                List.of(incognitoTab2, incognitoTab1),
                incognitoModel.getForegroundTabsSupplier().get());
        assertEquals(
                List.of(
                        new TestTabModelObserver.SplitTabAddedEvent(
                                splitTabId, List.of(incognitoTab1, incognitoTab2), visualData),
                        new TestTabModelObserver.SplitTabVisualsChangedEvent(
                                splitTabId, visualData, updatedVisualData),
                        new TestTabModelObserver.DidMoveTabEvent(
                                incognitoTab1, /* newIndex= */ 1, /* oldIndex= */ 0),
                        new TestTabModelObserver.SplitTabContentsChangedEvent(
                                splitTabId,
                                /* prevTabs= */ List.of(incognitoTab1, incognitoTab2),
                                /* newTabs= */ List.of(incognitoTab2, incognitoTab1))),
                modelObserver.mEvents);

        // Act & Assert: unsplit
        ThreadUtils.runOnUiThreadBlocking(() -> incognitoModel.unsplit(splitTabId));
        assertEquals(
                List.of(
                        new TestTabModelObserver.SplitTabAddedEvent(
                                splitTabId, List.of(incognitoTab1, incognitoTab2), visualData),
                        new TestTabModelObserver.SplitTabVisualsChangedEvent(
                                splitTabId, visualData, updatedVisualData),
                        new TestTabModelObserver.DidMoveTabEvent(
                                incognitoTab1, /* newIndex= */ 1, /* oldIndex= */ 0),
                        new TestTabModelObserver.SplitTabContentsChangedEvent(
                                splitTabId,
                                /* prevTabs= */ List.of(incognitoTab1, incognitoTab2),
                                /* newTabs= */ List.of(incognitoTab2, incognitoTab1)),
                        new TestTabModelObserver.SplitTabRemovedEvent(
                                splitTabId, List.of(incognitoTab2, incognitoTab1))),
                modelObserver.mEvents);
        assertEquals(Arrays.asList(splitTabId, null), tab1Observer.mSplitTabIdChanges);
        assertEquals(Arrays.asList(splitTabId, null), tab2Observer.mSplitTabIdChanges);

        // Cleanup:
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    incognitoModel.removeObserver(modelObserver);
                    incognitoTab1.removeObserver(tab1Observer);
                    incognitoTab2.removeObserver(tab2Observer);
                });
    }

    @Test
    @MediumTest
    public void testGetSplitTabData_NonExistentSplitId() {
        // Arrange:
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        SplitTabId existingSplitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab1, tab2), visualData));
        assertNotNull(existingSplitTabId);

        // Act:
        SplitTabData splitTabData =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.getSplitTabData(SplitTabId.generateNew()));

        // Assert:
        assertNull(splitTabData);
    }

    @Test
    @MediumTest
    public void testUnsplit_SeparateTabsInPlaceAndNotifyObservers() {
        // Arrange:
        Tab tab0 = getTabAt(/* index= */ 0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab1, tab3), visualData));
        assertNotNull(splitTabId);
        assertTabsInOrderAre(List.of(tab0, tab1, tab3, tab2));

        var modelObserver = new TestTabModelObserver();
        Callback<@Nullable SplitTabId> tabObserverCallback =
                splitId -> {
                    // Neither tab is in the Split View when either is notified.
                    assertNull(splitId);
                    assertNull(tab1.getSplitTabId());
                    assertNull(tab3.getSplitTabId());
                    assertTrue(mRegularModel.listSplits().isEmpty());
                    assertNull(mRegularModel.getSplitTabData(splitTabId));

                    // TabModelObserver was notified before TabObserver.
                    assertEquals(
                            List.of(
                                    new TestTabModelObserver.SplitTabRemovedEvent(
                                            splitTabId, List.of(tab1, tab3))),
                            modelObserver.mEvents);
                };
        var tab1Observer = new TestTabObserver(tab1, tabObserverCallback);
        var tab3Observer = new TestTabObserver(tab3, tabObserverCallback);
        var tab2Observer = new TestTabObserver(tab2);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRegularModel.addObserver(modelObserver);
                    tab1.addObserver(tab1Observer);
                    tab3.addObserver(tab3Observer);
                    tab2.addObserver(tab2Observer);
                });
        assertTrue(modelObserver.mEvents.isEmpty());
        assertTrue(tab1Observer.mSplitTabIdChanges.isEmpty());
        assertTrue(tab3Observer.mSplitTabIdChanges.isEmpty());
        assertTrue(tab2Observer.mSplitTabIdChanges.isEmpty());

        // Act & Assert:
        // Unsplitting a non-existent SplitTabId is a no-op and does not notify observers.
        ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.unsplit(SplitTabId.generateNew()));
        assertEquals(splitTabId, tab1.getSplitTabId());
        assertEquals(splitTabId, tab3.getSplitTabId());
        assertEquals(
                Set.of(splitTabId), ThreadUtils.runOnUiThreadBlocking(mRegularModel::listSplits));
        assertTrue(modelObserver.mEvents.isEmpty());
        assertTrue(tab1Observer.mSplitTabIdChanges.isEmpty());
        assertTrue(tab3Observer.mSplitTabIdChanges.isEmpty());
        assertTrue(tab2Observer.mSplitTabIdChanges.isEmpty());

        // Unsplitting the existing Split View separates tabs in place and notifies observers.
        ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.unsplit(splitTabId));
        assertTabsInOrderAre(List.of(tab0, tab1, tab3, tab2));
        assertEquals(
                List.of(tab0, tab1, tab3, tab2),
                ThreadUtils.runOnUiThreadBlocking(
                        mCollectionModel::getAllTabsFromNativeForTesting));
        assertNull(tab1.getSplitTabId());
        assertNull(tab3.getSplitTabId());
        assertTrue(ThreadUtils.runOnUiThreadBlocking(mRegularModel::listSplits).isEmpty());
        assertEquals(
                List.of(
                        new TestTabModelObserver.SplitTabRemovedEvent(
                                splitTabId, List.of(tab1, tab3))),
                modelObserver.mEvents);
        assertEquals(Collections.singletonList(null), tab1Observer.mSplitTabIdChanges);
        assertEquals(Collections.singletonList(null), tab3Observer.mSplitTabIdChanges);
        assertTrue(tab2Observer.mSplitTabIdChanges.isEmpty());

        // Cleanup:
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRegularModel.removeObserver(modelObserver);
                    tab1.removeObserver(tab1Observer);
                    tab3.removeObserver(tab3Observer);
                    tab2.removeObserver(tab2Observer);
                });
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testUnsplit_PreservePendingClosures() {
        // Arrange:
        Tab tab0 = getTabAt(0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab closedTab = createTab();
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab1, tab2), visualData));
        assertNotNull(splitTabId);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mRegularModel
                                .getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTab(closedTab)
                                                .allowUndo(true)
                                                .build(),
                                        /* allowDialog= */ false));
        assertTrue(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.isClosurePending(closedTab.getId())));

        // Act:
        ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.unsplit(splitTabId));

        // Assert:
        assertTrue(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.isClosurePending(closedTab.getId())));
        assertFalse(closedTab.isDestroyed());
        ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.cancelTabClosure(closedTab.getId()));
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, closedTab));
    }

    @Test
    @MediumTest
    public void testReverseSplit_ReversePaneOrderAndNotifyObservers() {
        // Arrange: [tab0, (tab1*, tab2), tab3]
        Tab tab0 = getTabAt(/* index= */ 0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        var visualData = new SplitTabVisualData(SplitTabLayout.STACKED, 0.3);
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            SplitTabId id =
                                    mRegularModel.createSplit(List.of(tab1, tab2), visualData);
                            mRegularModel.setIndex(/* i= */ 1, TabSelectionType.FROM_USER);
                            return id;
                        });
        assertNotNull(splitTabId);

        var currentTabObserver = new TestCurrentTabObserver();
        var foregroundTabObserver = new TestForegroundTabObserver(mRegularModel);

        var splitViewVerifier =
                new SplitViewVerifier(mCollectionModel, currentTabObserver, foregroundTabObserver);
        splitViewVerifier.expect(
                /* activeTab= */ tab1,
                /* foregroundTabs= */ List.of(tab1, tab2),
                /* splitTabDataList= */ List.of(
                        new SplitTabData(splitTabId, List.of(tab1, tab2), visualData)),
                /* allTabs= */ List.of(tab0, tab1, tab2, tab3),
                /* activeTabChanges= */ List.of(),
                /* foregroundTabChanges= */ List.of());
        ThreadUtils.runOnUiThreadBlocking(splitViewVerifier::verify);

        var modelObserver =
                new TestTabModelObserver(
                        /* onSplitTabRemovedCallback= */ null,
                        /* onSplitTabVisualsChangedCallback= */ null,
                        /* onSplitTabContentsChangedCallback= */ splitViewVerifier::verify,
                        /* onDidMoveTabCallback= */ splitViewVerifier::verify);
        var tab1Observer = new TestTabObserver(tab1);
        var tab2Observer = new TestTabObserver(tab2);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRegularModel.getCurrentTabSupplier().addSyncObserver(currentTabObserver);
                    mRegularModel
                            .getForegroundTabsSupplier()
                            .addSyncObserver(foregroundTabObserver);
                    mRegularModel.addObserver(modelObserver);
                    tab1.addObserver(tab1Observer);
                    tab2.addObserver(tab2Observer);
                });
        List<TestTabModelObserver.Event> expectedEvents = new ArrayList<>();

        try {
            // Act & Assert: [tab0, (tab1*, tab2), tab3] -> [tab0, (tab2, tab1*), tab3].
            splitViewVerifier.expect(
                    /* activeTab= */ tab1,
                    /* foregroundTabs= */ List.of(tab2, tab1),
                    /* splitTabDataList= */ List.of(
                            new SplitTabData(splitTabId, List.of(tab2, tab1), visualData)),
                    /* allTabs= */ List.of(tab0, tab2, tab1, tab3),
                    /* activeTabChanges= */ List.of(),
                    /* foregroundTabChanges= */ List.of(List.of(tab2, tab1)));
            expectedEvents.add(
                    new TestTabModelObserver.DidMoveTabEvent(
                            tab1, /* newIndex= */ 2, /* oldIndex= */ 1));
            expectedEvents.add(
                    new TestTabModelObserver.SplitTabContentsChangedEvent(
                            splitTabId,
                            /* prevTabs= */ List.of(tab1, tab2),
                            /* newTabs= */ List.of(tab2, tab1)));
            ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.reverseSplit(splitTabId));
            ThreadUtils.runOnUiThreadBlocking(splitViewVerifier::verify);
            assertEquals(expectedEvents, modelObserver.mEvents);
            assertTrue(tab1Observer.mSplitTabIdChanges.isEmpty());
            assertTrue(tab2Observer.mSplitTabIdChanges.isEmpty());

            // Act & Assert: [tab0, (tab2, tab1*), tab3] -> [tab0, (tab1*, tab2), tab3].
            splitViewVerifier.expect(
                    /* activeTab= */ tab1,
                    /* foregroundTabs= */ List.of(tab1, tab2),
                    /* splitTabDataList= */ List.of(
                            new SplitTabData(splitTabId, List.of(tab1, tab2), visualData)),
                    /* allTabs= */ List.of(tab0, tab1, tab2, tab3),
                    /* activeTabChanges= */ List.of(),
                    /* foregroundTabChanges= */ List.of(List.of(tab2, tab1), List.of(tab1, tab2)));
            expectedEvents.add(
                    new TestTabModelObserver.DidMoveTabEvent(
                            tab2, /* newIndex= */ 2, /* oldIndex= */ 1));
            expectedEvents.add(
                    new TestTabModelObserver.SplitTabContentsChangedEvent(
                            splitTabId,
                            /* prevTabs= */ List.of(tab2, tab1),
                            /* newTabs= */ List.of(tab1, tab2)));
            ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.reverseSplit(splitTabId));
            ThreadUtils.runOnUiThreadBlocking(splitViewVerifier::verify);
            assertEquals(expectedEvents, modelObserver.mEvents);
            assertTrue(tab1Observer.mSplitTabIdChanges.isEmpty());
            assertTrue(tab2Observer.mSplitTabIdChanges.isEmpty());

            // Act & Assert: activate tab0, then [tab0*, (tab1, tab2), tab3] ->
            // [tab0*, (tab2, tab1), tab3].
            ThreadUtils.runOnUiThreadBlocking(
                    () -> mRegularModel.setIndex(/* i= */ 0, TabSelectionType.FROM_USER));
            splitViewVerifier.expect(
                    /* activeTab= */ tab0,
                    /* foregroundTabs= */ List.of(tab0),
                    /* splitTabDataList= */ List.of(
                            new SplitTabData(splitTabId, List.of(tab2, tab1), visualData)),
                    /* allTabs= */ List.of(tab0, tab2, tab1, tab3),
                    /* activeTabChanges= */ List.of(tab0),
                    /* foregroundTabChanges= */ List.of(
                            List.of(tab2, tab1), List.of(tab1, tab2), List.of(tab0)));
            expectedEvents.add(
                    new TestTabModelObserver.DidMoveTabEvent(
                            tab1, /* newIndex= */ 2, /* oldIndex= */ 1));
            expectedEvents.add(
                    new TestTabModelObserver.SplitTabContentsChangedEvent(
                            splitTabId,
                            /* prevTabs= */ List.of(tab1, tab2),
                            /* newTabs= */ List.of(tab2, tab1)));
            ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.reverseSplit(splitTabId));
            ThreadUtils.runOnUiThreadBlocking(splitViewVerifier::verify);
            assertEquals(expectedEvents, modelObserver.mEvents);
            assertTrue(tab1Observer.mSplitTabIdChanges.isEmpty());
            assertTrue(tab2Observer.mSplitTabIdChanges.isEmpty());
        } finally {
            // Cleanup:
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        mRegularModel.getCurrentTabSupplier().removeObserver(currentTabObserver);
                        mRegularModel
                                .getForegroundTabsSupplier()
                                .removeObserver(foregroundTabObserver);
                        mRegularModel.removeObserver(modelObserver);
                        tab1.removeObserver(tab1Observer);
                        tab2.removeObserver(tab2Observer);
                    });
        }
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testReverseSplit_CommitPendingClosures() {
        // Arrange:
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab closedTab = createTab();
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab1, tab2), visualData));
        assertNotNull(splitTabId);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mRegularModel
                                .getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTab(closedTab)
                                                .allowUndo(true)
                                                .build(),
                                        /* allowDialog= */ false));
        assertTrue(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.isClosurePending(closedTab.getId())));
        assertFalse(closedTab.isDestroyed());

        // Act:
        ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.reverseSplit(splitTabId));

        // Assert:
        assertFalse(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.isClosurePending(closedTab.getId())));
        assertTrue(closedTab.isDestroyed());
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testReverseSplit_ResetPendingTabClosureState() {
        // Arrange:
        Tab tab0 = getTabAt(/* index= */ 0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab1, tab2), visualData));
        assertNotNull(splitTabId);
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, tab3));

        // Act:
        // Reversing reorders tabs to [tab0, tab2, tab1, tab3] and resets
        // PendingTabClosureManager's rewound list, so closing and undoing tab1 restores it at
        // index 2 rather than its pre-reverse index 1.
        ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.reverseSplit(splitTabId));
        assertTabsInOrderAre(List.of(tab0, tab2, tab1, tab3));
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mRegularModel
                                .getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTab(tab1).allowUndo(true).build(),
                                        /* allowDialog= */ false));
        ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.cancelTabClosure(tab1.getId()));

        // Assert:
        assertTabsInOrderAre(List.of(tab0, tab2, tab1, tab3));
    }

    @Test
    @MediumTest
    public void testSetSplitTabVisualData_UpdateAndNotifyObservers() {
        // Arrange:
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        var initialVisualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab1, tab2), initialVisualData));
        assertNotNull(splitTabId);
        var initialSplitTabData =
                new SplitTabData(splitTabId, List.of(tab1, tab2), initialVisualData);
        assertEquals(
                initialSplitTabData,
                ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.getSplitTabData(splitTabId)));

        var modelObserver =
                new TestTabModelObserver(
                        /* onSplitTabRemovedCallback= */ null,
                        /* onSplitTabVisualsChangedCallback= */ newVisualData -> {
                            SplitTabData liveData = mRegularModel.getSplitTabData(splitTabId);
                            assertNotNull(liveData);
                            assertEquals(newVisualData, liveData.visualData);
                        });
        ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.addObserver(modelObserver));
        assertTrue(modelObserver.mEvents.isEmpty());

        // Act & Assert: unchanged visual data is a no-op.
        var unchangedVisualData =
                new SplitTabVisualData(
                        initialVisualData.getSplitLayout(), initialVisualData.getSplitRatio());
        ThreadUtils.runOnUiThreadBlocking(
                () -> mRegularModel.setSplitTabVisualData(splitTabId, unchangedVisualData));
        assertEquals(
                initialSplitTabData,
                ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.getSplitTabData(splitTabId)));
        assertTrue(modelObserver.mEvents.isEmpty());

        // Act & Assert: layout-only update preserves ratio.
        var layoutUpdatedVisualData =
                new SplitTabVisualData(SplitTabLayout.STACKED, initialVisualData.getSplitRatio());
        ThreadUtils.runOnUiThreadBlocking(
                () -> mRegularModel.setSplitTabVisualData(splitTabId, layoutUpdatedVisualData));
        assertEquals(
                new SplitTabData(
                        initialSplitTabData.splitId,
                        initialSplitTabData.tabs,
                        layoutUpdatedVisualData),
                ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.getSplitTabData(splitTabId)));

        // Act & Assert: ratio-only update preserves layout.
        var ratioUpdatedVisualData =
                new SplitTabVisualData(
                        layoutUpdatedVisualData.getSplitLayout(),
                        layoutUpdatedVisualData.getSplitRatio() + 0.1);
        ThreadUtils.runOnUiThreadBlocking(
                () -> mRegularModel.setSplitTabVisualData(splitTabId, ratioUpdatedVisualData));
        assertEquals(
                new SplitTabData(
                        initialSplitTabData.splitId,
                        initialSplitTabData.tabs,
                        ratioUpdatedVisualData),
                ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.getSplitTabData(splitTabId)));

        // Act & Assert: updating both layout and ratio notifies once atomically.
        var layoutAndRatioUpdatedVisualData =
                new SplitTabVisualData(SplitTabLayout.SIDE_BY_SIDE, 1.0);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mRegularModel.setSplitTabVisualData(
                                splitTabId, layoutAndRatioUpdatedVisualData));
        assertEquals(
                new SplitTabData(
                        initialSplitTabData.splitId,
                        initialSplitTabData.tabs,
                        layoutAndRatioUpdatedVisualData),
                ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.getSplitTabData(splitTabId)));
        assertEquals(
                List.of(
                        new TestTabModelObserver.SplitTabVisualsChangedEvent(
                                splitTabId, initialVisualData, layoutUpdatedVisualData),
                        new TestTabModelObserver.SplitTabVisualsChangedEvent(
                                splitTabId, layoutUpdatedVisualData, ratioUpdatedVisualData),
                        new TestTabModelObserver.SplitTabVisualsChangedEvent(
                                splitTabId,
                                ratioUpdatedVisualData,
                                layoutAndRatioUpdatedVisualData)),
                modelObserver.mEvents);

        // Cleanup:
        ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.removeObserver(modelObserver));
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testSetSplitTabVisualData_PreservePendingClosures() {
        // Arrange:
        Tab tab0 = getTabAt(/* index= */ 0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab closedTab = createTab();
        var initialVisualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab1, tab2), initialVisualData));
        assertNotNull(splitTabId);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mRegularModel
                                .getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTab(closedTab)
                                                .allowUndo(true)
                                                .build(),
                                        /* allowDialog= */ false));
        assertTrue(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.isClosurePending(closedTab.getId())));

        var updatedVisualData = new SplitTabVisualData(SplitTabLayout.STACKED, 0.3);

        // Act:
        ThreadUtils.runOnUiThreadBlocking(
                () -> mRegularModel.setSplitTabVisualData(splitTabId, updatedVisualData));

        // Assert:
        SplitTabData splitTabData =
                ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.getSplitTabData(splitTabId));
        assertNotNull(splitTabData);
        assertEquals(updatedVisualData, splitTabData.visualData);
        assertTrue(
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.isClosurePending(closedTab.getId())));
        assertFalse(closedTab.isDestroyed());
        ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.cancelTabClosure(closedTab.getId()));
        assertTabsInOrderAre(List.of(tab0, tab1, tab2, closedTab));
    }

    @Test
    @MediumTest
    public void testForegroundTabsSupplier_SingleTabModeAndSplitView() {
        // Arrange:
        Tab tab0 = getTabAt(/* index= */ 0);
        Tab tab1 = createTab();
        assertEquals(tab1, getCurrentTab());

        // Act & Assert: single-tab mode returns an unmodifiable list with the active tab.
        List<Tab> foregroundTabs = mRegularModel.getForegroundTabsSupplier().get();
        assertEquals(List.of(tab1), foregroundTabs);
        assertThrows(UnsupportedOperationException.class, () -> foregroundTabs.add(tab0));

        ThreadUtils.runOnUiThreadBlocking(
                () -> mRegularModel.setIndex(0, TabSelectionType.FROM_USER));
        assertEquals(List.of(tab0), mRegularModel.getForegroundTabsSupplier().get());

        // Arrange: create a Split View with tab0 and tab1.
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mRegularModel.createSplit(List.of(tab0, tab1), visualData));
        assertNotNull(splitTabId);

        // Act & Assert: Split View returns both panes in pane order regardless of active pane.
        assertEquals(List.of(tab0, tab1), mRegularModel.getForegroundTabsSupplier().get());
        ThreadUtils.runOnUiThreadBlocking(
                () -> mRegularModel.setIndex(1, TabSelectionType.FROM_USER));
        assertEquals(tab1, getCurrentTab());
        assertEquals(List.of(tab0, tab1), mRegularModel.getForegroundTabsSupplier().get());

        // Arrange: unsplit the Split View.
        ThreadUtils.runOnUiThreadBlocking(() -> mRegularModel.unsplit(splitTabId));

        // Act & Assert: returns only the active tab again.
        assertEquals(List.of(tab1), mRegularModel.getForegroundTabsSupplier().get());
    }

    @Test
    @MediumTest
    public void testForegroundTabsSupplier_SwitchBetweenStandaloneTabAndSplitViews() {
        // Arrange:
        Tab tab0 = getTabAt(/* index= */ 0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        Tab tab3 = createTab();
        Tab tab4 = createTab();
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        SplitTabId split1Id =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            mRegularModel.setIndex(0, TabSelectionType.FROM_USER);
                            SplitTabId id1 =
                                    mRegularModel.createSplit(List.of(tab1, tab2), visualData);
                            assertNotNull(
                                    mRegularModel.createSplit(List.of(tab3, tab4), visualData));
                            return id1;
                        });
        assertNotNull(split1Id);
        assertEquals(List.of(tab0), mRegularModel.getForegroundTabsSupplier().get());

        var observer = new TestForegroundTabObserver(mRegularModel);
        ThreadUtils.runOnUiThreadBlocking(
                () -> mRegularModel.getForegroundTabsSupplier().addSyncObserver(observer));

        // Act: switch standalone -> Split View 1 -> Split View 2 -> standalone, then unsplit an
        // inactive Split View.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRegularModel.setIndex(mRegularModel.indexOf(tab2), TabSelectionType.FROM_USER);
                    mRegularModel.setIndex(mRegularModel.indexOf(tab4), TabSelectionType.FROM_USER);
                    mRegularModel.setIndex(0, TabSelectionType.FROM_USER);
                    mRegularModel.unsplit(split1Id);
                });

        // Assert: foreground tabs update in pane order and getCurrentTabSupplier() is already
        // updated when foreground-tabs observers are notified.
        assertEquals(List.of(tab0), mRegularModel.getForegroundTabsSupplier().get());
        assertEquals(
                List.of(List.of(tab1, tab2), List.of(tab3, tab4), List.of(tab0)),
                observer.getObservedForegroundTabs());
        assertEquals(List.of(tab2, tab4, tab0), observer.getObservedCurrentTabs());

        // Cleanup:
        ThreadUtils.runOnUiThreadBlocking(
                () -> mRegularModel.getForegroundTabsSupplier().removeObserver(observer));
    }

    @Test
    @MediumTest
    public void testForegroundTabsSupplier_SwitchActiveTabInsideSplitView() {
        // Arrange:
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertNotNull(mRegularModel.createSplit(List.of(tab1, tab2), visualData));
                    mRegularModel.setIndex(mRegularModel.indexOf(tab1), TabSelectionType.FROM_USER);
                });
        var observer = new TestForegroundTabObserver(mRegularModel);
        ThreadUtils.runOnUiThreadBlocking(
                () -> mRegularModel.getForegroundTabsSupplier().addSyncObserver(observer));

        // Act: switch active tab between panes of the same Split View.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mRegularModel.setIndex(
                                mRegularModel.indexOf(tab2), TabSelectionType.FROM_USER));

        // Assert: current tab changes, but foreground tabs remain unchanged without notifying.
        assertEquals(tab2, getCurrentTab());
        assertEquals(List.of(tab1, tab2), mRegularModel.getForegroundTabsSupplier().get());
        assertTrue(observer.getObservedForegroundTabs().isEmpty());

        // Cleanup:
        ThreadUtils.runOnUiThreadBlocking(
                () -> mRegularModel.getForegroundTabsSupplier().removeObserver(observer));
    }

    @Test
    @MediumTest
    public void
            testForegroundTabsSupplier_CloseInactiveTabInSplitView_OnlyNotifyFinalForegroundTabState() {
        // Arrange: [tab0 | tab1]; make tab0 the active tab.
        Tab tab0 = getTabAt(/* index= */ 0);
        Tab tab1 = createTab();
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertNotNull(mRegularModel.createSplit(List.of(tab0, tab1), visualData));
                    mRegularModel.setIndex(mRegularModel.indexOf(tab0), TabSelectionType.FROM_USER);
                });
        assertEquals(tab0, getCurrentTab());
        assertEquals(List.of(tab0, tab1), mRegularModel.getForegroundTabsSupplier().get());

        // Arrange: TestForegroundTabObserver to assert live states after closing tab1.
        var observer =
                new TestForegroundTabObserver(
                        mRegularModel,
                        /* onForegroundTabsChangedCallback= */ () -> {
                            assertEquals(1, mRegularModel.getCount());
                            assertNull(mRegularModel.getTabById(tab1.getId()));
                        });
        ThreadUtils.runOnUiThreadBlocking(
                () -> mRegularModel.getForegroundTabsSupplier().addSyncObserver(observer));
        assertTrue(observer.getObservedForegroundTabs().isEmpty());

        // Act: close tab1.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mRegularModel
                                .getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTab(tab1).allowUndo(false).build(),
                                        /* allowDialog= */ false));

        // Assert:
        assertEquals(tab0, getCurrentTab());
        assertEquals(List.of(tab0), mRegularModel.getForegroundTabsSupplier().get());
        assertEquals(List.of(List.of(tab0)), observer.getObservedForegroundTabs());
        assertEquals(List.of(tab0), observer.getObservedCurrentTabs());

        // Cleanup:
        ThreadUtils.runOnUiThreadBlocking(
                () -> mRegularModel.getForegroundTabsSupplier().removeObserver(observer));
    }

    @Test
    @MediumTest
    public void
            testForegroundTabsSupplier_CloseActiveTabInSplitView_OnlyNotifyFinalForegroundTabState() {
        // Arrange: [tab0 | tab1]; make tab0 the active tab.
        Tab tab0 = getTabAt(/* index= */ 0);
        Tab tab1 = createTab();
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertNotNull(mRegularModel.createSplit(List.of(tab0, tab1), visualData));
                    mRegularModel.setIndex(mRegularModel.indexOf(tab0), TabSelectionType.FROM_USER);
                });
        assertEquals(tab0, getCurrentTab());
        assertEquals(List.of(tab0, tab1), mRegularModel.getForegroundTabsSupplier().get());

        // Arrange: TestForegroundTabObserver to assert live states after closing tab0.
        var observer =
                new TestForegroundTabObserver(
                        mRegularModel,
                        /* onForegroundTabsChangedCallback= */ () -> {
                            assertEquals(1, mRegularModel.getCount());
                            assertNull(mRegularModel.getTabById(tab0.getId()));
                        });
        ThreadUtils.runOnUiThreadBlocking(
                () -> mRegularModel.getForegroundTabsSupplier().addSyncObserver(observer));
        assertTrue(observer.getObservedForegroundTabs().isEmpty());

        // Act: close tab0.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mRegularModel
                                .getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTab(tab0).allowUndo(false).build(),
                                        /* allowDialog= */ false));

        // Assert: foreground tabs transition directly from [tab0, tab1] to [tab1] without
        // emitting the closing tab [tab0] alone.
        assertEquals(tab1, getCurrentTab());
        assertEquals(List.of(tab1), mRegularModel.getForegroundTabsSupplier().get());
        assertEquals(List.of(List.of(tab1)), observer.getObservedForegroundTabs());
        assertEquals(List.of(tab1), observer.getObservedCurrentTabs());

        // Cleanup:
        ThreadUtils.runOnUiThreadBlocking(
                () -> mRegularModel.getForegroundTabsSupplier().removeObserver(observer));
    }

    @Test
    @MediumTest
    public void testForegroundTabsSupplier_CloseTabInInactiveSplitView_DoNotNotify() {
        // Arrange: (tab0, [tab1 | tab2]); make tab0 the active tab.
        Tab tab0 = getTabAt(/* index= */ 0);
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertNotNull(mRegularModel.createSplit(List.of(tab1, tab2), visualData));
                    mRegularModel.setIndex(mRegularModel.indexOf(tab0), TabSelectionType.FROM_USER);
                });
        assertEquals(tab0, getCurrentTab());
        assertEquals(List.of(tab0), mRegularModel.getForegroundTabsSupplier().get());

        // Arrange: TestForegroundTabObserver to verify no notification after closing tab1.
        var observer = new TestForegroundTabObserver(mRegularModel);
        ThreadUtils.runOnUiThreadBlocking(
                () -> mRegularModel.getForegroundTabsSupplier().addSyncObserver(observer));
        assertTrue(observer.getObservedForegroundTabs().isEmpty());

        // Act: close tab1.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mRegularModel
                                .getTabRemover()
                                .closeTabs(
                                        TabClosureParams.closeTab(tab1).allowUndo(false).build(),
                                        /* allowDialog= */ false));

        // Assert:
        assertEquals(tab0, getCurrentTab());
        assertEquals(List.of(tab0), mRegularModel.getForegroundTabsSupplier().get());
        assertTrue(observer.getObservedForegroundTabs().isEmpty());

        // Cleanup:
        ThreadUtils.runOnUiThreadBlocking(
                () -> mRegularModel.getForegroundTabsSupplier().removeObserver(observer));
    }

    @Test
    @MediumTest
    public void testForegroundTabsSupplier_DetachTabForReparenting() {
        // Arrange:
        Tab tab0 = getCurrentTab();
        Tab tab1 = createTab();
        Tab tab2 = createTab();
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertNotNull(mRegularModel.createSplit(List.of(tab1, tab2), visualData));
                    mRegularModel.setIndex(mRegularModel.indexOf(tab1), TabSelectionType.FROM_USER);
                });

        // Act & Assert: detaching the inactive split partner updates foreground tabs to [tab1].
        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.detachTabForReparenting(tab2));
        assertEquals(tab1, getCurrentTab());
        assertEquals(List.of(tab1), mRegularModel.getForegroundTabsSupplier().get());

        // Act & Assert: detaching the active tab clears currentTab and foreground tabs.
        ThreadUtils.runOnUiThreadBlocking(() -> mCollectionModel.detachTabForReparenting(tab1));
        assertNull(getCurrentTab());
        assertTrue(mRegularModel.getForegroundTabsSupplier().get().isEmpty());

        // Cleanup:
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRegularModel.setIndex(mRegularModel.indexOf(tab0), TabSelectionType.FROM_USER);
                    tab1.destroy();
                    tab2.destroy();
                });
    }

    @Test
    @MediumTest
    public void testForegroundTabsSupplier_IncognitoTabModel() {
        // Arrange:
        IncognitoNewTabPageStation incognitoPage1 =
                mInitialPageStation.openNewIncognitoTabOrWindowFast();
        Tab incognitoTab1 = incognitoPage1.getTab();
        IncognitoNewTabPageStation incognitoPage2 = incognitoPage1.openNewIncognitoTabFast();
        Tab incognitoTab2 = incognitoPage2.getTab();
        TabModel incognitoModel =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> incognitoPage2.getTabModelSelector().getModel(/* incognito= */ true));
        assertEquals(incognitoTab2, incognitoModel.getCurrentTabSupplier().get());
        var visualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);

        var observer = new TestForegroundTabObserver(incognitoModel);
        ThreadUtils.runOnUiThreadBlocking(
                () -> incognitoModel.getForegroundTabsSupplier().addSyncObserver(observer));

        // Act: create Split View, unsplit, then switch active tab.
        SplitTabId splitTabId =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            SplitTabId id =
                                    incognitoModel.createSplit(
                                            List.of(incognitoTab1, incognitoTab2), visualData);
                            assertNotNull(id);
                            incognitoModel.unsplit(id);
                            incognitoModel.setIndex(
                                    incognitoModel.indexOf(incognitoTab1),
                                    TabSelectionType.FROM_USER);
                            return id;
                        });

        // Assert: IncognitoTabModelImpl forwards Split View foreground tabs and updates
        // getCurrentTabSupplier() before notifying getForegroundTabsSupplier() observers.
        assertNotNull(splitTabId);
        assertEquals(List.of(incognitoTab1), incognitoModel.getForegroundTabsSupplier().get());
        assertEquals(
                List.of(
                        List.of(incognitoTab1, incognitoTab2),
                        List.of(incognitoTab2),
                        List.of(incognitoTab1)),
                observer.getObservedForegroundTabs());
        assertEquals(
                List.of(incognitoTab2, incognitoTab2, incognitoTab1),
                observer.getObservedCurrentTabs());

        // Cleanup:
        ThreadUtils.runOnUiThreadBlocking(
                () -> incognitoModel.getForegroundTabsSupplier().removeObserver(observer));
    }

    private static final class TestTabObserver implements TabObserver {
        /** Recorded {@link SplitTabId} values in invocation order. */
        private final List<@Nullable SplitTabId> mSplitTabIdChanges = new ArrayList<>();

        /** The {@link Tab} expected on every {@link #onSplitTabIdChanged} callback. */
        private final Tab mExpectedTab;

        /** Optional callback invoked during {@link #onSplitTabIdChanged} to assert live state. */
        private final @Nullable Callback<@Nullable SplitTabId> mOnSplitTabIdChangedCallback;

        TestTabObserver(Tab expectedTab) {
            this(expectedTab, /* onSplitTabIdChangedCallback= */ null);
        }

        TestTabObserver(
                Tab expectedTab,
                @Nullable Callback<@Nullable SplitTabId> onSplitTabIdChangedCallback) {
            mExpectedTab = expectedTab;
            mOnSplitTabIdChangedCallback = onSplitTabIdChangedCallback;
        }

        @Override
        public void onSplitTabIdChanged(Tab tab, @Nullable SplitTabId splitTabId) {
            assertEquals(mExpectedTab, tab);
            mSplitTabIdChanges.add(splitTabId);
            if (mOnSplitTabIdChangedCallback != null) {
                mOnSplitTabIdChangedCallback.onResult(splitTabId);
            }
        }
    }

    private static final class TestTabModelObserver implements TabModelObserver {
        private interface Event {}

        private static final class DidMoveTabEvent implements Event {
            private final Tab mTab;
            private final int mNewIndex;
            private final int mOldIndex;

            DidMoveTabEvent(Tab tab, int newIndex, int oldIndex) {
                mTab = tab;
                mNewIndex = newIndex;
                mOldIndex = oldIndex;
            }

            @Override
            public boolean equals(@Nullable Object obj) {
                return obj instanceof DidMoveTabEvent other
                        && Objects.equals(mTab, other.mTab)
                        && mNewIndex == other.mNewIndex
                        && mOldIndex == other.mOldIndex;
            }

            @Override
            public int hashCode() {
                return Objects.hash(mTab, mNewIndex, mOldIndex);
            }
        }

        private static final class SplitTabAddedEvent implements Event {
            private final SplitTabId mSplitId;
            private final List<Tab> mTabs;
            private final SplitTabVisualData mVisualData;

            SplitTabAddedEvent(SplitTabId splitId, List<Tab> tabs, SplitTabVisualData visualData) {
                mSplitId = splitId;
                mTabs = List.copyOf(tabs);
                mVisualData = visualData;
            }

            @Override
            public boolean equals(@Nullable Object obj) {
                return obj instanceof SplitTabAddedEvent other
                        && Objects.equals(mSplitId, other.mSplitId)
                        && Objects.equals(mTabs, other.mTabs)
                        && Objects.equals(mVisualData, other.mVisualData);
            }

            @Override
            public int hashCode() {
                return Objects.hash(mSplitId, mTabs, mVisualData);
            }
        }

        private static final class SplitTabRemovedEvent implements Event {
            private final SplitTabId mSplitId;
            private final List<Tab> mTabs;

            SplitTabRemovedEvent(SplitTabId splitId, List<Tab> tabs) {
                mSplitId = splitId;
                mTabs = List.copyOf(tabs);
            }

            @Override
            public boolean equals(@Nullable Object obj) {
                return obj instanceof SplitTabRemovedEvent other
                        && Objects.equals(mSplitId, other.mSplitId)
                        && Objects.equals(mTabs, other.mTabs);
            }

            @Override
            public int hashCode() {
                return Objects.hash(mSplitId, mTabs);
            }
        }

        private static final class SplitTabContentsChangedEvent implements Event {
            private final SplitTabId mSplitId;
            private final List<Tab> mPrevTabs;
            private final List<Tab> mNewTabs;

            SplitTabContentsChangedEvent(
                    SplitTabId splitId, List<Tab> prevTabs, List<Tab> newTabs) {
                mSplitId = splitId;
                mPrevTabs = List.copyOf(prevTabs);
                mNewTabs = List.copyOf(newTabs);
            }

            @Override
            public boolean equals(@Nullable Object obj) {
                return obj instanceof SplitTabContentsChangedEvent other
                        && Objects.equals(mSplitId, other.mSplitId)
                        && Objects.equals(mPrevTabs, other.mPrevTabs)
                        && Objects.equals(mNewTabs, other.mNewTabs);
            }

            @Override
            public int hashCode() {
                return Objects.hash(mSplitId, mPrevTabs, mNewTabs);
            }
        }

        private static final class SplitTabVisualsChangedEvent implements Event {
            private final SplitTabId mSplitId;
            private final SplitTabVisualData mOldVisualData;
            private final SplitTabVisualData mNewVisualData;

            SplitTabVisualsChangedEvent(
                    SplitTabId splitId,
                    SplitTabVisualData oldVisualData,
                    SplitTabVisualData newVisualData) {
                mSplitId = splitId;
                mOldVisualData = oldVisualData;
                mNewVisualData = newVisualData;
            }

            @Override
            public boolean equals(@Nullable Object obj) {
                return obj instanceof SplitTabVisualsChangedEvent other
                        && Objects.equals(mSplitId, other.mSplitId)
                        && Objects.equals(mOldVisualData, other.mOldVisualData)
                        && Objects.equals(mNewVisualData, other.mNewVisualData);
            }

            @Override
            public int hashCode() {
                return Objects.hash(mSplitId, mOldVisualData, mNewVisualData);
            }
        }

        /** Recorded observer events in invocation order. */
        private final List<Event> mEvents = new ArrayList<>();

        /** Optional callback invoked during {@link #didMoveTab} to assert live state. */
        private final @Nullable Runnable mOnDidMoveTabCallback;

        /** Optional callback invoked during {@link #onSplitTabRemoved} to assert live state. */
        private final @Nullable Runnable mOnSplitTabRemovedCallback;

        /**
         * Optional callback invoked during {@link #onSplitTabContentsChanged} to assert live state.
         */
        private final @Nullable Runnable mOnSplitTabContentsChangedCallback;

        /**
         * Optional callback invoked during {@link #onSplitTabVisualsChanged} to assert live state.
         */
        private final @Nullable Callback<SplitTabVisualData> mOnSplitTabVisualsChangedCallback;

        TestTabModelObserver() {
            this(
                    /* onSplitTabRemovedCallback= */ null,
                    /* onSplitTabVisualsChangedCallback= */ null);
        }

        TestTabModelObserver(@Nullable Runnable onSplitTabRemovedCallback) {
            this(onSplitTabRemovedCallback, /* onSplitTabVisualsChangedCallback= */ null);
        }

        TestTabModelObserver(
                @Nullable Runnable onSplitTabRemovedCallback,
                @Nullable Callback<SplitTabVisualData> onSplitTabVisualsChangedCallback) {
            this(
                    onSplitTabRemovedCallback,
                    onSplitTabVisualsChangedCallback,
                    /* onSplitTabContentsChangedCallback= */ null,
                    /* onDidMoveTabCallback= */ null);
        }

        TestTabModelObserver(
                @Nullable Runnable onSplitTabRemovedCallback,
                @Nullable Callback<SplitTabVisualData> onSplitTabVisualsChangedCallback,
                @Nullable Runnable onSplitTabContentsChangedCallback,
                @Nullable Runnable onDidMoveTabCallback) {
            mOnSplitTabRemovedCallback = onSplitTabRemovedCallback;
            mOnSplitTabVisualsChangedCallback = onSplitTabVisualsChangedCallback;
            mOnSplitTabContentsChangedCallback = onSplitTabContentsChangedCallback;
            mOnDidMoveTabCallback = onDidMoveTabCallback;
        }

        @Override
        public void didMoveTab(Tab tab, int newIndex, int curIndex) {
            mEvents.add(new DidMoveTabEvent(tab, newIndex, curIndex));
            if (mOnDidMoveTabCallback != null) {
                mOnDidMoveTabCallback.run();
            }
        }

        @Override
        public void onSplitTabAdded(
                SplitTabId splitId, List<Tab> tabs, SplitTabVisualData visualData) {
            mEvents.add(new SplitTabAddedEvent(splitId, tabs, visualData));
        }

        @Override
        public void onSplitTabRemoved(SplitTabId splitId, List<Tab> tabs) {
            mEvents.add(new SplitTabRemovedEvent(splitId, tabs));
            if (mOnSplitTabRemovedCallback != null) {
                mOnSplitTabRemovedCallback.run();
            }
        }

        @Override
        public void onSplitTabContentsChanged(
                SplitTabId splitId, List<Tab> prevTabs, List<Tab> newTabs) {
            mEvents.add(new SplitTabContentsChangedEvent(splitId, prevTabs, newTabs));
            if (mOnSplitTabContentsChangedCallback != null) {
                mOnSplitTabContentsChangedCallback.run();
            }
        }

        @Override
        public void onSplitTabVisualsChanged(
                SplitTabId splitId,
                SplitTabVisualData oldVisualData,
                SplitTabVisualData newVisualData) {
            mEvents.add(new SplitTabVisualsChangedEvent(splitId, oldVisualData, newVisualData));
            if (mOnSplitTabVisualsChangedCallback != null) {
                mOnSplitTabVisualsChangedCallback.onResult(newVisualData);
            }
        }
    }

    /** Test observer for {@link TabModel#getCurrentTabSupplier()}. */
    private static final class TestCurrentTabObserver implements Callback<@Nullable Tab> {
        /**
         * Recorded current {@link Tab} values in notification order (may contain {@code null} when
         * no tab is active).
         */
        private final List<@Nullable Tab> mObservedCurrentTabs = new ArrayList<>();

        @Override
        public void onResult(@Nullable Tab currentTab) {
            mObservedCurrentTabs.add(currentTab);
        }

        /**
         * Returns the recorded {@link TabModel#getCurrentTabSupplier()} values in notification
         * order.
         */
        List<@Nullable Tab> getObservedCurrentTabs() {
            return Collections.unmodifiableList(mObservedCurrentTabs);
        }
    }

    /**
     * Verifies Split View state in {@link TabCollectionTabModelImpl} and recorded observer updates.
     */
    private static final class SplitViewVerifier {
        private final TabCollectionTabModelImpl mTabModel;
        private final TestCurrentTabObserver mCurrentTabObserver;
        private final TestForegroundTabObserver mForegroundTabObserver;

        private @Nullable Tab mExpectedActiveTab;
        private List<Tab> mExpectedForegroundTabs = List.of();
        private List<SplitTabData> mExpectedSplitTabDataList = List.of();
        private List<Tab> mExpectedAllTabs = List.of();

        /**
         * @see TestCurrentTabObserver#getObservedCurrentTabs
         */
        private List<@Nullable Tab> mExpectedActiveTabChanges = List.of();

        /**
         * @see TestForegroundTabObserver#getObservedForegroundTabs
         */
        private List<List<Tab>> mExpectedForegroundTabChanges = List.of();

        SplitViewVerifier(
                TabCollectionTabModelImpl tabModel,
                TestCurrentTabObserver currentTabObserver,
                TestForegroundTabObserver foregroundTabObserver) {
            mTabModel = tabModel;
            mCurrentTabObserver = currentTabObserver;
            mForegroundTabObserver = foregroundTabObserver;
        }

        /**
         * Sets the expected state checked by subsequent {@link #verify()} calls.
         *
         * @param activeTab Expected current active {@link Tab}.
         * @param foregroundTabs Expected list from {@link TabModel#getForegroundTabsSupplier()}.
         * @param splitTabDataList Expected {@link SplitTabData} entries in the model.
         * @param allTabs Expected Java and native tab order in the model.
         * @param activeTabChanges Expected cumulative {@link TabModel#getCurrentTabSupplier()}
         *     notifications. See {@link TestCurrentTabObserver#getObservedCurrentTabs}.
         * @param foregroundTabChanges Expected cumulative {@link
         *     TabModel#getForegroundTabsSupplier()} notifications. See {@link
         *     TestForegroundTabObserver#getObservedForegroundTabs}.
         */
        void expect(
                Tab activeTab,
                List<Tab> foregroundTabs,
                List<SplitTabData> splitTabDataList,
                List<Tab> allTabs,
                List<@Nullable Tab> activeTabChanges,
                List<List<Tab>> foregroundTabChanges) {
            mExpectedActiveTab = activeTab;
            mExpectedForegroundTabs = List.copyOf(foregroundTabs);
            mExpectedSplitTabDataList = List.copyOf(splitTabDataList);
            mExpectedAllTabs = List.copyOf(allTabs);
            mExpectedActiveTabChanges =
                    Collections.unmodifiableList(new ArrayList<>(activeTabChanges));

            List<List<Tab>> copiedForegroundTabChanges =
                    new ArrayList<>(foregroundTabChanges.size());
            for (List<Tab> tabs : foregroundTabChanges) {
                copiedForegroundTabChanges.add(List.copyOf(tabs));
            }
            mExpectedForegroundTabChanges = List.copyOf(copiedForegroundTabChanges);
        }

        /**
         * Asserts that live model state and recorded observer notifications match the latest {@link
         * #expect} call. Must be called on the UI thread.
         */
        void verify() {
            // Check active tab.
            assertEquals(mExpectedActiveTab, mTabModel.getCurrentTabSupplier().get());
            assertEquals(mExpectedActiveTabChanges, mCurrentTabObserver.getObservedCurrentTabs());

            // Check foreground tabs.
            assertEquals(mExpectedForegroundTabs, mTabModel.getForegroundTabsSupplier().get());
            assertEquals(
                    mExpectedForegroundTabChanges,
                    mForegroundTabObserver.getObservedForegroundTabs());

            // Check Split View tabs and visual data.
            Set<SplitTabId> expectedSplitIds = new HashSet<>();
            for (SplitTabData expectedSplitTabData : mExpectedSplitTabDataList) {
                expectedSplitIds.add(expectedSplitTabData.splitId);
                assertEquals(
                        expectedSplitTabData,
                        mTabModel.getSplitTabData(expectedSplitTabData.splitId));
            }
            assertEquals(expectedSplitIds, mTabModel.listSplits());

            // Check all tabs in Java and native.
            List<Tab> actualJavaTabs = new ArrayList<>();
            for (Tab tab : mTabModel) {
                actualJavaTabs.add(tab);
            }
            assertEquals(mExpectedAllTabs, actualJavaTabs);
            assertEquals(mExpectedAllTabs, mTabModel.getAllTabsFromNativeForTesting());
        }
    }
}
