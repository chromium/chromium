// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browser_controls;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import static org.chromium.chrome.browser.fullscreen.FullscreenManagerTestUtils.dragVerticallyInVisibleViewport;
import static org.chromium.chrome.browser.fullscreen.FullscreenManagerTestUtils.waitForPageToBeScrollable;
import static org.chromium.content_public.browser.test.util.JavaScriptUtils.executeJavaScriptAndWaitForResult;
import static org.chromium.content_public.browser.test.util.JavaScriptUtils.executeJavaScriptWithUserGestureAndWaitForResult;

import static java.lang.Boolean.parseBoolean;

import android.util.Pair;
import android.view.View;
import android.view.ViewGroup;

import androidx.test.filters.LargeTest;
import androidx.test.filters.MediumTest;

import org.json.JSONObject;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.Callback;
import org.chromium.base.ThreadUtils;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.Element;
import org.chromium.base.test.transit.Facility;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.transit.TripBuilder;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.Restriction;
import org.chromium.base.test.util.ScalableTimeout;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.blink_public.common.BlinkFeatures;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.ViewportTestUtils;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.page_load_metrics.PageLoadMetrics;
import org.chromium.chrome.browser.preloading.PreloadingFeatureMap;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabBrowserControlsConstraintsHelper;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabStateBrowserControlsVisibilityDelegate;
import org.chromium.chrome.browser.toolbar.ToolbarPositionController.ToolbarPositionAndSource;
import org.chromium.chrome.browser.toolbar.settings.AddressBarPreference;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.browser_controls.BrowserControlsFacility;
import org.chromium.chrome.test.transit.browser_controls.BrowserControlsOffsetCondition;
import org.chromium.chrome.test.transit.browser_controls.BrowserControlsPositionCondition;
import org.chromium.chrome.test.transit.browser_controls.BrowserControlsStateCondition;
import org.chromium.chrome.test.transit.page.BasePageStation;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.PageLoadCallbackCondition;
import org.chromium.chrome.test.transit.page.WebContentsPresentCondition;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.testhtmls.TopBottomLinksPageStation;
import org.chromium.chrome.test.transit.testhtmls.TopBottomLinksPageStation.TopFacility;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.transit.FrameInfoUpdatedCondition;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.net.test.util.TestWebServer;
import org.chromium.third_party.android.swiperefresh.SwipeRefreshLayout;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.DeviceRestriction;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicBoolean;

