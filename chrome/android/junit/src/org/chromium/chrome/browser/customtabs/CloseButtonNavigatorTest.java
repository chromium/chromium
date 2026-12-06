// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.ParameterizedRobolectricTestRunner;
import org.robolectric.ParameterizedRobolectricTestRunner.Parameter;
import org.robolectric.ParameterizedRobolectricTestRunner.Parameters;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRule;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.WebappExtras;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityNavigationController.FinishReason;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityTabController;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityTabProvider;
import org.chromium.chrome.browser.customtabs.features.minimizedcustomtab.CustomTabMinimizationManager;
import org.chromium.chrome.browser.customtabs.features.minimizedcustomtab.CustomTabMinimizationManagerHolder;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.content_public.browser.NavigationController;
import org.chromium.content_public.browser.NavigationEntry;
import org.chromium.content_public.browser.NavigationHistory;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayDeque;
import java.util.Arrays;
import java.util.Collection;
import java.util.Deque;

/** Tests for {@link CloseButtonNavigator}. */
@RunWith(ParameterizedRobolectricTestRunner.class)
public class CloseButtonNavigatorTest {
    @Parameters
    public static Collection<Object[]> data() {
        return Arrays.asList(new Object[][] {{true}, {false}});
    }

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule(order = -2)
    public BaseRobolectricTestRule mBaseRule = new BaseRobolectricTestRule();

    @Parameter(0)
    public boolean mIsWebapp;

    @Mock public CustomTabActivityTabController mTabController;
    @Mock public CustomTabActivityTabProvider mTabProvider;
    @Mock public WebappExtras mWebappExtras;
    @Mock public BrowserServicesIntentDataProvider mIntentDataProvider;
    @Mock public CustomTabMinimizationManagerHolder mMinimizationManagerHolder;

    private final Deque<Tab> mTabs = new ArrayDeque<>();
    private CloseButtonNavigator mCloseButtonNavigator;
    private Callback<@FinishReason Integer> mFinishCallback;

    @Before
    @SuppressWarnings("DirectInvocationOnMock")
    public void setUp() {

        if (!mIsWebapp) {
            mWebappExtras = null;
        }
        doReturn(mWebappExtras).when(mIntentDataProvider).getWebappExtras();
        doReturn(mIsWebapp ? ActivityType.WEBAPP : ActivityType.CUSTOM_TAB)
                .when(mIntentDataProvider)
                .getActivityType();
        mFinishCallback =
                reason -> {
                    // FinishCallback is invoked only if there is a single tab left to close.
                    assertTrue(mTabController.onlyOneTabRemaining());
                    mTabs.removeFirst();
                };
        mCloseButtonNavigator =
                new CloseButtonNavigator(
                        mTabController,
                        mTabProvider,
                        mIntentDataProvider,
                        mMinimizationManagerHolder);

        // Set up our mTabs to act as the mock tab model:
        // - mTabController.closeTab removes the top tab.
        // - mTabController.onlyOneTabRemaining tells when the last tab is being removed.
        // - mTabProvider.getTab returns the top tab.
        Mockito.doAnswer(
                        (invocation) -> {
                            mTabs.removeFirst();
                            return null; // Annoyingly we have to return something.
                        })
                .when(mTabController)
                .closeTab();
        when(mTabController.onlyOneTabRemaining()).thenAnswer(invocation -> mTabs.size() == 1);
        when(mTabProvider.getTab())
                .thenAnswer(
                        invocation -> {
                            return mTabs.peekFirst();
                        });
    }

    private Tab createTabWithNavigationHistory(GURL... urls) {
        NavigationHistory history = new NavigationHistory();

        for (GURL url : urls) {
            history.addEntry(
                    new NavigationEntry(
                            0,
                            url,
                            GURL.emptyGURL(),
                            GURL.emptyGURL(),
                            "",
                            null,
                            0,
                            0,
                            /* isInitialEntry= */ false));
        }

        // Point to the most recent entry in history.
        history.setCurrentEntryIndex(history.getEntryCount() - 1);

        Tab tab = mock(Tab.class);
        WebContents webContents = mock(WebContents.class);
        NavigationController navigationController = mock(NavigationController.class);

        when(tab.getUrl())
                .thenAnswer(
                        invocation ->
                                history.getEntryAtIndex(history.getCurrentEntryIndex()).getUrl());
        when(tab.getWebContents()).thenReturn(webContents);
        when(webContents.getNavigationController()).thenReturn(navigationController);
        when(navigationController.getNavigationHistory()).thenReturn(history);
        setParentTabId(tab, Tab.INVALID_TAB_ID);

        return tab;
    }

