// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.gesturenav;

import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNativeNtpUrl;
import static org.chromium.ui.base.LocalizationUtils.setRtlForTesting;

import android.os.Build;
import android.os.SystemClock;
import android.view.MotionEvent;

import androidx.test.filters.SmallTest;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.Restriction;
import org.chromium.base.test.util.TestAnimations;
import org.chromium.chrome.browser.init.AsyncInitializationActivity;
import org.chromium.chrome.browser.layouts.LayoutManager;
import org.chromium.chrome.browser.layouts.LayoutTestUtils;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.layouts.animation.CompositorAnimationHandler;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.BasePageStation;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.RecentTabsPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.ChromeTabUtils;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.common.ContentUrlConstants;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.ui.base.BackGestureEventSwipeEdge;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.PageTransition;

import java.util.concurrent.TimeoutException;

/** Tests {@link NavigationHandler} navigating back/forward using overscroll history navigation. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class NavigationHandlerTest {
    private static final String RENDERED_PAGE = "/chrome/test/data/android/navigate/simple.html";
    private static final String TEST_PAGE = "/chrome/test/data/android/test.html";

    private static final boolean LEFT_EDGE = true;
    private static final boolean RIGHT_EDGE = false;

    private EmbeddedTestServer mTestServer;
    private HistoryNavigationLayout mNavigationLayout;
    private NavigationHandler mNavigationHandler;

    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private GestureNavigationTestUtils mNavUtils;
    private CtaPageStation mPage;

    @Before
    public void setUp() throws InterruptedException {
        TestAnimations.setEnabled(true);
        mTestServer = mActivityTestRule.getTestServer();
        mPage = mActivityTestRule.startOnTestServerUrl(TEST_PAGE);
        CompositorAnimationHandler.setTestingMode(true);
        mNavUtils = new GestureNavigationTestUtils(mActivityTestRule::getActivity);
        mNavigationHandler = mNavUtils.getNavigationHandler();
        mNavigationLayout = mNavUtils.getLayout();
    }

    @After
    public void tearDown() {
        CompositorAnimationHandler.setTestingMode(false);
        setRtlForTesting(false);
    }

    private Tab currentTab() {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> mActivityTestRule.getActivity().getActivityTabProvider().get());
    }

    private void loadNewTabPage() {
        mPage = mPage.openNewTabFast();
    }

    private void assertNavigateOnSwipeFrom(boolean edge, String toUrl) {
        assertNavigateOnSwipeFrom(edge, toUrl, WebPageStation.newBuilder());
    }

    private void assertNavigateOnSwipeFrom(
            boolean edge, String toUrl, BasePageStation.Builder<? extends CtaPageStation> builder) {
        mPage =
                mPage.runTo(() -> mNavUtils.swipeFromEdge(edge))
                        .reach(builder.withExpectedUrlSubstring(toUrl).inSameTab(mPage));
        Assert.assertEquals(
                "Didn't navigate back", toUrl, ChromeTabUtils.getUrlStringOnUiThread(currentTab()));
        Assert.assertEquals(
                "Detected a wrong direction.",
                mNavigationHandler.getInitiatingEdge() == BackGestureEventSwipeEdge.LEFT,
                edge);
    }

    private void navigateBackWithDispatcherTo(
            String toUrl, BasePageStation.Builder<? extends CtaPageStation> builder) {
        mPage =
                mPage.runOnUiThreadTo(
                                mActivityTestRule.getActivity().getOnBackPressedDispatcher()
                                        ::onBackPressed)
                        .reach(builder.withDefaultExpectedUrlSubstring(toUrl).inSameTab(mPage));
    }

    /**
     * Enter or exit the tab switcher with animations and wait for the scene to change.
     *
     * @param inSwitcher Whether to enter or exit the tab switcher.
     */
    private void setTabSwitcherModeAndWait(boolean inSwitcher) {
        LayoutManager layoutManager = mActivityTestRule.getActivity().getLayoutManager();
        @LayoutType int layout = inSwitcher ? LayoutType.HUB : LayoutType.BROWSING;
        LayoutTestUtils.startShowingAndWaitForLayout(layoutManager, layout, false);
    }

    @Test
    @SmallTest
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.Q,
            message = "crbug.com/40808869 crbug.com/40899221")
    public void testShortSwipeDoesNotTriggerNavigation() {
        mActivityTestRule.loadUrl(getOriginalNativeNtpUrl());
        mNavUtils.shortSwipeFromEdge(LEFT_EDGE);
        CriteriaHelper.pollUiThread(
                mNavigationLayout::isLayoutDetached,
                "Navigation Layout should be detached after use");
        Assert.assertEquals(
                "Current page should not change",
                getOriginalNativeNtpUrl(),
                ChromeTabUtils.getUrlStringOnUiThread(currentTab()));
        Assert.assertTrue(
                "The gesture should start from the left side.",
                mNavigationHandler.getInitiatingEdge() == BackGestureEventSwipeEdge.LEFT);
    }

    @Test
    @SmallTest
    @Restriction(DeviceFormFactor.PHONE_OR_TABLET)
    public void testCloseChromeAtHistoryStackHead() {
        loadNewTabPage();
        AsyncInitializationActivity.interceptMoveTaskToBackForTesting();
        mNavUtils.swipeFromLeftEdge();
        CriteriaHelper.pollUiThread(
                AsyncInitializationActivity::wasMoveTaskToBackInterceptedForTesting);
    }

    @Test
    @SmallTest
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.Q,
            message = "crbug.com/40808869 crbug.com/40899221")
    public void testLayoutGetsDetachedAfterUse() {
        mActivityTestRule.loadUrl(getOriginalNativeNtpUrl());
        mActivityTestRule.loadUrl(UrlConstants.RECENT_TABS_URL);
        mNavUtils.swipeFromLeftEdge();
        CriteriaHelper.pollUiThread(
                mNavigationLayout::isLayoutDetached,
                "Navigation Layout should be detached after use");
        Assert.assertNull(mNavigationLayout.getDetachLayoutRunnable());
    }

    @Test
    @SmallTest
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.Q,
            message = "crbug.com/40808869 crbug.com/40899221")
    public void testReleaseGlowWithoutPrecedingPullIgnored() {
        mActivityTestRule.loadUrl(mTestServer.getURL(RENDERED_PAGE));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Right swipe on a rendered page to initiate overscroll glow.
                    mNavigationHandler.onDown();
                    mNavigationHandler.triggerUi(
                            BackGestureEventSwipeEdge.RIGHT,
                            NavigationHandler.TriggerUiCallSource.ON_SCROLL);

                    // Test that a release without preceding pull requests works
                    // without crashes.
                    mNavigationHandler.release(true);
                });

        // Just check we're still on the same URL.
        Assert.assertEquals(
                mTestServer.getURL(RENDERED_PAGE),
                ChromeTabUtils.getUrlStringOnUiThread(currentTab()));
    }

    @Test
    @SmallTest
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.Q,
            message = "crbug.com/40808869 crbug.com/40899221")
    public void testSwipeNavigateOnNativePage() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecordTimes("Navigation.DuringGesture.NavStarted", false, 2)
                        .expectBooleanRecordTimes(
                                "Navigation.DuringGesture.NavStarted.3ButtonMode", false, 2)
                        .expectBooleanRecordTimes(
                                "Navigation.OnGestureStart.NavigationInProgress", false, 2)
                        .expectBooleanRecordTimes(
                                "Navigation.OnGestureStart.NavigationInProgress.3ButtonMode",
                                false,
                                2)
                        .build();
        mPage =
                mPage.loadPageProgrammatically(
                        getOriginalNativeNtpUrl(), RegularNewTabPageStation.newNativeNtpBuilder());
        mPage =
                mPage.loadPageProgrammatically(
                        UrlConstants.RECENT_TABS_URL, RecentTabsPageStation.newBuilder());
        assertNavigateOnSwipeFrom(
                LEFT_EDGE,
                getOriginalNativeNtpUrl(),
                RegularNewTabPageStation.newNativeNtpBuilder());
        assertNavigateOnSwipeFrom(
                RIGHT_EDGE, UrlConstants.RECENT_TABS_URL, RecentTabsPageStation.newBuilder());
        histogramWatcher.assertExpected("Wrong histogram recording");

        histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Navigation.DuringGesture.NavStarted")
                        .expectNoRecords("Navigation.DuringGesture.NavStarted.3ButtonMode")
                        .expectNoRecords("Navigation.OnGestureStart.NavigationInProgress")
                        .expectNoRecords(
                                "Navigation.OnGestureStart.NavigationInProgress.3ButtonMode")
                        .build();
        mPage =
                mPage.loadPageProgrammatically(
                        getOriginalNativeNtpUrl(), RegularNewTabPageStation.newNativeNtpBuilder());
        mPage =
                mPage.loadPageProgrammatically(
                        UrlConstants.RECENT_TABS_URL, RecentTabsPageStation.newBuilder());
        navigateBackWithDispatcherTo(
                getOriginalNativeNtpUrl(), RegularNewTabPageStation.newNativeNtpBuilder());
        // Part 1 left RECENT_TABS_URL on the tab's history stack before Part 2 loaded NTP and
        // RECENT_TABS_URL, so this second back navigation returns to that prior RECENT_TABS_URL
        // entry rather than TEST_PAGE.
        navigateBackWithDispatcherTo(
                UrlConstants.RECENT_TABS_URL, RecentTabsPageStation.newBuilder());
        histogramWatcher.assertExpected("Should not record when back is not triggered by swipe");
    }

    @Test
    @SmallTest
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.Q,
            message = "crbug.com/40808869 crbug.com/40899221")
    public void testSwipeNavigateOnRenderedPage() {
        mPage = mPage.loadWebPageProgrammatically(mTestServer.getURL(RENDERED_PAGE));
        mPage = mPage.loadWebPageProgrammatically(ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);

        assertNavigateOnSwipeFrom(LEFT_EDGE, mTestServer.getURL(RENDERED_PAGE));
        assertNavigateOnSwipeFrom(RIGHT_EDGE, ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);
    }

    @Test
    @SmallTest
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.Q,
            message = "crbug.com/40808869 crbug.com/40899221")
    @DisabledTest(message = "crbug.com/40899221")
    public void testLeftEdgeSwipeClosesTabLaunchedFromLink() {
        Tab oldTab = currentTab();
        TabCreator tabCreator =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mActivityTestRule.getActivity().getTabCreator(false));
        Tab newTab =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return tabCreator.createNewTab(
                                    new LoadUrlParams(
                                            UrlConstants.RECENT_TABS_URL, PageTransition.LINK),
                                    TabLaunchType.FROM_LINK,
                                    oldTab);
                        });
        Assert.assertEquals(newTab, currentTab());
        mNavUtils.swipeFromLeftEdge();

        // Assert that the new tab was closed and the old tab is the current tab again.
        CriteriaHelper.pollUiThread(() -> (oldTab == currentTab()));
        Assert.assertNull(
                "Not supposed to trigger an animation when closing tab",
                mNavigationHandler.getTabOnBackGestureHandlerForTesting());
        Assert.assertEquals(
                "Chrome should remain in foreground",
                ActivityState.RESUMED,
                ApplicationStatus.getStateForActivity(mActivityTestRule.getActivity()));
    }

    @Test
    @SmallTest
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.Q,
            message = "crbug.com/40808869 crbug.com/40899221")
    public void testSwipeAfterDestroy() {
        mActivityTestRule.loadUrl(mTestServer.getURL(RENDERED_PAGE));
        ThreadUtils.runOnUiThreadBlocking(mNavigationHandler::destroy);

        // |triggerUi| can be invoked by SwipeRefreshHandler on the rendered
        // page. Make sure this won't crash after the handler(and also
        // handler action delegate) is destroyed.
        Assert.assertTrue(
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                mNavigationHandler.triggerUi(
                                        BackGestureEventSwipeEdge.LEFT,
                                        NavigationHandler.TriggerUiCallSource.ON_SCROLL)));

        // Just check we're still on the same URL.
        Assert.assertEquals(
                mTestServer.getURL(RENDERED_PAGE),
                ChromeTabUtils.getUrlStringOnUiThread(currentTab()));
    }

    @Test
    @SmallTest
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.Q,
            message = "crbug.com/40808869 crbug.com/40899221")
    @DisabledTest(message = "https://crbug.com/338972492")
    public void testSwipeAfterTabDestroy() {
        mActivityTestRule.loadUrl(mTestServer.getURL(RENDERED_PAGE));
        ThreadUtils.runOnUiThreadBlocking(currentTab()::destroy);

        // |triggerUi| can be invoked by SwipeRefreshHandler on the rendered
        // page. Make sure this won't crash after the current tab is destroyed.
        Assert.assertFalse(
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                mNavigationHandler.triggerUi(
                                        BackGestureEventSwipeEdge.LEFT,
                                        NavigationHandler.TriggerUiCallSource.ON_SCROLL)));
    }

    @Test
    @SmallTest
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.Q,
            message = "crbug.com/40808869 crbug.com/40899221")
    public void testSwipeAfterDestroyActivity_NativePage() {
        mActivityTestRule.loadUrl(getOriginalNativeNtpUrl());
        ThreadUtils.runOnUiThreadBlocking(mActivityTestRule.getActivity()::finish);

        // CompositorViewHolder dispatches motion events and invoke the handler's
        // |handleTouchEvent| on native pages. Make sure this won't crash the app after
        // the handler is destroyed.
        long eventTime = SystemClock.uptimeMillis();
        MotionEvent e =
                MotionEvent.obtain(
                        eventTime,
                        eventTime,
                        MotionEvent.ACTION_DOWN,
                        /* x= */ 10,
                        /* y= */ 100,
                        0);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mActivityTestRule
                                .getActivity()
                                .getCompositorViewHolderForTesting()
                                .dispatchTouchEvent(e));
    }

    @Test
    @SmallTest
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.Q,
            message = "crbug.com/40808869 crbug.com/40899221")
    @Restriction(DeviceFormFactor.PHONE)
    public void testEdgeSwipeIsNoopInTabSwitcher() throws TimeoutException {
        mActivityTestRule.loadUrl(getOriginalNativeNtpUrl());
        mActivityTestRule.loadUrl(UrlConstants.RECENT_TABS_URL);
        setTabSwitcherModeAndWait(true);
        mNavUtils.swipeFromLeftEdge();
        Assert.assertTrue(
                "Chrome should stay in tab switcher",
                mActivityTestRule.getActivity().isInOverviewMode());
        setTabSwitcherModeAndWait(false);
        Assert.assertEquals(
                "Current page should not change. ",
                UrlConstants.RECENT_TABS_URL,
                ChromeTabUtils.getUrlStringOnUiThread(currentTab()));
    }

    @Test
    @SmallTest
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.Q,
            message = "crbug.com/40808869 crbug.com/40899221")
    @Restriction(DeviceFormFactor.PHONE)
    public void testSwipeAndHoldOnNtp_EnterTabSwitcher() throws TimeoutException {
        // Clicking tab switcher button while swiping and holding the gesture navigation
        // bubble should reset the state and dismiss the UI.
        mActivityTestRule.loadUrl(getOriginalNativeNtpUrl());
        mNavUtils.swipeFromEdgeAndHold(/* leftEdge= */ true);
        setTabSwitcherModeAndWait(true);
        Assert.assertFalse(
                "Navigation UI should be reset.",
                ThreadUtils.runOnUiThreadBlocking(mNavigationHandler::isActive));
    }

    @Test
    @SmallTest
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.Q,
            message = "crbug.com/40808869 crbug.com/40899221")
    public void testRtlUiMirrorsDirectionsWithFlagEnabled() {
        mPage = mPage.loadWebPageProgrammatically(mTestServer.getURL(RENDERED_PAGE));
        mPage = mPage.loadWebPageProgrammatically(ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);

        setRtlForTesting(true);
        assertNavigateOnSwipeFrom(RIGHT_EDGE, mTestServer.getURL(RENDERED_PAGE));
        assertNavigateOnSwipeFrom(LEFT_EDGE, ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);
    }
}
