// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static com.google.common.truth.Truth.assertThat;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.ArgumentMatchers.notNull;
import static org.mockito.Mockito.timeout;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;

import static org.chromium.chrome.test.util.ChromeTabUtils.getTabCountOnUiThread;

import androidx.test.filters.MediumTest;
import androidx.test.filters.SmallTest;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Callback;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabStateExtractor;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.content_public.browser.LoadUrlParams;

import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.TimeoutException;

/** Tests for IncognitoTabModel. */
@RunWith(ChromeJUnit4ClassRunner.class)
// TODO(crbug.com/439491767): Fix broken tests caused by desktop-like incognito window.
@DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
public class IncognitoTabModelTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Mock Callback<Tab> mTabSupplierObserver;
    @Mock Callback<Integer> mTabCountSupplierObserver;

    private TabModel mRegularTabModel;
    private TabModel mIncognitoTabModel;
    private WebPageStation mPage;

    @Before
    public void setUp() throws InterruptedException {
        mPage = mActivityTestRule.startOnBlankPage();
        mRegularTabModel = mPage.getTabModelSelector().getModel(false);
        mIncognitoTabModel = mPage.getTabModelSelector().getModel(true);
    }

    private class CloseAllDuringAddTabTabModelObserver implements TabModelObserver {
        @Override
        public void willAddTab(Tab tab, @TabLaunchType int type) {
            mIncognitoTabModel
                    .getTabRemover()
                    .closeTabs(TabClosureParams.closeAllTabs().build(), /* allowDialog= */ false);
        }
    }

    private void createTabOnUiThread() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivityTestRule
                            .getActivity()
                            .getTabCreator(true)
                            .createNewTab(
                                    new LoadUrlParams("about:blank"),
                                    TabLaunchType.FROM_CHROME_UI,
                                    null);
                });
    }

    private void removeTabOnUiThread() {
        Tab tab = mActivityTestRule.getActivityTab();
        assertTrue(tab.isIncognito());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mIncognitoTabModel.getTabRemover().removeTab(tab, /* allowDialog= */ false);
                    tab.destroy();
                });
    }

    /**
     * Verify that a close all operation that occurs while a tab is being added does not crash the
     * browser and results in 1 valid tab. This test simulates the case where the user selects
     * "Close all incognito tabs" then quickly clicks the "+" button to add a new incognito tab. See
     * crbug.com/41180542.
     */
    @Test
    @SmallTest
    @Feature({"OffTheRecord"})
    public void testCloseAllDuringAddTabDoesNotCrash() {
        createTabOnUiThread();
        assertEquals(1, getTabCountOnUiThread(mIncognitoTabModel));
        ThreadUtils.runOnUiThreadBlocking(
                () -> mIncognitoTabModel.addObserver(new CloseAllDuringAddTabTabModelObserver()));

        createTabOnUiThread();
        assertEquals(1, getTabCountOnUiThread(mIncognitoTabModel));
    }

    @Test
    @MediumTest
    @Feature({"OffTheRecord"})
    public void testRecreateInIncognito() {
        createTabOnUiThread();
        // Need to wait for contentsState to be initialized for the tab to restore correctly.
        CriteriaHelper.pollUiThread(
                () -> {
                    return TabStateExtractor.from(mActivityTestRule.getActivity().getActivityTab())
                                    .contentsState
                            != null;
                });
        ChromeTabbedActivity newActivity =
                ApplicationTestUtils.recreateActivity(mActivityTestRule.getActivity());
        CriteriaHelper.pollUiThread(() -> newActivity.getTabModelSelector().isIncognitoSelected());
    }

    @Test
    @SmallTest
    public void testRemoveLastTab() throws TimeoutException {
        CallbackHelper didAddTabCallbackHelper = new CallbackHelper();
        CallbackHelper tabRemovedCallbackHelper = new CallbackHelper();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mIncognitoTabModel.addObserver(
                            new TabModelObserver() {
                                @Override
                                public void tabRemoved(Tab tab) {
                                    tabRemovedCallbackHelper.notifyCalled();
                                }

                                @Override
                                public void didAddTab(
                                        Tab tab,
                                        @TabLaunchType int type,
                                        @TabCreationState int creationState,
                                        boolean markedForSelection) {
                                    didAddTabCallbackHelper.notifyCalled();
                                }
                            });
                });

        createTabOnUiThread();
        // Need to wait for contentsState to be initialized for the tab to restore correctly.
        CriteriaHelper.pollUiThread(
                () -> {
                    return TabStateExtractor.from(mActivityTestRule.getActivity().getActivityTab())
                                    .contentsState
                            != null;
                });
        didAddTabCallbackHelper.waitForCallback(
                "TabModelObserver#didAddTab should have been called", 0);

        removeTabOnUiThread();
        tabRemovedCallbackHelper.waitForCallback(
                "TabModelObserver#tabRemoved should have been called", 0);
    }

    @Test
    @SmallTest
    public void testHideLastRegularTab_OnModelChange() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertThat(mRegularTabModel)
                            .isSameInstanceAs(mActivityTestRule.getActivity().getCurrentTabModel());
                    // In setup we create a blank tab.
                    assertThat(mRegularTabModel.getCount()).isEqualTo(1);
                    assertThat(mIncognitoTabModel.getCount()).isEqualTo(0);

                    Tab tab = mRegularTabModel.getTabAt(0);
                    assertFalse(tab.isHidden());
                    TabModelSelector selector =
                            mActivityTestRule.getActivity().getTabModelSelectorSupplier().get();
                    selector.selectModel(true);
                    assertTrue(tab.isHidden());

                    // Selecting the empty incognito model is not reachable through the UI and
                    // breaks closing the window during teardown, so select the regular one again.
                    selector.selectModel(false);
                });
    }

    @Test
    @SmallTest
    public void testCurrentTabSupplierAddedBefore() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mIncognitoTabModel
                            .getCurrentTabSupplier()
                            .addSyncObserverAndPostIfNonNull(mTabSupplierObserver);
                });
        verifyNoInteractions(mTabSupplierObserver);

        createTabOnUiThread();
        verify(mTabSupplierObserver).onResult(notNull());

        removeTabOnUiThread();
        verify(mTabSupplierObserver).onResult(isNull());
    }

    @Test
    @SmallTest
    public void testCurrentTabSupplierAddedAfter() {
        createTabOnUiThread();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mIncognitoTabModel
                            .getCurrentTabSupplier()
                            .addSyncObserverAndPostIfNonNull(mTabSupplierObserver);
                });
        verify(mTabSupplierObserver, timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL).times(1))
                .onResult(notNull());

        removeTabOnUiThread();
        verify(mTabSupplierObserver).onResult(isNull());
    }

    @Test
    @SmallTest
    public void testTabCountSupplierAddedBefore() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mIncognitoTabModel
                            .getTabCountSupplier()
                            .addSyncObserverAndPostIfNonNull(mTabCountSupplierObserver);
                });
        verify(mTabCountSupplierObserver, timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL).times(1))
                .onResult(0);

        createTabOnUiThread();
        verify(mTabCountSupplierObserver).onResult(1);

        removeTabOnUiThread();
        verify(mTabCountSupplierObserver, times(2)).onResult(0);
    }

    @Test
    @SmallTest
    public void testTabCountSupplierAddedAfter() {
        createTabOnUiThread();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mIncognitoTabModel
                            .getTabCountSupplier()
                            .addSyncObserverAndPostIfNonNull(mTabCountSupplierObserver);
                });
        verify(mTabCountSupplierObserver, timeout(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL).times(1))
                .onResult(1);

        removeTabOnUiThread();
        verify(mTabCountSupplierObserver).onResult(0);
    }

    /**
     * Verifies {@link IncognitoTabModel#getForegroundTabsSupplier()} when its observer is added
     * before any incognito tab is created (while backed by {@link EmptyTabModel}), across delegate
     * creation, destruction, and recreation.
     */
    @Test
    @SmallTest
    public void testForegroundTabsSupplierAddedBefore() {
        // Arrange:
        var observer = new TestForegroundTabObserver(mIncognitoTabModel);
        ThreadUtils.runOnUiThreadBlocking(
                () -> mIncognitoTabModel.getForegroundTabsSupplier().addSyncObserver(observer));
        assertTrue(mIncognitoTabModel.getForegroundTabsSupplier().get().isEmpty());
        assertTrue(observer.getObservedForegroundTabs().isEmpty());

        // Act & Assert: create first incognito tab (creates delegate model).
        createTabOnUiThread();
        Tab tab1 = mActivityTestRule.getActivityTab();
        assertEquals(List.of(tab1), mIncognitoTabModel.getForegroundTabsSupplier().get());
        assertEquals(List.of(List.of(tab1)), observer.getObservedForegroundTabs());
        assertEquals(List.of(tab1), observer.getObservedCurrentTabs());

        // Act & Assert: remove last incognito tab (destroys delegate model).
        removeTabOnUiThread();
        assertTrue(mIncognitoTabModel.getForegroundTabsSupplier().get().isEmpty());
        assertEquals(
                List.of(List.of(tab1), Collections.emptyList()),
                observer.getObservedForegroundTabs());
        assertEquals(Arrays.asList(tab1, null), observer.getObservedCurrentTabs());

        // Act & Assert: create second incognito tab (recreates delegate model).
        createTabOnUiThread();
        Tab tab2 = mActivityTestRule.getActivityTab();
        assertEquals(List.of(tab2), mIncognitoTabModel.getForegroundTabsSupplier().get());
        assertEquals(
                List.of(List.of(tab1), Collections.emptyList(), List.of(tab2)),
                observer.getObservedForegroundTabs());
        assertEquals(Arrays.asList(tab1, null, tab2), observer.getObservedCurrentTabs());

        // Cleanup:
        ThreadUtils.runOnUiThreadBlocking(
                () -> mIncognitoTabModel.getForegroundTabsSupplier().removeObserver(observer));
    }

    /**
     * Verifies {@link IncognitoTabModel#getForegroundTabsSupplier()} when its observer is added
     * after an incognito tab has already been created, including when the last incognito tab is
     * removed.
     */
    @Test
    @SmallTest
    public void testForegroundTabsSupplierAddedAfter() {
        // Arrange:
        createTabOnUiThread();
        Tab tab1 = mActivityTestRule.getActivityTab();
        var observer = new TestForegroundTabObserver(mIncognitoTabModel);
        ThreadUtils.runOnUiThreadBlocking(
                () -> mIncognitoTabModel.getForegroundTabsSupplier().addSyncObserver(observer));
        assertEquals(List.of(tab1), mIncognitoTabModel.getForegroundTabsSupplier().get());
        assertTrue(observer.getObservedForegroundTabs().isEmpty());

        // Act & Assert: removing last incognito tab emits empty list.
        removeTabOnUiThread();
        assertTrue(mIncognitoTabModel.getForegroundTabsSupplier().get().isEmpty());
        assertEquals(List.of(Collections.emptyList()), observer.getObservedForegroundTabs());
        assertEquals(Collections.singletonList((Tab) null), observer.getObservedCurrentTabs());

        // Cleanup:
        ThreadUtils.runOnUiThreadBlocking(
                () -> mIncognitoTabModel.getForegroundTabsSupplier().removeObserver(observer));
    }
}