    private void setParentTabId(Tab childTab, int parentTabId) {
        doReturn(parentTabId).when(childTab).getParentId();
    }

    private NavigationController currentTabsNavigationController() {
        // The navigation controller will be a mock object created in the above method.
        return mTabs.peekFirst().getWebContents().getNavigationController();
    }

    /** Example criteria. */
    private static boolean isRed(String url) {
        return url.contains("red");
    }

    @Test
    public void noCriteria_singleTab() {
        mTabs.addFirst(
                createTabWithNavigationHistory(JUnitTestGURLs.BLUE_1, JUnitTestGURLs.BLUE_2));

        mCloseButtonNavigator.navigateOnClose(mFinishCallback);

        assertTrue(mTabs.isEmpty());
    }

    @Test
    public void noCriteria_multipleTabs() {
        mTabs.addFirst(createTabWithNavigationHistory(JUnitTestGURLs.BLUE_1));
        mTabs.addFirst(createTabWithNavigationHistory(JUnitTestGURLs.BLUE_2));
        setParentTabId(mTabs.peekFirst(), mTabs.peekLast().getId());

        mCloseButtonNavigator.navigateOnClose(mFinishCallback);

        if (mIsWebapp) {
            assertEquals(1, mTabs.size());
            verify(currentTabsNavigationController(), never()).goToNavigationIndex(anyInt());
        } else {
            assertTrue(mTabs.isEmpty());
        }
    }

    @Test
    public void noMatchingUrl_singleTab() {
        mCloseButtonNavigator.setLandingPageCriteria(CloseButtonNavigatorTest::isRed);
        mTabs.addFirst(
                createTabWithNavigationHistory(JUnitTestGURLs.BLUE_1, JUnitTestGURLs.BLUE_2));

        mCloseButtonNavigator.navigateOnClose(mFinishCallback);

        assertTrue(mTabs.isEmpty());
    }

    @Test
    public void noMatchingUrl_multipleTabs() {
        mCloseButtonNavigator.setLandingPageCriteria(CloseButtonNavigatorTest::isRed);
        mTabs.addFirst(createTabWithNavigationHistory(JUnitTestGURLs.BLUE_1));
        mTabs.addFirst(createTabWithNavigationHistory(JUnitTestGURLs.BLUE_2));
        setParentTabId(mTabs.peekFirst(), mTabs.peekLast().getId());

        mCloseButtonNavigator.navigateOnClose(mFinishCallback);

        if (mIsWebapp) {
            assertEquals(1, mTabs.size());
            verify(currentTabsNavigationController(), never()).goToNavigationIndex(anyInt());
        } else {
            assertTrue(mTabs.isEmpty());
        }
    }

    @Test
    public void matchingUrl_singleTab() {
        mCloseButtonNavigator.setLandingPageCriteria(CloseButtonNavigatorTest::isRed);
        mTabs.addFirst(
                createTabWithNavigationHistory(
                        JUnitTestGURLs.RED_1,
                        JUnitTestGURLs.RED_2,
                        JUnitTestGURLs.BLUE_1,
                        JUnitTestGURLs.BLUE_2));

        mCloseButtonNavigator.navigateOnClose(mFinishCallback);

        assertFalse(mTabs.isEmpty());
        verify(currentTabsNavigationController()).goToNavigationIndex(eq(1));
        // Ensure it was only called with that value.
        verify(currentTabsNavigationController()).goToNavigationIndex(anyInt());
    }

    @Test
    public void matchingUrl_startOfNextTab() {
        mCloseButtonNavigator.setLandingPageCriteria(CloseButtonNavigatorTest::isRed);
        mTabs.addFirst(createTabWithNavigationHistory(JUnitTestGURLs.RED_1, JUnitTestGURLs.RED_2));
        mTabs.addFirst(
                createTabWithNavigationHistory(JUnitTestGURLs.BLUE_1, JUnitTestGURLs.BLUE_2));
        setParentTabId(mTabs.peekFirst(), mTabs.peekLast().getId());

        mCloseButtonNavigator.navigateOnClose(mFinishCallback);

        assertEquals(1, mTabs.size());
        verify(currentTabsNavigationController(), never()).goToNavigationIndex(anyInt());
    }