/** Browser test for {@link TopControlsStacker}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@CommandLineFlags.Add(ChromeSwitches.DISABLE_MINIMUM_SHOW_DURATION)
@Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
public class BrowserControlsPTTest {

    // Long fallback delay so fast-path tests do not race slow-load reveal on loaded bots.
    private static final String ENABLE_HIDE_ON_SAME_ORIGIN_NAV_LONG_FALLBACK =
            ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION + ":fallback_show_after_ms/60000";
    private static final String ENABLE_HIDE_ON_SAME_ORIGIN_NAV_SHORT_FALLBACK =
            ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION + ":fallback_show_after_ms/500";
    private static final String SCROLLABLE_PAGE_PATH =
            "/chrome/test/data/android/green_scroll.html";
    private static final String SHORT_PAGE_PATH = "/chrome/test/data/android/short_page.html";
    private static final String OVERFLOW_HIDDEN_PAGE_PATH =
            "/chrome/test/data/android/overflow_hidden.html";
    private static final List<Pair<String, String>> HTML_CONTENT_TYPE_HEADERS =
            List.of(Pair.create("Content-Type", "text/html; charset=utf-8"));

    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    private TopBottomLinksPageStation mPage;
    private ChromeTabbedActivity mActivity;
    private ViewportTestUtils mViewportTestUtils;

    /**
     * Destination page station for navigations that keep top browser controls scrolled off. Extends
     * {@link BasePageStation} rather than {@link WebPageStation} because {@link WebPageStation}
     * requires top controls to be shown on arrival.
     */
    private static class ScrolledOffWebPageStation extends BasePageStation<ChromeTabbedActivity> {
        public final Element<WebContents> webContentsElement;

        protected ScrolledOffWebPageStation(Config config) {
            super(ChromeTabbedActivity.class, config);
            webContentsElement =
                    declareEnterConditionAsElement(
                            new WebContentsPresentCondition(loadedTabElement));
            declareEnterCondition(new FrameInfoUpdatedCondition(webContentsElement));
            declareEnterCondition(
                    SimpleConditions.uiThreadCondition(
                            "Tab browser controls constraints are BOTH",
                            loadedTabElement,
                            tab ->
                                    Condition.whetherEquals(
                                            BrowserControlsState.BOTH,
                                            TabBrowserControlsConstraintsHelper.getConstraints(tab),
                                            BrowserControlsStateCondition::constraintsToString)));
            declareEnterCondition(BrowserControlsOffsetCondition.scrolledOff(getActivityElement()));
        }

        public static Builder<ScrolledOffWebPageStation> newBuilder() {
            return new Builder<>(ScrolledOffWebPageStation::new);
        }

        public TripBuilder dragDownFromPageTopTo() {
            return runTo(
                    () ->
                            dragVerticallyInVisibleViewport(
                                    mActivityElement.value(), /* dragDown= */ true));
        }
    }

    /**
     * Records top-controls offset transitions while attached to verify that controls either stay
     * fully hidden across a same-origin navigation or snap shown without intermediate slide-in
     * animation frames on a cross-origin redirect commit.
     */
    private static class ControlsOffsetRecorder
            implements BrowserControlsStateProvider.Observer, AutoCloseable {
        private final BrowserControlsStateProvider mProvider;
        private final List<Integer> mObservedTopOffsets = new ArrayList<>();
        // Written on UI thread in onControlsOffsetChanged; read on instrumentation thread.
        volatile boolean mSawNonHiddenOffset;
        volatile boolean mSawIntermediateOffset;

        ControlsOffsetRecorder(ChromeTabbedActivity activity) {
            mProvider = activity.getBrowserControlsManager();
            ThreadUtils.runOnUiThreadBlocking(() -> mProvider.addObserver(this));
        }

        @Override
        public void onControlsOffsetChanged(
                int topOffset,
                int topControlsMinHeightOffset,
                boolean topControlsMinHeightChanged,
                int bottomOffset,
                int bottomControlsMinHeightOffset,
                boolean bottomControlsMinHeightChanged,
                boolean requestNewFrame,
                boolean isVisibilityForced) {
            if (mProvider.getTopControlsHeight() <= 0) return;
            synchronized (mObservedTopOffsets) {
                mObservedTopOffsets.add(topOffset);
            }
            if (!BrowserControlsUtils.isToolbarScrolledOffScreen(mProvider)) {
                mSawNonHiddenOffset = true;
                // Excludes 0 (the fully-shown snap target) to detect only mid-animation frames.
                if (topOffset < 0) mSawIntermediateOffset = true;
            }
        }

        String describeOffsets() {
            synchronized (mObservedTopOffsets) {
                return "observedTopOffsets=" + mObservedTopOffsets;
            }
        }

        @Override
        public void close() {
            ThreadUtils.runOnUiThreadBlocking(() -> mProvider.removeObserver(this));
        }
    }

    /** A loaded page with top controls scrolled off and a link ready to navigate from. */
    private record HiddenControlsPage<T extends WebPageStation>(
            T page,
            String startUrl,
            String linkId,
            BrowserControlsFacility<T> scrolledOffFacility) {
        /**
         * Avoids touch because edge-to-edge can place links behind the system gesture navigation
         * bar once browser controls scroll off, and runs with a user gesture so {@code goBack()}
         * does not skip the origin page.
         */
        TripBuilder clickLinkViaDomTo() {
            return page.runTo(
                    () -> {
                        try {
                            executeJavaScriptWithUserGestureAndWaitForResult(
                                    page.webContentsElement.value(),
                                    "document.getElementById('" + linkId + "').click()");
                        } catch (TimeoutException e) {
                            throw new RuntimeException(e);
                        }
                    });
        }
    }

    private record RevealedControlsPage(
            WebPageStation page, BrowserControlsFacility<WebPageStation> shownFacility) {}

    /**
     * Records primary main-frame navigation metadata and browser-controls constraints for a single
     * activation navigation. Must be attached after the tab initializes so its {@link TabObserver}
     * callbacks run after {@link TabStateBrowserControlsVisibilityDelegate} updates constraints for
     * the same navigation event.
     */
    private static class ActivationNavigationRecorder implements TabObserver, AutoCloseable {
        private final Tab mTab;
        private final MonotonicObservableSupplier<@BrowserControlsState Integer> mConstraints;
        private final Callback<@BrowserControlsState Integer> mConstraintsCallback;
        // Written on UI thread in TabObserver / sync supplier callbacks; read on instrumentation
        // thread after Transit waits synchronize completion.
        volatile Integer mConstraintsAtAttach;
        volatile Integer mConstraintsAtStart;
        volatile Integer mConstraintsAtFinish;
        volatile boolean mFinishedIsPageActivation;
        volatile boolean mFinishedIsBack;
        volatile boolean mFinishedIsForward;
        volatile boolean mSawShownConstraint;

        ActivationNavigationRecorder(Tab tab) {
            mTab = tab;
            mConstraintsCallback =
                    state -> {
                        if (state != null && state == BrowserControlsState.SHOWN) {
                            mSawShownConstraint = true;
                        }
                    };
            mConstraints =
                    ThreadUtils.runOnUiThreadBlocking(
                            () -> {
                                MonotonicObservableSupplier<@BrowserControlsState Integer>
                                        supplier =
                                                TabBrowserControlsConstraintsHelper
                                                        .getObservableConstraints(tab);
                                assertNotNull(supplier);
                                mConstraintsAtAttach =
                                        supplier.addSyncObserver(mConstraintsCallback);
                                tab.addObserver(this);
                                return supplier;
                            });
        }

        @Override
        public void onDidStartNavigationInPrimaryMainFrame(Tab tab, NavigationHandle navigation) {
            if (navigation.isSameDocument() || mConstraintsAtStart != null) return;
            mConstraintsAtStart = TabBrowserControlsConstraintsHelper.getConstraints(tab);
        }

        @Override
        public void onDidFinishNavigationInPrimaryMainFrame(Tab tab, NavigationHandle navigation) {
            if (navigation.isSameDocument()
                    || !navigation.hasCommitted()
                    || mConstraintsAtFinish != null) {
                return;
            }
            mConstraintsAtFinish = TabBrowserControlsConstraintsHelper.getConstraints(tab);
            mFinishedIsPageActivation = navigation.isPageActivation();
            mFinishedIsBack = navigation.isBack();
            mFinishedIsForward = navigation.isForward();
        }

        @Override
        public void close() {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        mTab.removeObserver(this);
                        mConstraints.removeObserver(mConstraintsCallback);
                    });
        }
    }

    /**
     * Stalls a {@link TestWebServer} response on a latch so tests can assert pre-commit browser
     * controls state before releasing commit. Implements {@link AutoCloseable} so the server thread
     * always unblocks before {@link TestWebServer#close()} joins it.
     */
    private static final class StalledResponse implements AutoCloseable {
        private final String mUrl;
        private final CountDownLatch mRequestReceived = new CountDownLatch(1);
        private final CountDownLatch mAllowCommit = new CountDownLatch(1);
        private final AtomicBoolean mCommitAllowedInTime = new AtomicBoolean();

        private StalledResponse(TestWebServer webServer, String path) {
            mUrl =
                    webServer.setResponseWithRunnableAction(
                            path,
                            htmlPageWithoutFavicon("<body>Loaded</body>"),
                            HTML_CONTENT_TYPE_HEADERS,
                            () -> {
                                mRequestReceived.countDown();
                                try {
                                    mCommitAllowedInTime.set(
                                            mAllowCommit.await(
                                                    ScalableTimeout.scaleTimeout(10_000),
                                                    TimeUnit.MILLISECONDS));
                                } catch (InterruptedException e) {
                                    Thread.currentThread().interrupt();
                                }
                            });
        }

        static StalledResponse register(TestWebServer webServer, String path) {
            return new StalledResponse(webServer, path);
        }

        String url() {
            return mUrl;
        }

        Condition requestReceivedCondition() {
            return SimpleConditions.instrumentationThreadCondition(
                    "Stalled request received for " + mUrl,
                    () -> Condition.whether(mRequestReceived.getCount() == 0));
        }

        void releaseCommit() {
            mAllowCommit.countDown();
        }

        void assertReleasedInTime() {
            assertTrue(
                    "Server timed out waiting to release stalled response for " + mUrl,
                    mCommitAllowedInTime.get());
        }

        @Override
        public void close() {
            mAllowCommit.countDown();
        }
    }

    @Before
    public void setup() {
        mViewportTestUtils = new ViewportTestUtils(mActivityTestRule);
        mViewportTestUtils.setUpForBrowserControls();

        var blankPage = mActivityTestRule.startOnBlankPage();
        mPage =
                TopBottomLinksPageStation.loadPage(
                        mActivityTestRule.getActivityTestRule(), blankPage);
        mActivity = mActivityTestRule.getActivity();
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        AddressBarPreference.setToolbarPositionAndSource(
                                ToolbarPositionAndSource.TOP_SETTINGS));
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.PHONE)
    public void bottomControlsShown() {
        mPage.runOnUiThreadTo(
                        () ->
                                AddressBarPreference.setToolbarPositionAndSource(
                                        ToolbarPositionAndSource.BOTTOM_SETTINGS))
                .waitFor(
                        BrowserControlsPositionCondition.at(
                                mPage.getActivityElement(), ControlsPosition.BOTTOM),
                        BrowserControlsOffsetCondition.shown(mPage.getActivityElement()));

        mPage.runOnUiThreadTo(
                        () ->
                                AddressBarPreference.setToolbarPositionAndSource(
                                        ToolbarPositionAndSource.TOP_SETTINGS))
                .waitFor(
                        BrowserControlsPositionCondition.at(
                                mPage.getActivityElement(), ControlsPosition.TOP),
                        BrowserControlsOffsetCondition.shown(mPage.getActivityElement()));
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.PHONE_OR_TABLET)
    @DisabledTest(message = "https://crbug.com/471837397")
    public void topControlsScroll() {
        // Scroll less than the page can, so a retried drag still has room to hide the controls.
        float stride = 2f * mActivity.getBrowserControlsManager().getTopControlsHeight();

        var scrolledOff =
                mPage.scrollPageDownWithGestureTo(stride)
                        .withRetry()
                        .exitFacilityAnd(mPage.topFacility)
                        .reach(BrowserControlsFacility.scrolledOffWithToolbar(mPage));
        mPage.scrollPageUpWithGestureTo()
                .withRetry()
                .enterFacilityAnd(new TopFacility())
                .reach(scrolledOff.shownWithToolbar());

        // The new toolbar can be used.
        mPage.openTabSwitcherActionMenu().selectNewTab();
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.DESKTOP)
    @EnableFeatures(ChromeFeatureList.LOCK_TOP_CONTROLS_ON_LARGE_TABLETS_V2)
    public void topControlsScrollingDisabled() {
        var lockedControls =
                mPage.noopTo().enterFacility(BrowserControlsFacility.shownAndHeightSynced());
        mPage.topFacility.scrollToBottom();
        mPage.noopTo()
                .exitFacilityAnd(lockedControls)
                .enterFacility(BrowserControlsFacility.shownAndHeightSynced());
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ENABLE_HIDE_ON_SAME_ORIGIN_NAV_SHORT_FALLBACK)
    public void topControlsShownOnSlowSameOriginLinkNavigation() throws Throwable {
        try (TestWebServer webServer = TestWebServer.start();
                StalledResponse stalled = StalledResponse.register(webServer, "/slow.html")) {
            HiddenControlsPage<WebPageStation> hiddenControlsPage =
                    loadStartPageAndHideControls(webServer, "/slow.html");
            HistogramWatcher watcher =
                    HistogramWatcher.newSingleRecordWatcher(
                            "Android.SameOriginMinimization.NavigationType",
                            /* SAME_ORIGIN_FALLBACK_SHOWN_ON_SLOW_LOAD */ 3);
            verifyPreCommitRevealAndCommit(hiddenControlsPage, stalled);
            watcher.assertExpected();
        }
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ENABLE_HIDE_ON_SAME_ORIGIN_NAV_LONG_FALLBACK)
    public void topControlsShownOnCrossOriginLinkNavigation() throws Throwable {
        // TestWebServer defaults to localhost, cross-origin from EmbeddedTestServer's 127.0.0.1.
        try (TestWebServer webServer = TestWebServer.start();
                StalledResponse stalled =
                        StalledResponse.register(webServer, "/cross_origin.html")) {
            HiddenControlsPage<TopBottomLinksPageStation> hiddenControlsPage =
                    hideControlsOnEmbeddedPage(stalled.url());
            verifyPreCommitRevealAndCommit(hiddenControlsPage, stalled);
        }
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ENABLE_HIDE_ON_SAME_ORIGIN_NAV_LONG_FALLBACK)
    public void topControlsShownOnCrossOriginRedirectFromSameOriginLink() throws Throwable {
        // TestWebServer defaults to localhost, cross-origin from EmbeddedTestServer's 127.0.0.1.
        try (TestWebServer webServer = TestWebServer.start();
                StalledResponse stalled =
                        StalledResponse.register(webServer, "/redirect_target.html")) {
            // Serve the same-origin 302 redirect from EmbeddedTestServer so single-threaded
            // TestWebServer only handles the stalled cross-origin target request.
            String redirectUrl =
                    mActivityTestRule
                            .getTestServer()
                            .getURL("/server-redirect-302?" + stalled.url());
            HiddenControlsPage<TopBottomLinksPageStation> hiddenControlsPage =
                    hideControlsOnEmbeddedPage(redirectUrl);

            try (var offsetRecorder =
                    new ControlsOffsetRecorder(hiddenControlsPage.page().getActivity())) {
                hiddenControlsPage.clickLinkViaDomTo().waitFor(stalled.requestReceivedCondition());
                mViewportTestUtils.waitForFramePresented();
                int constraintsBeforeCommit =
                        ThreadUtils.runOnUiThreadBlocking(
                                () ->
                                        TabBrowserControlsConstraintsHelper.getConstraints(
                                                hiddenControlsPage.page().getTab()));
                assertEquals(
                        "Same-origin start and cross-origin redirect should keep controls"
                                + " unlocked before commit",
                        BrowserControlsState.BOTH,
                        constraintsBeforeCommit);
                assertFalse(
                        "Controls should stay hidden before cross-origin redirect commits ("
                                + offsetRecorder.describeOffsets()
                                + ")",
                        offsetRecorder.mSawNonHiddenOffset);

                // Once the cross-origin response commits, controls snap to shown without
                // slide-in animation. (Note: if ControlsInBrowser moves show animations onto
                // Android ValueAnimator, TestAnimations disables them by default.)
                hiddenControlsPage
                        .page()
                        .runTo(stalled::releaseCommit)
                        .reach(
                                WebPageStation.at(stalled.url())
                                        .inSameTab(hiddenControlsPage.page()));
                stalled.assertReleasedInTime();
                assertFalse(
                        "Cross-origin redirect should snap without slide-in animation ("
                                + offsetRecorder.describeOffsets()
                                + ")",
                        offsetRecorder.mSawIntermediateOffset);
            }
        }
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.PHONE)
    @DisableFeatures(ChromeFeatureList.CLANK_OMNIBOX_MINIMIZATION)
    public void topControlsShownOnSameOriginLinkNavigationWhenFeatureDisabled() throws Throwable {
        try (TestWebServer webServer = TestWebServer.start();
                StalledResponse stalled = StalledResponse.register(webServer, "/slow.html")) {
            verifyPreCommitRevealAndCommit(
                    loadStartPageAndHideControls(webServer, "/slow.html"), stalled);
        }
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures({
        ENABLE_HIDE_ON_SAME_ORIGIN_NAV_LONG_FALLBACK,
        ChromeFeatureList.BACK_FORWARD_CACHE,
        "BackForwardCacheNoTimeEviction"
    })
    @DisableFeatures("BackForwardCacheMemoryControls")
    public void topControlsStayHiddenOnSameOriginBfCacheBackAndForwardNavigation()
            throws Throwable {
        EmbeddedTestServer testServer = mActivityTestRule.getTestServer();
        String pageAUrl =
                ThreadUtils.runOnUiThreadBlocking(() -> mPage.getTab().getUrl().getSpec());
        String pageBUrl = testServer.getURL(SCROLLABLE_PAGE_PATH);
        ScrolledOffWebPageStation pageB =
                navigateFromHiddenTopControlsToSameOriginPage(testServer, SCROLLABLE_PAGE_PATH);

        ScrolledOffWebPageStation pageABack;
        try (var offsetRecorder = new ControlsOffsetRecorder(pageB.getActivity());
                var backRecorder = new ActivationNavigationRecorder(pageB.getTab())) {
            pageABack =
                    pageB.runOnUiThreadTo(pageB.getTab()::goBack)
                            .reach(
                                    ScrolledOffWebPageStation.newBuilder()
                                            .withExpectedUrlSubstring(pageAUrl)
                                            .inSameTab(pageB));
            assertTrue("Expected back history navigation", backRecorder.mFinishedIsBack);
            assertHiddenSameOriginActivation(
                    "Same-origin BFCache back", backRecorder, offsetRecorder);
        }

        RevealedControlsPage revealedPageA = assertControlsRevealOnScrollUp(pageABack);
        executeJavaScriptAndWaitForResult(
                revealedPageA.page().webContentsElement.value(), "window.scrollTo(0, 0);");
        mViewportTestUtils.waitForFramePresented();
        scrollControlsOff(revealedPageA.page(), revealedPageA.shownFacility());

        ScrolledOffWebPageStation pageBForward;
        try (var offsetRecorder = new ControlsOffsetRecorder(revealedPageA.page().getActivity());
                var forwardRecorder =
                        new ActivationNavigationRecorder(revealedPageA.page().getTab())) {
            pageBForward =
                    revealedPageA
                            .page()
                            .runOnUiThreadTo(revealedPageA.page().getTab()::goForward)
                            .reach(
                                    ScrolledOffWebPageStation.newBuilder()
                                            .withExpectedUrlSubstring(pageBUrl)
                                            .inSameTab(revealedPageA.page()));
            assertTrue("Expected forward history navigation", forwardRecorder.mFinishedIsForward);
            assertHiddenSameOriginActivation(
                    "Same-origin BFCache forward", forwardRecorder, offsetRecorder);
        }
        assertControlsRevealOnScrollUp(pageBForward);
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures({
        ENABLE_HIDE_ON_SAME_ORIGIN_NAV_LONG_FALLBACK,
        ChromeFeatureList.BACK_FORWARD_CACHE,
        "BackForwardCacheNoTimeEviction"
    })
    @DisableFeatures("BackForwardCacheMemoryControls")
    public void topControlsShownOnCrossOriginBfCacheBackNavigation() throws Throwable {
        // EmbeddedTestServer serves the start page on 127.0.0.1, so localhost is cross-origin.
        String crossOriginUrl =
                mActivityTestRule
                        .getTestServer()
                        .getURLWithHostName("localhost", SCROLLABLE_PAGE_PATH);
        HiddenControlsPage<TopBottomLinksPageStation> hiddenControlsPageA =
                hideControlsOnEmbeddedPage(crossOriginUrl);
        WebPageStation pageB =
                hiddenControlsPageA
                        .clickLinkViaDomTo()
                        .reach(
                                WebPageStation.at(crossOriginUrl)
                                        .inSameTab(hiddenControlsPageA.page()));
        hideControlsOnWebPage(pageB);

        try (var recorder = new ActivationNavigationRecorder(pageB.getTab())) {
            assertConstraintsEquals(
                    "Controls should be unlocked before cross-origin BFCache back",
                    BrowserControlsState.BOTH,
                    recorder.mConstraintsAtAttach);
            pageB.runOnUiThreadTo(pageB.getTab()::goBack)
                    .reach(
                            WebPageStation.at(hiddenControlsPageA.startUrl())
                                    .withFacility(BrowserControlsFacility.shown())
                                    .inSameTab(pageB));
            assertTrue(
                    "Cross-origin back should restore from BFCache",
                    recorder.mFinishedIsPageActivation);
            assertTrue("Expected back history navigation", recorder.mFinishedIsBack);
            assertConstraintsEquals(
                    "Cross-origin BFCache back should acquire load lock at start",
                    BrowserControlsState.SHOWN,
                    recorder.mConstraintsAtStart);
        }
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures({ENABLE_HIDE_ON_SAME_ORIGIN_NAV_LONG_FALLBACK, BlinkFeatures.PRERENDER2})
    // Disable DSE Prewarm so background prerenders do not race with this test's prerender
    // (crbug.com/423465927).
    @DisableFeatures({BlinkFeatures.PRERENDER2_MEMORY_CONTROLS, PreloadingFeatureMap.PREWARM})
    public void topControlsStayHiddenOnSameOriginPrerenderActivation() throws Throwable {
        String prerenderUrl = mActivityTestRule.getTestServer().getURL(SCROLLABLE_PAGE_PATH);
        HiddenControlsPage<TopBottomLinksPageStation> hiddenControlsPageA =
                hideControlsOnEmbeddedPage(prerenderUrl);
        WebContents expectedWebContents = hiddenControlsPageA.page().webContentsElement.value();
        RenderFrameHost initialRfh =
                ThreadUtils.runOnUiThreadBlocking(expectedWebContents::getMainFrame);

        CountDownLatch prerenderLoaded = new CountDownLatch(1);
        PageLoadMetrics.Observer metricsObserver =
                new PageLoadMetrics.Observer() {
                    private long mPrerenderNavId = -1;

                    @Override
                    public void onNewNavigation(
                            WebContents webContents,
                            long navigationId,
                            boolean isFirstNavigationInWebContents) {
                        if (webContents == expectedWebContents
                                && PageLoadMetrics.isPrerendering()) {
                            mPrerenderNavId = navigationId;
                        }
                    }

                    @Override
                    public void onLoadEventStart(
                            WebContents webContents,
                            long navigationId,
                            long navigationStartMicros,
                            long loadEventStartMs) {
                        if (navigationId == mPrerenderNavId && PageLoadMetrics.isPrerendering()) {
                            prerenderLoaded.countDown();
                        }
                    }
                };

        ScrolledOffWebPageStation activatedPage;
        try (var offsetRecorder =
                        new ControlsOffsetRecorder(hiddenControlsPageA.page().getActivity());
                var recorder =
                        new ActivationNavigationRecorder(hiddenControlsPageA.page().getTab())) {
            ThreadUtils.runOnUiThreadBlocking(
                    () ->
                            PageLoadMetrics.addObserver(
                                    metricsObserver, /* supportPrerendering= */ true));
            try {
                injectPrerenderSpeculationRule(expectedWebContents, prerenderUrl);
                assertTrue(
                        "Prerender did not finish loading",
                        prerenderLoaded.await(
                                ScalableTimeout.scaleTimeout(20_000), TimeUnit.MILLISECONDS));
            } finally {
                ThreadUtils.runOnUiThreadBlocking(
                        () -> PageLoadMetrics.removeObserver(metricsObserver));
            }
            mViewportTestUtils.waitForFramePresented();
            assertFalse(
                    "Background prerender load should never lock controls SHOWN",
                    recorder.mSawShownConstraint);
            assertFalse(
                    "Background prerender load should keep controls hidden ("
                            + offsetRecorder.describeOffsets()
                            + ")",
                    offsetRecorder.mSawNonHiddenOffset);

            activatedPage =
                    hiddenControlsPageA
                            .clickLinkViaDomTo()
                            .reach(
                                    ScrolledOffWebPageStation.newBuilder()
                                            .withExpectedUrlSubstring(prerenderUrl)
                                            .inSameTab(hiddenControlsPageA.page()));
            assertHiddenSameOriginActivation(
                    "Same-origin prerender activation", recorder, offsetRecorder);
        }
        assertNotEquals(
                "Prerender activation should swap the primary RenderFrameHost",
                initialRfh,
                ThreadUtils.runOnUiThreadBlocking(
                        () -> activatedPage.webContentsElement.value().getMainFrame()));
        assertControlsRevealOnScrollUp(activatedPage);
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ENABLE_HIDE_ON_SAME_ORIGIN_NAV_LONG_FALLBACK)
    public void twoStepPullToRefreshWhenTopControlsHidden() throws Throwable {
        // Compare against window.innerHeight (expanded viewport while controls are hidden);
        // documentElement.clientHeight stays at the controls-shown ICB size.
        verifyPullDownRevealAcrossSameOriginNav(
                SCROLLABLE_PAGE_PATH,
                "Destination page should be scrollable",
                "document.documentElement.scrollHeight > window.innerHeight",
                /* shouldSecondPullCauseReload= */ true);
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ENABLE_HIDE_ON_SAME_ORIGIN_NAV_LONG_FALLBACK)
    public void pullDownRevealsTopControlsOnShortPageWhenHidden() throws Throwable {
        verifyPullDownRevealAcrossSameOriginNav(
                SHORT_PAGE_PATH,
                "Destination page should not be scrollable",
                "document.documentElement.scrollHeight <= window.innerHeight",
                /* shouldSecondPullCauseReload= */ true);
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.PHONE)
    @EnableFeatures(ENABLE_HIDE_ON_SAME_ORIGIN_NAV_LONG_FALLBACK)
    public void pullDownRevealsTopControlsOnOverflowHiddenPageWhenHidden() throws Throwable {
        verifyPullDownRevealAcrossSameOriginNav(
                OVERFLOW_HIDDEN_PAGE_PATH,
                "Root element should have overflow-y: hidden with overflowing body content",
                "getComputedStyle(document.documentElement).overflowY === 'hidden'"
                        + " && getComputedStyle(document.body).overflowY === 'hidden'"
                        + " && document.body.scrollHeight > document.body.clientHeight",
                /* shouldSecondPullCauseReload= */ false);
    }

    private void verifyPullDownRevealAcrossSameOriginNav(
            String destinationPath,
            String preconditionMessage,
            String preconditionJs,
            boolean shouldSecondPullCauseReload)
            throws Throwable {
        EmbeddedTestServer testServer = mActivityTestRule.getTestServer();
        UserActionTester userActionTester = new UserActionTester();
        try {
            ScrolledOffWebPageStation destination =
                    navigateFromHiddenTopControlsToSameOriginPage(testServer, destinationPath);
            WebContents webContents = destination.webContentsElement.value();
            assertTrue(preconditionMessage, evalBooleanJs(webContents, preconditionJs));
            assertTrue(
                    "Destination page should start at scrollY == 0",
                    evalBooleanJs(webContents, "window.scrollY === 0"));

            WebPageStation omniboxRevealedStation = pullDownToReveal(destination, userActionTester);

            // A second pull reloads on standard pages and confirms pull-to-refresh stays disabled
            // when RenderFrameMetadata's root_overflow_y_hidden propagates to OverscrollRefresh.
            if (shouldSecondPullCauseReload) {
                pullDownToReload(omniboxRevealedStation, userActionTester);
            } else {
                pullDownWithoutReload(
                        omniboxRevealedStation, userActionTester, testServer, destinationPath);
            }
        } finally {
            userActionTester.tearDown();
        }
    }

    private <T extends WebPageStation> void verifyPreCommitRevealAndCommit(
            HiddenControlsPage<T> hiddenControlsPage, StalledResponse stalled) {
        hiddenControlsPage
                .clickLinkViaDomTo()
                .waitForAnd(
                        stalled.requestReceivedCondition(),
                        tabControlsConstraints(
                                hiddenControlsPage.page(), BrowserControlsState.SHOWN))
                .reach(hiddenControlsPage.scrolledOffFacility().shownWithToolbar());
        assertEquals(
                hiddenControlsPage.startUrl(),
                ThreadUtils.runOnUiThreadBlocking(
                        () -> hiddenControlsPage.page().getTab().getUrl().getSpec()));

        hiddenControlsPage
                .page()
                .runTo(stalled::releaseCommit)
                .reach(WebPageStation.at(stalled.url()).inSameTab(hiddenControlsPage.page()));
        stalled.assertReleasedInTime();
    }

    private HiddenControlsPage<TopBottomLinksPageStation> hideControlsOnEmbeddedPage(
            String destinationHref) throws Throwable {
        // Extend the page to 400vh and scroll controls off inside a Public Transit Trip using
        // visible-viewport coordinates so the drag clears BrowserControlsScrollSnapAnimation's
        // trigger threshold on high-density screens without hitting the bottom exclusion zone.
        executeJavaScriptAndWaitForResult(
                mPage.webContentsElement.value(),
                "document.body.style.height = '400vh';"
                        + "document.getElementById('bottom_link').href = "
                        + JSONObject.quote(destinationHref)
                        + ";");
        // Wait for the 400vh body height to commit to the compositor before dragging.
        mViewportTestUtils.waitForFramePresented();
        BrowserControlsFacility<TopBottomLinksPageStation> scrolledOff =
                scrollControlsOff(mPage, mPage.topFacility);
        String startUrl =
                ThreadUtils.runOnUiThreadBlocking(() -> mPage.getTab().getUrl().getSpec());
        return new HiddenControlsPage<>(mPage, startUrl, "bottom_link", scrolledOff);
    }

    private void hideControlsOnWebPage(WebPageStation page) throws Throwable {
        executeJavaScriptAndWaitForResult(
                page.webContentsElement.value(), "document.body.style.height = '400vh';");
        mViewportTestUtils.waitForFramePresented();
        scrollControlsOff(page);
    }

    private static void assertConstraintsEquals(
            String message, @BrowserControlsState int expected, Integer actual) {
        assertNotNull(message + " (constraints never recorded)", actual);
        assertEquals(
                message,
                BrowserControlsStateCondition.constraintsToString(expected),
                BrowserControlsStateCondition.constraintsToString(actual));
    }

    private static void assertHiddenSameOriginActivation(
            String label,
            ActivationNavigationRecorder navigationRecorder,
            ControlsOffsetRecorder offsetRecorder) {
        assertConstraintsEquals(
                label + " should be unlocked before navigation",
                BrowserControlsState.BOTH,
                navigationRecorder.mConstraintsAtAttach);
        assertTrue(
                label + " should be a page activation",
                navigationRecorder.mFinishedIsPageActivation);
        assertConstraintsEquals(
                label + " should skip load lock at start",
                BrowserControlsState.BOTH,
                navigationRecorder.mConstraintsAtStart);
        assertConstraintsEquals(
                label + " should keep controls unlocked at commit",
                BrowserControlsState.BOTH,
                navigationRecorder.mConstraintsAtFinish);
        assertFalse(
                label + " should never lock controls SHOWN",
                navigationRecorder.mSawShownConstraint);
        assertFalse(
                label + " should keep controls hidden (" + offsetRecorder.describeOffsets() + ")",
                offsetRecorder.mSawNonHiddenOffset);
    }

    private static void injectPrerenderSpeculationRule(WebContents webContents, String url)
            throws TimeoutException {
        executeJavaScriptAndWaitForResult(
                webContents,
                "const s = document.createElement('script');"
                        + "s.type = 'speculationrules';"
                        + "s.textContent = JSON.stringify({prerender:[{source:'list',urls:["
                        + JSONObject.quote(url)
                        + "]}]});"
                        + "document.head.appendChild(s);");
    }

    private RevealedControlsPage assertControlsRevealOnScrollUp(ScrolledOffWebPageStation page)
            throws Throwable {
        executeJavaScriptAndWaitForResult(
                page.webContentsElement.value(),
                "document.body.style.height = '400vh';"
                        + "window.scrollTo(0, document.body.scrollHeight);");
        waitForPageToBeScrollable(page.getTab());
        mViewportTestUtils.waitForFramePresented();

        BrowserControlsFacility<WebPageStation> shownFacility = BrowserControlsFacility.shown();
        WebPageStation revealedPage =
                page.runTo(
                                () ->
                                        dragVerticallyInVisibleViewport(
                                                page.getActivity(), /* dragDown= */ true))
                        .reach(
                                WebPageStation.newBuilder()
                                        .withFacility(shownFacility)
                                        .inSameTab(page));
        return new RevealedControlsPage(revealedPage, shownFacility);
    }

    /** Navigates away from {@link #mPage} to a {@link TestWebServer} page and hides controls. */
    private HiddenControlsPage<WebPageStation> loadStartPageAndHideControls(
            TestWebServer webServer, String destinationHref) throws Throwable {
        String startUrl =
                webServer.setResponse(
                        "/start.html",
                        htmlPageWithoutFavicon(
                                "<body style=\"margin: 0; height: 400vh;\">"
                                        + "<a id=\"nav_link\" href=\""
                                        + destinationHref
                                        + "\">Next</a></body>"),
                        HTML_CONTENT_TYPE_HEADERS);
        WebPageStation startPage = mPage.loadWebPageProgrammatically(startUrl);
        BrowserControlsFacility<WebPageStation> scrolledOff = scrollControlsOff(startPage);
        return new HiddenControlsPage<>(startPage, startUrl, "nav_link", scrolledOff);
    }

    private <T extends WebPageStation> BrowserControlsFacility<T> scrollControlsOff(
            T page, Facility<?>... facilitiesToExit) throws Throwable {
        BrowserControlsFacility<T> scrolledOff =
                page.runTo(
                                () ->
                                        dragVerticallyInVisibleViewport(
                                                page.getActivity(), /* dragDown= */ false))
                        .withRetry()
                        .exitFacilitiesAnd(facilitiesToExit)
                        .reach(BrowserControlsFacility.scrolledOffWithToolbar(page));
        // Settle trailing scroll-off frames before attaching offset recorders or navigating.
        mViewportTestUtils.waitForFramePresented();
        return scrolledOff;
    }

    // Avoids /favicon.ico requests queuing behind a stalled response on single-threaded
    // TestWebServer.
    private static String htmlPageWithoutFavicon(String body) {
        return "<!doctype html>"
                + "<meta name=\"viewport\" content=\"width=device-width\">"
                + "<link rel=\"icon\" href=\"data:,\">"
                + body;
    }

    private ScrolledOffWebPageStation navigateFromHiddenTopControlsToSameOriginPage(
            EmbeddedTestServer testServer, String destinationPath) throws Throwable {
        String destinationUrl = testServer.getURL(destinationPath);
        HiddenControlsPage<TopBottomLinksPageStation> hiddenControlsPage =
                hideControlsOnEmbeddedPage(destinationPath);

        var destinationBuilder =
                ScrolledOffWebPageStation.newBuilder()
                        .withExpectedUrlSubstring(destinationUrl)
                        .inSameTab(hiddenControlsPage.page());
        ScrolledOffWebPageStation destination;
        try (var offsetRecorder =
                new ControlsOffsetRecorder(hiddenControlsPage.page().getActivity())) {
            destination = hiddenControlsPage.clickLinkViaDomTo().reach(destinationBuilder);
            assertFalse(
                    "Same-origin navigation should keep controls hidden without transient reveal ("
                            + offsetRecorder.describeOffsets()
                            + ")",
                    offsetRecorder.mSawNonHiddenOffset);
        }
        // Ensure the committed document's RenderFrameMetadata (including root_overflow_y_hidden)
        // has been produced and presented before subsequent gestures.
        mViewportTestUtils.waitForFramePresented();
        return destination;
    }

    private static Condition tabControlsConstraints(
            CtaPageStation station, @BrowserControlsState int expected) {
        return SimpleConditions.uiThreadCondition(
                "Tab browser controls constraints is "
                        + BrowserControlsStateCondition.constraintsToString(expected),
                () ->
                        Condition.whetherEquals(
                                expected,
                                TabBrowserControlsConstraintsHelper.getConstraints(
                                        station.getTab()),
                                BrowserControlsStateCondition::constraintsToString));
    }

    /**
     * Pulls down from the top of the page to reveal top controls without triggering a reload.
     * Checks {@link SwipeRefreshLayout#isRefreshing()} (set synchronously on release before the
     * refresh animation fires {@code onRefresh()}) alongside loading and user-action state so a
     * pending refresh animation from this pull cannot slip past the assertion.
     */
    private WebPageStation pullDownToReveal(
            ScrolledOffWebPageStation station, UserActionTester userActionTester) {
        var revealedStationBuilder =
                WebPageStation.newBuilder()
                        .withFacility(BrowserControlsFacility.shown())
                        .inSameTab(station);
        WebPageStation revealedStation =
                station.dragDownFromPageTopTo().reach(revealedStationBuilder);
        Tab tab = revealedStation.getTab();
        assertFalse(isSwipeRefreshRefreshing(tab));
        assertFalse(ThreadUtils.runOnUiThreadBlocking(tab::isLoading));
        assertEquals(0, userActionTester.getActionCount("MobilePullGestureReload"));
        return revealedStation;
    }

    private void pullDownToReload(WebPageStation station, UserActionTester userActionTester) {
        Tab tab = station.getTab();
        station.runTo(
                        () ->
                                dragVerticallyInVisibleViewport(
                                        station.getActivity(), /* dragDown= */ true))
                .waitFor(new PageLoadCallbackCondition(tab));
        assertEquals(1, userActionTester.getActionCount("MobilePullGestureReload"));
    }

    private void pullDownWithoutReload(
            WebPageStation station,
            UserActionTester userActionTester,
            EmbeddedTestServer testServer,
            String destinationPath)
            throws Throwable {
        int requestCountBefore = testServer.getRequestCountForUrl(destinationPath);
        assertTrue(requestCountBefore >= 1);
        // This pull is intentionally a no-op (controls stay shown and pull-to-refresh stays
        // disabled), so invoke the drag directly rather than through a state-changing Trip.
        dragVerticallyInVisibleViewport(station.getActivity(), /* dragDown= */ true);
        mViewportTestUtils.waitForFramePresented();
        Tab tab = station.getTab();
        int topControlOffset =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                station.getActivity()
                                        .getBrowserControlsManager()
                                        .getTopControlOffset());
        assertEquals(0, topControlOffset);
        assertFalse(isSwipeRefreshRefreshing(tab));
        assertFalse(ThreadUtils.runOnUiThreadBlocking(tab::isLoading));
        assertEquals(0, userActionTester.getActionCount("MobilePullGestureReload"));
        assertEquals(requestCountBefore, testServer.getRequestCountForUrl(destinationPath));
    }

    private static boolean evalBooleanJs(WebContents webContents, String expression)
            throws TimeoutException {
        return parseBoolean(executeJavaScriptAndWaitForResult(webContents, expression));
    }

    private static boolean isSwipeRefreshRefreshing(Tab tab) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ViewGroup contentView = tab.getContentView();
                    if (contentView == null) return false;
                    for (int i = 0; i < contentView.getChildCount(); i++) {
                        View child = contentView.getChildAt(i);
                        if (child instanceof SwipeRefreshLayout layout && layout.isRefreshing()) {
                            return true;
                        }
                    }
                    return false;
                });
    }
}