    @Test
    public void matchingUrl_middleOfNextTab() {
        mCloseButtonNavigator.setLandingPageCriteria(CloseButtonNavigatorTest::isRed);
        mTabs.addFirst(createTabWithNavigationHistory(JUnitTestGURLs.RED_1, JUnitTestGURLs.BLUE_1));
        mTabs.addFirst(
                createTabWithNavigationHistory(JUnitTestGURLs.BLUE_2, JUnitTestGURLs.BLUE_3));
        setParentTabId(mTabs.peekFirst(), mTabs.peekLast().getId());

        mCloseButtonNavigator.navigateOnClose(mFinishCallback);

        assertEquals(1, mTabs.size());
        if (mIsWebapp) {
            verify(currentTabsNavigationController(), never()).goToNavigationIndex(anyInt());
        } else {
            verify(currentTabsNavigationController()).goToNavigationIndex(eq(0));
            verify(currentTabsNavigationController()).goToNavigationIndex(anyInt());
        }
    }

    @Test
    public void middleOfHistory() {
        mCloseButtonNavigator.setLandingPageCriteria(CloseButtonNavigatorTest::isRed);
        mTabs.addFirst(
                createTabWithNavigationHistory(
                        JUnitTestGURLs.RED_1,
                        JUnitTestGURLs.RED_2,
                        JUnitTestGURLs.BLUE_1,
                        JUnitTestGURLs.BLUE_2,
                        JUnitTestGURLs.RED_3));

        mTabs.peekFirst()
                .getWebContents()
                .getNavigationController()
                .getNavigationHistory()
                .setCurrentEntryIndex(3);

        mCloseButtonNavigator.navigateOnClose(mFinishCallback);

        assertEquals(1, mTabs.size());
        verify(currentTabsNavigationController()).goToNavigationIndex(eq(1));
        verify(currentTabsNavigationController()).goToNavigationIndex(anyInt());
    }

    @Test
    public void navigateFromLandingPage() {
        mCloseButtonNavigator.setLandingPageCriteria(CloseButtonNavigatorTest::isRed);
        mTabs.addFirst(
                createTabWithNavigationHistory(
                        JUnitTestGURLs.RED_1,
                        JUnitTestGURLs.RED_2,
                        JUnitTestGURLs.BLUE_1,
                        JUnitTestGURLs.BLUE_2,
                        JUnitTestGURLs.RED_3));

        mCloseButtonNavigator.navigateOnClose(mFinishCallback);

        assertEquals(1, mTabs.size());
        verify(currentTabsNavigationController()).goToNavigationIndex(eq(1));
        verify(currentTabsNavigationController()).goToNavigationIndex(anyInt());
    }

    @Test
    @SuppressWarnings("unchecked")
    public void tabbedCct_multipleTabs_finishesWithoutClosingTabs() {
        if (mIsWebapp) return;

        doReturn(true).when(mIntentDataProvider).isTabbedCctEnabled();
        CloseButtonNavigator navigator =
                new CloseButtonNavigator(
                        mTabController,
                        mTabProvider,
                        mIntentDataProvider,
                        mMinimizationManagerHolder);
        mTabs.addFirst(createTabWithNavigationHistory(JUnitTestGURLs.BLUE_1));
        mTabs.addFirst(createTabWithNavigationHistory(JUnitTestGURLs.BLUE_2));
        setParentTabId(mTabs.peekFirst(), mTabs.peekLast().getId());

        Callback<@FinishReason Integer> finishCallback = mock(Callback.class);
        navigator.navigateOnClose(finishCallback);

        verify(finishCallback).onResult(FinishReason.USER_NAVIGATION);
        verify(mTabController, never()).closeTab();
        assertEquals(2, mTabs.size());
    }

    @Test
    @SuppressWarnings("unchecked")
    public void tabbedCct_minimized_finishesWithoutClosingTabs() {
        if (mIsWebapp) return;

        CustomTabMinimizationManager minimizationManager = mock(CustomTabMinimizationManager.class);
        doReturn(true).when(minimizationManager).isMinimized();
        doReturn(minimizationManager).when(mMinimizationManagerHolder).getMinimizationManager();
        doReturn(true).when(mIntentDataProvider).isTabbedCctEnabled();
        CloseButtonNavigator navigator =
                new CloseButtonNavigator(
                        mTabController,
                        mTabProvider,
                        mIntentDataProvider,
                        mMinimizationManagerHolder);
        mTabs.addFirst(createTabWithNavigationHistory(JUnitTestGURLs.BLUE_1));
        mTabs.addFirst(createTabWithNavigationHistory(JUnitTestGURLs.BLUE_2));
        setParentTabId(mTabs.peekFirst(), mTabs.peekLast().getId());

        Callback<@FinishReason Integer> finishCallback = mock(Callback.class);
        navigator.navigateOnClose(finishCallback);

        verify(finishCallback).onResult(FinishReason.USER_NAVIGATION);
        verify(mTabController, never()).closeTab();
        assertEquals(2, mTabs.size());
    }
}
