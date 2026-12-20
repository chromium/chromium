// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.test;

import static com.google.common.truth.Truth.assertThat;

import static org.chromium.android_webview.test.AwActivityTestRule.WAIT_TIMEOUT_MS;

import android.annotation.SuppressLint;
import android.content.Context;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.ViewTreeObserver;

import androidx.test.InstrumentationRegistry;
import androidx.test.filters.SmallTest;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.Parameterized;
import org.junit.runners.Parameterized.UseParametersRunnerFactory;

import org.chromium.android_webview.AwContents;
import org.chromium.android_webview.AwContentsStatics;
import org.chromium.android_webview.AwScrollOffsetManager;
import org.chromium.android_webview.test.AwActivityTestRule.PopupInfo;
import org.chromium.android_webview.test.util.AwTestTouchUtils;
import org.chromium.android_webview.test.util.CommonResources;
import org.chromium.android_webview.test.util.GraphicsTestUtils;
import org.chromium.android_webview.test.util.JavascriptEventObserver;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.content_public.browser.GestureListenerManager;
import org.chromium.content_public.browser.GestureStateListener;
import org.chromium.content_public.browser.test.util.WebContentsUtils;
import org.chromium.net.test.util.TestWebServer;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.LinkedBlockingQueue;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

/** Integration tests for synchronous and asynchronous scrolling. */
@RunWith(Parameterized.class)
@UseParametersRunnerFactory(AwJUnit4ClassRunnerWithParameters.Factory.class)
public class AndroidScrollIntegrationTest extends AwParameterizedTest {
    private static final double EPSILON = 1e-5;
    // CSS-to-physical pixel rounding can differ by up to 2 px between JS and View scroll offsets.
    private static final int ASYNC_SCROLL_TOLERANCE_PX = 2;
    // Scroll offset halfway down the 10000 CSS px test page used by async-scroll tests.
    private static final int ASYNC_MID_PAGE_SCROLL_CSS_PX = 5000;
    // Drag distance large enough to visibly scroll the page during async drag tests.
    private static final int ASYNC_SCROLL_DRAG_DISTANCE_PX = 400;

    @Rule public AwActivityTestRule mActivityTestRule;

    public AndroidScrollIntegrationTest(AwSettingsMutation param) {
        mActivityTestRule =
                new AwActivityTestRule(param.getMutation()) {
                    @Override
                    public TestDependencyFactory createTestDependencyFactory() {
                        return new TestDependencyFactory() {
                            @Override
                            public AwScrollOffsetManager createScrollOffsetManager(
                                    AwScrollOffsetManager.Delegate delegate) {
                                return new AwScrollOffsetManager(delegate);
                            }

                            @Override
                            public AwTestContainerView createAwTestContainerView(
                                    AwTestRunnerActivity activity,
                                    boolean allowHardwareAcceleration) {
                                return new ScrollTestContainerView(
                                        activity, allowHardwareAcceleration);
                            }
                        };
                    }
                };
    }

    private TestWebServer mWebServer;

    private static class OverScrollByCallbackHelper extends CallbackHelper {
        int mDeltaX;
        int mDeltaY;

        public int getDeltaX() {
            assertThat(getCallCount()).isGreaterThan(0);
            return mDeltaX;
        }

        public int getDeltaY() {
            assertThat(getCallCount()).isGreaterThan(0);
            return mDeltaY;
        }

        public void notifyCalled(int deltaX, int deltaY) {
            mDeltaX = deltaX;
            mDeltaY = deltaY;
            notifyCalled();
        }
    }

    private static class ScrollTestContainerView extends AwTestContainerView {
        private int mMaxScrollXPix = -1;
        private int mMaxScrollYPix = -1;

        private final CallbackHelper mOnScrollToCallbackHelper = new CallbackHelper();
        private final OverScrollByCallbackHelper mOverScrollByCallbackHelper =
                new OverScrollByCallbackHelper();

        public ScrollTestContainerView(Context context, boolean allowHardwareAcceleration) {
            super(context, allowHardwareAcceleration);
        }

        public CallbackHelper getOnScrollToCallbackHelper() {
            return mOnScrollToCallbackHelper;
        }

        public OverScrollByCallbackHelper getOverScrollByCallbackHelper() {
            return mOverScrollByCallbackHelper;
        }

        public void setMaxScrollX(int maxScrollXPix) {
            mMaxScrollXPix = maxScrollXPix;
        }

        public void setMaxScrollY(int maxScrollYPix) {
            mMaxScrollYPix = maxScrollYPix;
        }

        @Override
        protected boolean overScrollBy(
                int deltaX,
                int deltaY,
                int scrollX,
                int scrollY,
                int scrollRangeX,
                int scrollRangeY,
                int maxOverScrollX,
                int maxOverScrollY,
                boolean isTouchEvent) {
            mOverScrollByCallbackHelper.notifyCalled(deltaX, deltaY);
            return super.overScrollBy(
                    deltaX,
                    deltaY,
                    scrollX,
                    scrollY,
                    scrollRangeX,
                    scrollRangeY,
                    maxOverScrollX,
                    maxOverScrollY,
                    isTouchEvent);
        }

        @Override
        public void scrollTo(int x, int y) {
            if (mMaxScrollXPix != -1) x = Math.min(mMaxScrollXPix, x);
            if (mMaxScrollYPix != -1) y = Math.min(mMaxScrollYPix, y);
            super.scrollTo(x, y);
            mOnScrollToCallbackHelper.notifyCalled();
        }
    }

    @Before
    public void setUp() throws Exception {
        mWebServer = TestWebServer.start();
    }

    @After
    public void tearDown() {
        if (mWebServer != null) {
            mWebServer.shutdown();
        }
    }

    private static final String TEST_PAGE_COMMON_HEADERS =
            """
            <meta name="viewport" content="width=device-width, initial-scale=1, minimum-scale=1" />
            <style type="text/css">
                body {
                    margin: 0px;
                }
                div {
                    width: 10000px;
                    height: 10000px;
                    background-color: blue;
                }
            </style>
            """;
    private static final String TEST_PAGE_COMMON_CONTENT = "<div>test div</div> ";

    private String makeTestPage(
            String onscrollObserver, String firstFrameObserver, String extraContent) {
        String content = TEST_PAGE_COMMON_CONTENT + extraContent;
        if (onscrollObserver != null) {
            content +=
                    String.format(
                            """
                            <script>
                            window.onscroll = function(oEvent) {
                                %s.notifyJava();
                            }
                            </script>
                            """,
                            onscrollObserver);
        }
        if (firstFrameObserver != null) {
            content +=
                    String.format(
                            """
                            <script>
                            window.framesToIgnore = 20;
                            window.onAnimationFrame = function(timestamp) {
                                if (window.framesToIgnore == 0) {
                                    %s.notifyJava();
                                } else {
                                    window.framesToIgnore -= 1;
                                    window.requestAnimationFrame(window.onAnimationFrame);
                                }
                            };
                            window.requestAnimationFrame(window.onAnimationFrame);
                            </script>
                            """,
                            firstFrameObserver);
        }
        return CommonResources.makeHtmlPageFrom(TEST_PAGE_COMMON_HEADERS, content);
    }

    private void scrollToOnMainSync(final AwTestContainerView view, final int xPix, final int yPix)
            throws Throwable {
        InstrumentationRegistry.getInstrumentation().runOnMainSync(() -> view.scrollTo(xPix, yPix));
        mActivityTestRule.waitForVisualStateCallback(view.getAwContents());
    }

    private void setMaxScrollOnMainSync(
            final ScrollTestContainerView testContainerView,
            final int maxScrollXPix,
            final int maxScrollYPix) {
        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(
                        () -> {
                            testContainerView.setMaxScrollX(maxScrollXPix);
                            testContainerView.setMaxScrollY(maxScrollYPix);
                        });
    }

    private boolean approxEqual(final int a, final int b) {
        return Math.abs(a - b) <= 2;
    }

    private boolean checkScrollOnMainSync(
            final ScrollTestContainerView testContainerView,
            final int scrollXPix,
            final int scrollYPix) {
        // Allow the scroll to be off by 2px, to account for non-integer
        // device pixel ratio devicse where scroll*Pix is rounded inaccurately.
        return ThreadUtils.runOnUiThreadBlocking(
                () ->
                        approxEqual(scrollXPix, testContainerView.getScrollX())
                                && approxEqual(scrollYPix, testContainerView.getScrollY()));
    }

    private int[] getScrollOnMainSync(final ScrollTestContainerView testContainerView) {
        final int[] scroll = new int[2];
        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(
                        () -> {
                            scroll[0] = testContainerView.getScrollX();
                            scroll[1] = testContainerView.getScrollY();
                        });
        return scroll;
    }

    private void assertScrollOnMainSync(
            final ScrollTestContainerView testContainerView,
            final int scrollXPix,
            final int scrollYPix) {
        int[] scrolled = getScrollOnMainSync(testContainerView);
        int scrolledXPix = scrolled[0];
        int scrolledYPix = scrolled[1];

        // Actual scrolling is done using this formula:
        // floor (scroll_offset_dip * max_offset) / max_scroll_offset_dip
        // where max_offset is calculated using a ceil operation.
        // This combination of ceiling and flooring can lead to a deviation from the test
        // calculation, which simply uses the more direct:
        // floor (scroll_offset_dip * dip_scale)
        //
        // While the math used in the functional code is correct (See crbug.com/261239), it can't
        // be verified down to the pixel in this test which doesn't have all internal values.
        // In non-rational cases, this can lead to a deviation of up to one pixel when using
        // the floor directly. To accomodate this scenario, the test allows a -1 px deviation.
        //
        // For example, imagine the following valid values:
        // scroll_offset_dip = 132
        // max_offset = 532
        // max_scroll_offset_dip = 399
        // dip_scale = 1.33125
        //
        // The functional code will return
        // floor (132 * 532 / 399) = 176
        // The test code will return
        // floor (132 * 1.33125) = 175
        //
        // For more information, see crbug.com/537343
        Assert.assertTrue(
                "Actual and expected x-scroll offsets do not match. Expected "
                        + scrollXPix
                        + ", actual "
                        + scrolledXPix,
                scrollXPix == scrolledXPix || scrollXPix == scrolledXPix - 1);
        Assert.assertTrue(
                "Actual and expected y-scroll offsets do not match. Expected "
                        + scrollYPix
                        + ", actual "
                        + scrolledYPix,
                scrollYPix == scrolledYPix || scrollYPix == scrolledYPix - 1);
    }

    private void assertScrollInJs(
            final AwContents awContents,
            final TestAwContentsClient contentsClient,
            final double xCss,
            final double yCss) {
        AwActivityTestRule.pollInstrumentationThread(
                () -> {
                    String x =
                            mActivityTestRule.executeJavaScriptAndWaitForResult(
                                    awContents, contentsClient, "window.scrollX");
                    String y =
                            mActivityTestRule.executeJavaScriptAndWaitForResult(
                                    awContents, contentsClient, "window.scrollY");

                    double scrollX = Double.parseDouble(x);
                    double scrollY = Double.parseDouble(y);

                    return Math.abs(xCss - scrollX) < EPSILON && Math.abs(yCss - scrollY) < EPSILON;
                });
    }

    private void loadTestPageAndWaitForFirstFrame(
            final ScrollTestContainerView testContainerView,
            final TestAwContentsClient contentsClient,
            final String onscrollObserverName,
            final String extraContent)
            throws Exception {
        final JavascriptEventObserver firstFrameObserver = new JavascriptEventObserver();
        final String firstFrameObserverName = "firstFrameObserver";
        AwActivityTestRule.enableJavaScriptOnUiThread(testContainerView.getAwContents());

        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(
                        () ->
                                firstFrameObserver.register(
                                        testContainerView.getWebContents(),
                                        firstFrameObserverName));

        final AwContents awContents = testContainerView.getAwContents();
        mActivityTestRule.loadDataSync(
                awContents,
                contentsClient.getOnPageFinishedHelper(),
                makeTestPage(onscrollObserverName, firstFrameObserverName, extraContent),
                "text/html",
                false);

        ThreadUtils.runOnUiThreadBlocking(
                () -> WebContentsUtils.simulateEndOfPaintHolding(awContents.getWebContents()));

        // We wait for "a couple" of frames for the active tree in CC to stabilize and for pending
        // tree activations to stop clobbering the root scroll layer's scroll offset. This wait
        // doesn't strictly guarantee that but there isn't a good alternative and this seems to
        // work fine.
        firstFrameObserver.waitForEvent(WAIT_TIMEOUT_MS);
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testUiScrollReflectedInJs() throws Throwable {
        final TestAwContentsClient contentsClient = new TestAwContentsClient();
        final ScrollTestContainerView testContainerView =
                (ScrollTestContainerView)
                        mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        AwActivityTestRule.enableJavaScriptOnUiThread(testContainerView.getAwContents());

        final double deviceDIPScale =
                GraphicsTestUtils.dipScaleForContext(testContainerView.getContext());

        final int targetScrollXCss = 233;
        final int targetScrollYCss = 322;
        final int targetScrollXPix = (int) Math.ceil(targetScrollXCss * deviceDIPScale);
        final int targetScrollYPix = (int) Math.ceil(targetScrollYCss * deviceDIPScale);
        final JavascriptEventObserver onscrollObserver = new JavascriptEventObserver();

        double expectedScrollXCss = targetScrollXCss;
        double expectedScrollYCss = targetScrollYCss;
        expectedScrollXCss = (double) targetScrollXPix / deviceDIPScale;
        expectedScrollYCss = (double) targetScrollYPix / deviceDIPScale;

        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(
                        () ->
                                onscrollObserver.register(
                                        testContainerView.getWebContents(), "onscrollObserver"));

        loadTestPageAndWaitForFirstFrame(testContainerView, contentsClient, "onscrollObserver", "");

        scrollToOnMainSync(testContainerView, targetScrollXPix, targetScrollYPix);

        onscrollObserver.waitForEvent(WAIT_TIMEOUT_MS);
        assertScrollInJs(
                testContainerView.getAwContents(),
                contentsClient,
                expectedScrollXCss,
                expectedScrollYCss);
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @SuppressLint("DefaultLocale")
    public void testJsScrollReflectedInUi() throws Throwable {
        final TestAwContentsClient contentsClient = new TestAwContentsClient();
        final ScrollTestContainerView testContainerView =
                (ScrollTestContainerView)
                        mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        AwActivityTestRule.enableJavaScriptOnUiThread(testContainerView.getAwContents());

        final double deviceDIPScale =
                GraphicsTestUtils.dipScaleForContext(testContainerView.getContext());
        final int targetScrollXCss = 132;
        final int targetScrollYCss = 243;
        final int targetScrollXPix = (int) Math.floor(targetScrollXCss * deviceDIPScale);
        final int targetScrollYPix = (int) Math.floor(targetScrollYCss * deviceDIPScale);

        mActivityTestRule.loadDataSync(
                testContainerView.getAwContents(),
                contentsClient.getOnPageFinishedHelper(),
                makeTestPage(null, null, ""),
                "text/html",
                false);

        final CallbackHelper onScrollToCallbackHelper =
                testContainerView.getOnScrollToCallbackHelper();
        final int scrollToCallCount = onScrollToCallbackHelper.getCallCount();
        mActivityTestRule.executeJavaScriptAndWaitForResult(
                testContainerView.getAwContents(),
                contentsClient,
                String.format("window.scrollTo(%d, %d);", targetScrollXCss, targetScrollYCss));
        onScrollToCallbackHelper.waitForCallback(scrollToCallCount);

        assertScrollOnMainSync(testContainerView, targetScrollXPix, targetScrollYPix);
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testJsScrollFromBody() throws Throwable {
        final TestAwContentsClient contentsClient = new TestAwContentsClient();
        final ScrollTestContainerView testContainerView =
                (ScrollTestContainerView)
                        mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        AwActivityTestRule.enableJavaScriptOnUiThread(testContainerView.getAwContents());

        final double deviceDIPScale =
                GraphicsTestUtils.dipScaleForContext(testContainerView.getContext());
        final int targetScrollXCss = 132;
        final int targetScrollYCss = 243;
        final int targetScrollXPix = (int) Math.floor(targetScrollXCss * deviceDIPScale);
        final int targetScrollYPix = (int) Math.floor(targetScrollYCss * deviceDIPScale);

        final String scrollFromBodyScript =
                "<script> "
                        + "  window.scrollTo("
                        + targetScrollXCss
                        + ", "
                        + targetScrollYCss
                        + "); "
                        + "</script> ";

        final CallbackHelper onScrollToCallbackHelper =
                testContainerView.getOnScrollToCallbackHelper();
        final int scrollToCallCount = onScrollToCallbackHelper.getCallCount();
        mActivityTestRule.loadDataAsync(
                testContainerView.getAwContents(),
                makeTestPage(null, null, scrollFromBodyScript),
                "text/html",
                false);
        onScrollToCallbackHelper.waitForCallback(scrollToCallCount);

        assertScrollOnMainSync(testContainerView, targetScrollXPix, targetScrollYPix);
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testJsScrollCanBeAlteredByUi() throws Throwable {
        final TestAwContentsClient contentsClient = new TestAwContentsClient();
        final ScrollTestContainerView testContainerView =
                (ScrollTestContainerView)
                        mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        AwActivityTestRule.enableJavaScriptOnUiThread(testContainerView.getAwContents());

        final double deviceDIPScale =
                GraphicsTestUtils.dipScaleForContext(testContainerView.getContext());
        final int targetScrollXCss = 132;
        final int targetScrollYCss = 243;

        final int maxScrollXCss = 101;
        final int maxScrollYCss = 201;
        final int maxScrollXPix = (int) Math.floor(maxScrollXCss * deviceDIPScale);
        final int maxScrollYPix = (int) Math.floor(maxScrollYCss * deviceDIPScale);

        mActivityTestRule.loadDataSync(
                testContainerView.getAwContents(),
                contentsClient.getOnPageFinishedHelper(),
                makeTestPage(null, null, ""),
                "text/html",
                false);

        setMaxScrollOnMainSync(testContainerView, maxScrollXPix, maxScrollYPix);

        final CallbackHelper onScrollToCallbackHelper =
                testContainerView.getOnScrollToCallbackHelper();
        final int scrollToCallCount = onScrollToCallbackHelper.getCallCount();
        mActivityTestRule.executeJavaScriptAndWaitForResult(
                testContainerView.getAwContents(),
                contentsClient,
                "window.scrollTo(" + targetScrollXCss + "," + targetScrollYCss + ")");
        onScrollToCallbackHelper.waitForCallback(scrollToCallCount);

        assertScrollOnMainSync(testContainerView, maxScrollXPix, maxScrollYPix);
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testTouchScrollCanBeAlteredByUi() throws Throwable {
        final TestAwContentsClient contentsClient = new TestAwContentsClient();
        final ScrollTestContainerView testContainerView =
                (ScrollTestContainerView)
                        mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        AwActivityTestRule.enableJavaScriptOnUiThread(testContainerView.getAwContents());

        final int dragSteps = 10;
        final int dragStepSize = 24;
        // Watch out when modifying - if the y or x delta aren't big enough vertical or horizontal
        // scroll snapping will kick in.
        final int targetScrollXPix = dragStepSize * dragSteps;
        final int targetScrollYPix = dragStepSize * dragSteps;

        final double deviceDIPScale =
                GraphicsTestUtils.dipScaleForContext(testContainerView.getContext());
        final int maxScrollXPix = 101;
        final int maxScrollYPix = 211;
        // Make sure we can't hit these values simply as a result of scrolling.
        Assert.assertNotEquals(0, maxScrollXPix % dragStepSize);
        Assert.assertNotEquals(0, maxScrollYPix % dragStepSize);
        double maxScrollXCss = maxScrollXPix / deviceDIPScale;
        double maxScrollYCss = maxScrollYPix / deviceDIPScale;

        setMaxScrollOnMainSync(testContainerView, maxScrollXPix, maxScrollYPix);

        loadTestPageAndWaitForFirstFrame(testContainerView, contentsClient, null, "");

        final CallbackHelper onScrollToCallbackHelper =
                testContainerView.getOnScrollToCallbackHelper();
        final int scrollToCallCount = onScrollToCallbackHelper.getCallCount();
        AwTestTouchUtils.dragCompleteView(
                testContainerView,
                0,
                -targetScrollXPix, // these need to be negative as we're scrolling down.
                0,
                -targetScrollYPix,
                dragSteps);

        for (int i = 1; i <= dragSteps; ++i) {
            onScrollToCallbackHelper.waitForCallback(scrollToCallCount, i);
            if (checkScrollOnMainSync(testContainerView, maxScrollXPix, maxScrollYPix)) break;
        }

        assertScrollOnMainSync(testContainerView, maxScrollXPix, maxScrollYPix);
        assertScrollInJs(
                testContainerView.getAwContents(), contentsClient, maxScrollXCss, maxScrollYCss);
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testOverScrollX() throws Throwable {
        final TestAwContentsClient contentsClient = new TestAwContentsClient();
        final ScrollTestContainerView testContainerView =
                (ScrollTestContainerView)
                        mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        final OverScrollByCallbackHelper overScrollByCallbackHelper =
                testContainerView.getOverScrollByCallbackHelper();
        AwActivityTestRule.enableJavaScriptOnUiThread(testContainerView.getAwContents());

        final int overScrollDeltaX = 30;
        final int oneStep = 1;

        loadTestPageAndWaitForFirstFrame(testContainerView, contentsClient, null, "");

        // Scroll separately in different dimensions because of vertical/horizontal scroll
        // snap.
        final int overScrollCallCount = overScrollByCallbackHelper.getCallCount();
        AwTestTouchUtils.dragCompleteView(testContainerView, 0, overScrollDeltaX, 0, 0, oneStep);
        overScrollByCallbackHelper.waitForCallback(overScrollCallCount);
        // Unfortunately the gesture detector seems to 'eat' some number of pixels. For now
        // checking that the value is < 0 (overscroll is reported as negative values) will have to
        // do.
        Assert.assertTrue(0 > overScrollByCallbackHelper.getDeltaX());
        Assert.assertEquals(0, overScrollByCallbackHelper.getDeltaY());

        assertScrollOnMainSync(testContainerView, 0, 0);
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testOverScrollY() throws Throwable {
        final TestAwContentsClient contentsClient = new TestAwContentsClient();
        final ScrollTestContainerView testContainerView =
                (ScrollTestContainerView)
                        mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        final OverScrollByCallbackHelper overScrollByCallbackHelper =
                testContainerView.getOverScrollByCallbackHelper();
        AwActivityTestRule.enableJavaScriptOnUiThread(testContainerView.getAwContents());

        final int overScrollDeltaY = 30;
        final int oneStep = 1;

        loadTestPageAndWaitForFirstFrame(testContainerView, contentsClient, null, "");

        int overScrollCallCount = overScrollByCallbackHelper.getCallCount();
        AwTestTouchUtils.dragCompleteView(testContainerView, 0, 0, 0, overScrollDeltaY, oneStep);
        overScrollByCallbackHelper.waitForCallback(overScrollCallCount);
        Assert.assertEquals(0, overScrollByCallbackHelper.getDeltaX());
        Assert.assertTrue(0 > overScrollByCallbackHelper.getDeltaY());

        assertScrollOnMainSync(testContainerView, 0, 0);
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @DisabledTest(message = "https://crbug.com/1147838")
    public void testFlingScroll() throws Throwable {
        final TestAwContentsClient contentsClient = new TestAwContentsClient();
        final ScrollTestContainerView testContainerView =
                (ScrollTestContainerView)
                        mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        AwActivityTestRule.enableJavaScriptOnUiThread(testContainerView.getAwContents());

        loadTestPageAndWaitForFirstFrame(testContainerView, contentsClient, null, "");

        assertScrollOnMainSync(testContainerView, 0, 0);

        final CallbackHelper onScrollToCallbackHelper =
                testContainerView.getOnScrollToCallbackHelper();
        final int scrollToCallCount = onScrollToCallbackHelper.getCallCount();

        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(() -> testContainerView.getAwContents().flingScroll(1000, 1000));

        onScrollToCallbackHelper.waitForCallback(scrollToCallCount);

        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(
                        () -> {
                            Assert.assertTrue(testContainerView.getScrollX() > 0);
                            Assert.assertTrue(testContainerView.getScrollY() > 0);
                        });
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @DisabledTest(message = "https://crbug.com/813837")
    public void testFlingScrollOnPopup() throws Throwable {
        final TestAwContentsClient parentContentsClient = new TestAwContentsClient();
        final ScrollTestContainerView parentContainerView =
                (ScrollTestContainerView)
                        mActivityTestRule.createAwTestContainerViewOnMainSync(parentContentsClient);
        final AwContents parentContents = parentContainerView.getAwContents();
        AwActivityTestRule.enableJavaScriptOnUiThread(parentContents);

        final String popupPath = "/popup.html";
        final String parentPageHtml =
                CommonResources.makeHtmlPageFrom(
                        "",
                        "<script>"
                                + "function tryOpenWindow() {"
                                + "  var newWindow = window.open('"
                                + popupPath
                                + "');"
                                + "}</script> <h1>Parent</h1>");

        final String popupPageHtml =
                CommonResources.makeHtmlPageFrom(
                        "<title>" + "Popup Window" + "</title>", "This is a popup window");

        mActivityTestRule.triggerPopup(
                parentContents,
                parentContentsClient,
                mWebServer,
                parentPageHtml,
                popupPageHtml,
                popupPath,
                "tryOpenWindow()");
        final PopupInfo popupInfo = mActivityTestRule.connectPendingPopup(parentContents);
        Assert.assertEquals(
                "Popup Window", mActivityTestRule.getTitleOnUiThread(popupInfo.popupContents));

        final ScrollTestContainerView testContainerView =
                (ScrollTestContainerView) popupInfo.popupContainerView;
        AwActivityTestRule.enableJavaScriptOnUiThread(testContainerView.getAwContents());
        loadTestPageAndWaitForFirstFrame(
                testContainerView, popupInfo.popupContentsClient, null, "");

        assertScrollOnMainSync(testContainerView, 0, 0);

        final CallbackHelper onScrollToCallbackHelper =
                testContainerView.getOnScrollToCallbackHelper();
        final int scrollToCallCount = onScrollToCallbackHelper.getCallCount();

        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(() -> testContainerView.getAwContents().flingScroll(1000, 1000));

        onScrollToCallbackHelper.waitForCallback(scrollToCallCount);

        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(
                        () -> {
                            Assert.assertTrue(testContainerView.getScrollX() > 0);
                            Assert.assertTrue(testContainerView.getScrollY() > 0);
                        });
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testPageDown() throws Throwable {
        final TestAwContentsClient contentsClient = new TestAwContentsClient();
        final ScrollTestContainerView testContainerView =
                (ScrollTestContainerView)
                        mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        AwActivityTestRule.enableJavaScriptOnUiThread(testContainerView.getAwContents());

        loadTestPageAndWaitForFirstFrame(testContainerView, contentsClient, null, "");

        assertScrollOnMainSync(testContainerView, 0, 0);

        final int maxScrollYPix =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                (testContainerView
                                                .getAwContents()
                                                .getViewMethods()
                                                .computeVerticalScrollRange()
                                        - testContainerView.getHeight()));

        final CallbackHelper onScrollToCallbackHelper =
                testContainerView.getOnScrollToCallbackHelper();
        final int scrollToCallCount = onScrollToCallbackHelper.getCallCount();

        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(() -> testContainerView.getAwContents().pageDown(true));

        // Wait for the animation to hit the bottom of the page.
        for (int i = 1; ; ++i) {
            onScrollToCallbackHelper.waitForCallback(scrollToCallCount, i);
            if (checkScrollOnMainSync(testContainerView, 0, maxScrollYPix)) break;
        }
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testPageUp() throws Throwable {
        final TestAwContentsClient contentsClient = new TestAwContentsClient();
        final ScrollTestContainerView testContainerView =
                (ScrollTestContainerView)
                        mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        AwActivityTestRule.enableJavaScriptOnUiThread(testContainerView.getAwContents());

        final double deviceDIPScale =
                GraphicsTestUtils.dipScaleForContext(testContainerView.getContext());
        final int targetScrollYCss = 243;
        final int targetScrollYPix = (int) Math.ceil(targetScrollYCss * deviceDIPScale);

        loadTestPageAndWaitForFirstFrame(testContainerView, contentsClient, null, "");

        assertScrollOnMainSync(testContainerView, 0, 0);

        scrollToOnMainSync(testContainerView, 0, targetScrollYPix);

        final CallbackHelper onScrollToCallbackHelper =
                testContainerView.getOnScrollToCallbackHelper();
        final int scrollToCallCount = onScrollToCallbackHelper.getCallCount();

        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(() -> testContainerView.getAwContents().pageUp(true));

        // Wait for the animation to hit the bottom of the page.
        for (int i = 1; ; ++i) {
            onScrollToCallbackHelper.waitForCallback(scrollToCallCount, i);
            if (checkScrollOnMainSync(testContainerView, 0, 0)) break;
        }
    }

    private static class TestGestureStateListener extends GestureStateListener {
        private final CallbackHelper mOnScrollUpdateGestureConsumedHelper = new CallbackHelper();

        public CallbackHelper getOnScrollUpdateGestureConsumedHelper() {
            return mOnScrollUpdateGestureConsumedHelper;
        }

        @Override
        public void onPinchStarted() {}

        @Override
        public void onPinchEnded() {}

        @Override
        public void onFlingStartGesture(
                int scrollOffsetY, int scrollExtentY, boolean isDirectionUp) {}

        @Override
        public void onScrollUpdateGestureConsumed() {
            mOnScrollUpdateGestureConsumedHelper.notifyCalled();
        }
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testTouchScrollingConsumesScrollByGesture() throws Throwable {
        final TestAwContentsClient contentsClient = new TestAwContentsClient();
        final ScrollTestContainerView testContainerView =
                (ScrollTestContainerView)
                        mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        final TestGestureStateListener testGestureStateListener = new TestGestureStateListener();
        AwActivityTestRule.enableJavaScriptOnUiThread(testContainerView.getAwContents());

        final int dragSteps = 10;
        final int dragStepSize = 24;
        // Watch out when modifying - if the y or x delta aren't big enough vertical or horizontal
        // scroll snapping will kick in.
        final int targetScrollXPix = dragStepSize * dragSteps;
        final int targetScrollYPix = dragStepSize * dragSteps;

        loadTestPageAndWaitForFirstFrame(
                testContainerView,
                contentsClient,
                null,
                """
                <div>
                    <div style="width:10000px; height: 10000px;"> force scrolling </div>
                </div>
                """);

        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(
                        () ->
                                GestureListenerManager.fromWebContents(
                                                testContainerView.getWebContents())
                                        .addListener(testGestureStateListener));
        final CallbackHelper onScrollUpdateGestureConsumedHelper =
                testGestureStateListener.getOnScrollUpdateGestureConsumedHelper();

        final int callCount = onScrollUpdateGestureConsumedHelper.getCallCount();
        AwTestTouchUtils.dragCompleteView(
                testContainerView,
                0,
                -targetScrollXPix, // these need to be negative as we're scrolling down.
                0,
                -targetScrollYPix,
                dragSteps);
        onScrollUpdateGestureConsumedHelper.waitForCallback(callCount);
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testPinchZoomUpdatesScrollRangeSynchronously() throws Throwable {
        final TestAwContentsClient contentsClient = new TestAwContentsClient();
        final ScrollTestContainerView testContainerView =
                (ScrollTestContainerView)
                        mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        final AwContents awContents = testContainerView.getAwContents();
        AwActivityTestRule.enableJavaScriptOnUiThread(awContents);

        loadTestPageAndWaitForFirstFrame(testContainerView, contentsClient, null, "");

        // Containers to execute asserts on the test thread
        final AtomicBoolean canZoomIn = new AtomicBoolean(false);
        final AtomicReference<Float> atomicOldScale = new AtomicReference<>();
        final AtomicReference<Float> atomicNewScale = new AtomicReference<>();
        final AtomicInteger atomicOldScrollRange = new AtomicInteger();
        final AtomicInteger atomicNewScrollRange = new AtomicInteger();
        final AtomicInteger atomicContentHeight = new AtomicInteger();
        final AtomicInteger atomicOldContentHeightApproximation = new AtomicInteger();
        final AtomicInteger atomicNewContentHeightApproximation = new AtomicInteger();
        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(
                        () -> {
                            canZoomIn.set(awContents.canZoomIn());

                            int oldScrollRange =
                                    awContents.getViewMethods().computeVerticalScrollRange()
                                            - testContainerView.getHeight();
                            float oldScale = awContents.getScale();
                            double oldHeight =
                                    Math.ceil(
                                            awContents.getViewMethods().computeVerticalScrollRange()
                                                    / oldScale);
                            atomicOldContentHeightApproximation.set((int) oldHeight);

                            awContents.zoomIn();

                            int newScrollRange =
                                    awContents.getViewMethods().computeVerticalScrollRange()
                                            - testContainerView.getHeight();
                            float newScale = awContents.getScale();

                            double newHeight =
                                    Math.ceil(
                                            awContents.getViewMethods().computeVerticalScrollRange()
                                                    / newScale);
                            atomicNewContentHeightApproximation.set((int) newHeight);

                            atomicOldScale.set(oldScale);
                            atomicNewScale.set(newScale);
                            atomicOldScrollRange.set(oldScrollRange);
                            atomicNewScrollRange.set(newScrollRange);
                            atomicContentHeight.set(awContents.getContentHeightCss());
                        });
        Assert.assertTrue(canZoomIn.get());
        Assert.assertTrue(
                String.format(
                        Locale.ENGLISH,
                        "Scale range should increase after zoom (%f) > (%f)",
                        atomicNewScale.get(),
                        atomicOldScale.get()),
                atomicNewScale.get() > atomicOldScale.get());
        Assert.assertTrue(
                String.format(
                        Locale.ENGLISH,
                        "Scroll range should increase after zoom (%d) > (%d)",
                        atomicNewScrollRange.get(),
                        atomicOldScrollRange.get()),
                atomicNewScrollRange.get() > atomicOldScrollRange.get());
        Assert.assertTrue(
                String.format(
                        Locale.ENGLISH,
                        "Old content height should be close (%d) ~= (%d)",
                        atomicContentHeight.get(),
                        atomicOldContentHeightApproximation.get()),
                Math.abs(atomicContentHeight.get() - atomicOldContentHeightApproximation.get())
                        <= 1);
        Assert.assertTrue(
                String.format(
                        Locale.ENGLISH,
                        "New content height should be close (%d) ~= (%d)",
                        atomicContentHeight.get(),
                        atomicNewContentHeightApproximation.get()),
                Math.abs(atomicContentHeight.get() - atomicNewContentHeightApproximation.get())
                        <= 1);
    }

    @Test
    @SmallTest
    @Feature("AndroidWebView")
    public void testScrollOffsetAfterCapturePicture() throws Throwable {
        final TestAwContentsClient contentsClient = new TestAwContentsClient();
        final ScrollTestContainerView testContainerView =
                (ScrollTestContainerView)
                        mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        AwActivityTestRule.enableJavaScriptOnUiThread(testContainerView.getAwContents());

        final int targetScrollYPix = 322;

        loadTestPageAndWaitForFirstFrame(testContainerView, contentsClient, null, "");

        assertScrollOnMainSync(testContainerView, 0, 0);

        scrollToOnMainSync(testContainerView, 0, targetScrollYPix);

        final int scrolledYPix =
                ThreadUtils.runOnUiThreadBlocking(() -> testContainerView.getScrollY());

        Assert.assertTrue(scrolledYPix > 0);

        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(() -> testContainerView.getAwContents().capturePicture());

        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(
                        () -> Assert.assertEquals(testContainerView.getScrollY(), scrolledYPix));
    }

    // Regression test for crbug.com/1299753.
    @Test
    @SmallTest
    @Feature("AndroidWebView")
    public void testCanTouchScrollYWithRecordFullDocument() throws Throwable {
        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(
                        () -> {
                            AwContentsStatics.setRecordFullDocument(true);
                        });

        final TestAwContentsClient contentsClient = new TestAwContentsClient();
        final ScrollTestContainerView testContainerView =
                (ScrollTestContainerView)
                        mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        AwActivityTestRule.enableJavaScriptOnUiThread(testContainerView.getAwContents());

        // Load page.
        loadTestPageAndWaitForFirstFrame(testContainerView, contentsClient, null, "");

        // Check page loaded at scroll offset 0.
        {
            int[] scroll = getScrollOnMainSync(testContainerView);
            Assert.assertEquals(0, scroll[1]);
        }

        // Drag scroll.
        final int dragSteps = 10;
        final int dragStepSize = 24;
        final int targetScrollYPix = dragStepSize * dragSteps;
        AwTestTouchUtils.dragCompleteView(testContainerView, 0, 0, 0, -targetScrollYPix, dragSteps);

        // Poll until scroll on UI is bigger than 0.
        AwActivityTestRule.pollInstrumentationThread(
                () -> {
                    int[] scroll = getScrollOnMainSync(testContainerView);
                    return scroll[1] > 0;
                });
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    // Test drags are sent at once, so latency compensation could drop their scroll updates.
    @CommandLineFlags.Add({"disable-features=CompensateGestureScrollUpdateLatency"})
    public void testAsyncScroll_dragRenders() throws Throwable {
        TestAwContentsClient contentsClient = new TestAwContentsClient();
        ScrollTestContainerView view = createAsyncScrollTestView(contentsClient);

        dragDown(view, ASYNC_SCROLL_DRAG_DISTANCE_PX);

        CriteriaHelper.pollUiThread(
                () -> view.getScrollY() > 0, "Drag didn't scroll the container view");
        // Times out and fails if no frame is drawn after the drag.
        mActivityTestRule.waitForVisualStateCallback(view.getAwContents());
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add({
        "disable-features=WebViewAsyncScrolling,CompensateGestureScrollUpdateLatency"
    })
    public void testAsyncScroll_dragRendersWithKillSwitch() throws Throwable {
        TestAwContentsClient contentsClient = new TestAwContentsClient();
        ScrollTestContainerView view = createAsyncScrollTestView(contentsClient);

        dragDown(view, ASYNC_SCROLL_DRAG_DISTANCE_PX);

        CriteriaHelper.pollUiThread(
                () -> view.getScrollY() > 0, "Drag didn't scroll the container view");
        // Times out and fails if no frame is drawn after the drag.
        mActivityTestRule.waitForVisualStateCallback(view.getAwContents());
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testAsyncScroll_flingProgresses() throws Throwable {
        TestAwContentsClient contentsClient = new TestAwContentsClient();
        ScrollTestContainerView view = createAsyncScrollTestView(contentsClient);
        AwContents awContents = view.getAwContents();
        int flingVelocityPxPerSec = 2000;

        ThreadUtils.runOnUiThreadBlocking(() -> awContents.flingScroll(0, flingVelocityPxPerSec));
        CriteriaHelper.pollUiThread(() -> view.getScrollY() > 0);
        CriteriaHelper.pollInstrumentationThread(
                () -> getPageScrollY(awContents, contentsClient) > 0);
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add({"disable-features=CompensateGestureScrollUpdateLatency"})
    public void testAsyncScroll_dragIntoBottomEdgeKeepsScrollPosition() throws Throwable {
        // Regression check: dragging past the bottom edge in async mode must not snap scrollY back.
        TestAwContentsClient contentsClient = new TestAwContentsClient();
        ScrollTestContainerView view = createAsyncScrollTestView(contentsClient);
        AwContents awContents = view.getAwContents();

        // Read v.getScrollY() directly; the callback's scrollY also receives drawn frame offsets.
        LinkedBlockingQueue<Integer> scrollOffsets = new LinkedBlockingQueue<>();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        view.setOnScrollChangeListener(
                                (v, _, _, _, _) -> scrollOffsets.add(v.getScrollY())));

        String maxScrollY = "(document.documentElement.scrollHeight - window.innerHeight)";
        int viewHeight = ThreadUtils.runOnUiThreadBlocking(view::getHeight);
        float touchX = 50;
        float edgeMarginPx = 50;
        int dragSteps = 30;
        int dragStepPx = 60;

        // Start 300 CSS px above the bottom edge (several drag steps away) and offset by 6 CSS px
        // per pass so consecutive runs cross the bottom edge at different fractions of a drag step.
        int[] distancesFromBottomCssPx = new int[] {300, 306, 312, 318};
        for (int distanceCssPx : distancesFromBottomCssPx) {
            mActivityTestRule.executeJavaScriptAndWaitForResult(
                    awContents,
                    contentsClient,
                    "window.scrollTo(0, " + maxScrollY + " - " + distanceCssPx + ")");
            int startScrollY = waitForContainerViewScrollY(view, contentsClient);
            // Drop offsets from the scrollTo() above so only this drag's offsets are checked.
            scrollOffsets.clear();

            float startY = Math.min(1000, viewHeight - edgeMarginPx);
            dragUpWithoutFling(view, touchX, startY, dragSteps, dragStepPx);

            String atBottom = "window.scrollY > " + maxScrollY + " - " + ASYNC_SCROLL_TOLERANCE_PX;
            CriteriaHelper.pollInstrumentationThread(
                    () ->
                            Boolean.parseBoolean(
                                    mActivityTestRule.executeJavaScriptAndWaitForResult(
                                            awContents, contentsClient, atBottom)));
            // Wait two frames to ensure late overscroll acks do not pull the page back.
            mActivityTestRule.waitForVisualStateCallback(awContents);
            mActivityTestRule.waitForVisualStateCallback(awContents);
            Assert.assertEquals(
                    "true",
                    mActivityTestRule.executeJavaScriptAndWaitForResult(
                            awContents, contentsClient, atBottom));
            int endScrollY = waitForContainerViewScrollY(view, contentsClient);

            // Verify the container View's scroll offset progressed monotonically downward
            // throughout the drag (never snapped backward when overscrolling at the bottom edge)
            // and ended at the final settled scroll position.
            List<Integer> dragScrollOffsets = new ArrayList<>();
            scrollOffsets.drainTo(dragScrollOffsets);
            int previousScrollY = startScrollY;
            for (int scrollY : dragScrollOffsets) {
                Assert.assertTrue(
                        "Scrolled back from " + previousScrollY + " to " + scrollY,
                        scrollY >= previousScrollY);
                previousScrollY = scrollY;
            }
            Assert.assertEquals(endScrollY, previousScrollY);
        }
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testAsyncScroll_pageDownScrollsFromCurrentPosition() throws Throwable {
        // pageDown() reads the container View's scrollY, so it must start from the async offset.
        TestAwContentsClient contentsClient = new TestAwContentsClient();
        ScrollTestContainerView view = createAsyncScrollTestView(contentsClient);
        AwContents awContents = view.getAwContents();

        mActivityTestRule.executeJavaScriptAndWaitForResult(
                awContents,
                contentsClient,
                "window.scrollTo(0, " + ASYNC_MID_PAGE_SCROLL_CSS_PX + ")");
        int scrollY = waitForContainerViewScrollY(view, contentsClient);

        Assert.assertTrue(
                ThreadUtils.runOnUiThreadBlocking(() -> awContents.pageDown(/* bottom= */ false)));
        CriteriaHelper.pollInstrumentationThread(
                () ->
                        getPageScrollY(awContents, contentsClient)
                                > scrollY + ASYNC_SCROLL_TOLERANCE_PX);
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add({"disable-features=CompensateGestureScrollUpdateLatency"})
    public void testAsyncScroll_enablingSynchronousScrollingKeepsScrollPosition() throws Throwable {
        TestAwContentsClient contentsClient = new TestAwContentsClient();
        ScrollTestContainerView view = createAsyncScrollTestView(contentsClient);
        AwContents awContents = view.getAwContents();

        mActivityTestRule.executeJavaScriptAndWaitForResult(
                awContents,
                contentsClient,
                "window.scrollTo(0, " + ASYNC_MID_PAGE_SCROLL_CSS_PX + ")");
        int scrollY = waitForContainerViewScrollY(view, contentsClient);
        Assert.assertTrue(scrollY > 0);

        ThreadUtils.runOnUiThreadBlocking(() -> awContents.setAsyncScrollingEnabled(false));
        mActivityTestRule.waitForVisualStateCallback(awContents);
        Assert.assertEquals(
                scrollY, getPageScrollY(awContents, contentsClient), ASYNC_SCROLL_TOLERANCE_PX);
        Assert.assertEquals(scrollY, (int) ThreadUtils.runOnUiThreadBlocking(view::getScrollY));

        dragDown(view, ASYNC_SCROLL_DRAG_DISTANCE_PX);
        CriteriaHelper.pollInstrumentationThread(
                () ->
                        getPageScrollY(awContents, contentsClient)
                                > scrollY + ASYNC_SCROLL_TOLERANCE_PX);
        Assert.assertTrue(waitForContainerViewScrollY(view, contentsClient) > scrollY);
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testAsyncScroll_scrollToDuringFlingKeepsPositionInSync() throws Throwable {
        // Verify programmatic scrollTo() mid-fling isn't overwritten by late async fling updates.
        TestAwContentsClient contentsClient = new TestAwContentsClient();
        ScrollTestContainerView view = createAsyncScrollTestView(contentsClient);
        AwContents awContents = view.getAwContents();
        int flingVelocityPxPerSec = 6000;
        int flingStartedScrollY = 100;
        long settlePollIntervalMs = 200; // Two equal reads 200 ms apart confirm settle.

        int targetScrollY = getMaxScrollY(awContents, contentsClient) / 2;
        Assert.assertTrue(targetScrollY > flingStartedScrollY);

        ThreadUtils.runOnUiThreadBlocking(() -> awContents.flingScroll(0, flingVelocityPxPerSec));
        CriteriaHelper.pollUiThread(() -> view.getScrollY() > flingStartedScrollY);
        ThreadUtils.runOnUiThreadBlocking(() -> view.scrollTo(0, targetScrollY));

        // Starts below any scroll offset so the first poll can't look settled.
        AtomicInteger lastScrollY = new AtomicInteger(-1);
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    int pageScrollY = getPageScrollY(awContents, contentsClient);
                    int previousScrollY = lastScrollY.getAndSet(pageScrollY);
                    return pageScrollY >= targetScrollY - ASYNC_SCROLL_TOLERANCE_PX
                            && pageScrollY == previousScrollY;
                },
                CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL,
                settlePollIntervalMs);
        int containerViewScrollY = waitForContainerViewScrollY(view, contentsClient);
        Assert.assertTrue(containerViewScrollY >= targetScrollY - ASYNC_SCROLL_TOLERANCE_PX);
        Assert.assertEquals(
                getPageScrollY(awContents, contentsClient),
                containerViewScrollY,
                ASYNC_SCROLL_TOLERANCE_PX);
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testAsyncScroll_scrollToAfterIdlePersistsOnSwitchToSync() throws Throwable {
        // Verify a prior async BeginFrame response does not clobber a later programmatic scrollTo()
        // when drained on mode switch or the next BeginFrame.
        TestAwContentsClient contentsClient = new TestAwContentsClient();
        ScrollTestContainerView view = createAsyncScrollTestView(contentsClient);
        AwContents awContents = view.getAwContents();
        // Trigger a one-off async BeginFrame at scrollY == 0 and wait for the frame to settle.
        mActivityTestRule.executeJavaScriptAndWaitForResult(
                awContents, contentsClient, "document.body.style.opacity = '0.99'");
        mActivityTestRule.waitForVisualStateCallback(awContents);
        int targetScrollY = getMaxScrollY(awContents, contentsClient) / 2;
        Assert.assertTrue(targetScrollY > ASYNC_SCROLL_TOLERANCE_PX);

        int scrollAfterSwitch =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            view.scrollTo(0, targetScrollY);
                            awContents.setAsyncScrollingEnabled(false);
                            return view.getScrollY();
                        });
        Assert.assertEquals(targetScrollY, scrollAfterSwitch, ASYNC_SCROLL_TOLERANCE_PX);
        mActivityTestRule.waitForVisualStateCallback(awContents);

        Assert.assertEquals(
                targetScrollY,
                ThreadUtils.runOnUiThreadBlocking(view::getScrollY),
                ASYNC_SCROLL_TOLERANCE_PX);
        Assert.assertEquals(
                targetScrollY,
                getPageScrollY(awContents, contentsClient),
                ASYNC_SCROLL_TOLERANCE_PX);
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @DisabledTest(message = "https://crbug.com/598865720")
    public void testAsyncScroll_reportsScrollVelocityDuringFling() throws Throwable {
        // Verify scroll velocity stays populated in async mode even when UpdateState updates
        // root_scroll_offset_ before the previous BeginFrame response is drained.
        TestAwContentsClient contentsClient = new TestAwContentsClient();
        ScrollTestContainerView view = createAsyncScrollTestView(contentsClient);
        AwContents awContents = view.getAwContents();
        int flingVelocityPxPerSec = 6000;
        int minPositiveVelocityFrames = 3;
        CountDownLatch positiveVelocityFrames = new CountDownLatch(minPositiveVelocityFrames);
        ViewTreeObserver.OnPreDrawListener preDrawListener =
                () -> {
                    if (awContents.getVelocityInPixelsPerSecondForTesting() > 0f) {
                        positiveVelocityFrames.countDown();
                    }
                    return true;
                };
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    view.getViewTreeObserver().addOnPreDrawListener(preDrawListener);
                    awContents.flingScroll(0, flingVelocityPxPerSec);
                });

        try {
            Assert.assertTrue(
                    positiveVelocityFrames.await(WAIT_TIMEOUT_MS, TimeUnit.MILLISECONDS));
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> view.getViewTreeObserver().removeOnPreDrawListener(preDrawListener));
        }
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testAsyncScroll_scrollOffsetAfterCapturePicture() throws Throwable {
        // Verify software draws (DemandDrawSw via capturePicture) preserve the async scroll offset.
        TestAwContentsClient contentsClient = new TestAwContentsClient();
        ScrollTestContainerView view = createAsyncScrollTestView(contentsClient);
        AwContents awContents = view.getAwContents();
        int targetScrollYPix = 322;

        scrollToOnMainSync(view, 0, targetScrollYPix);
        int scrolledYPix = waitForContainerViewScrollY(view, contentsClient);
        Assert.assertTrue(scrolledYPix > 0);

        ThreadUtils.runOnUiThreadBlocking(awContents::capturePicture);

        Assert.assertEquals(
                scrolledYPix,
                ThreadUtils.runOnUiThreadBlocking(view::getScrollY),
                ASYNC_SCROLL_TOLERANCE_PX);
        Assert.assertEquals(
                scrolledYPix,
                getPageScrollY(awContents, contentsClient),
                ASYNC_SCROLL_TOLERANCE_PX);
    }

    private ScrollTestContainerView createAsyncScrollTestView(TestAwContentsClient contentsClient)
            throws Exception {
        ScrollTestContainerView view =
                (ScrollTestContainerView)
                        mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        loadTestPageAndWaitForFirstFrame(view, contentsClient, null, "");
        ThreadUtils.runOnUiThreadBlocking(
                () -> view.getAwContents().setAsyncScrollingEnabled(true));
        return view;
    }

    private static void dragDown(ScrollTestContainerView view, int distancePx) {
        AwTestTouchUtils.dragCompleteView(
                view,
                /* fromX= */ 0,
                /* toX= */ 0,
                /* fromY= */ 0,
                /* toY= */ -distancePx,
                /* stepCount= */ 10);
    }

    // Drags up at ~60 Hz, then pauses before lifting so the drag doesn't fling.
    private static void dragUpWithoutFling(
            ScrollTestContainerView view, float x, float startY, int steps, int stepPx) {
        long frameIntervalMs = 16; // ~60 Hz frame pacing.
        long pauseBeforeUpMs = 100; // Pause long enough to avoid triggering a fling.
        long downTime = SystemClock.uptimeMillis();
        float y = startY;
        dispatchTouchEventOnUiThread(view, downTime, MotionEvent.ACTION_DOWN, x, y);
        for (int i = 0; i < steps; i++) {
            y -= stepPx;
            dispatchTouchEventOnUiThread(view, downTime, MotionEvent.ACTION_MOVE, x, y);
            SystemClock.sleep(frameIntervalMs);
        }
        SystemClock.sleep(pauseBeforeUpMs);
        dispatchTouchEventOnUiThread(view, downTime, MotionEvent.ACTION_MOVE, x, y);
        dispatchTouchEventOnUiThread(view, downTime, MotionEvent.ACTION_UP, x, y);
    }

    private static void dispatchTouchEventOnUiThread(
            ScrollTestContainerView view, long downTime, int action, float x, float y) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    MotionEvent event =
                            MotionEvent.obtain(
                                    downTime,
                                    SystemClock.uptimeMillis(),
                                    action,
                                    x,
                                    y,
                                    /* metaState= */ 0);
                    view.dispatchTouchEvent(event);
                    event.recycle();
                });
    }

    private int getPageScrollY(AwContents awContents, TestAwContentsClient contentsClient)
            throws Exception {
        return Integer.parseInt(
                mActivityTestRule.executeJavaScriptAndWaitForResult(
                        awContents,
                        contentsClient,
                        "Math.round(window.scrollY * window.devicePixelRatio)"));
    }

    private int getMaxScrollY(AwContents awContents, TestAwContentsClient contentsClient)
            throws Exception {
        return Integer.parseInt(
                mActivityTestRule.executeJavaScriptAndWaitForResult(
                        awContents,
                        contentsClient,
                        "Math.round((document.documentElement.scrollHeight - window.innerHeight)"
                                + " * window.devicePixelRatio)"));
    }

    private int waitForContainerViewScrollY(
            ScrollTestContainerView view, TestAwContentsClient contentsClient) {
        AwContents awContents = view.getAwContents();
        AtomicInteger containerViewScrollY = new AtomicInteger();
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    int pageScrollY = getPageScrollY(awContents, contentsClient);
                    int scrollY = ThreadUtils.runOnUiThreadBlocking(view::getScrollY);
                    containerViewScrollY.set(scrollY);
                    return Math.abs(scrollY - pageScrollY) <= ASYNC_SCROLL_TOLERANCE_PX;
                });
        return containerViewScrollY.get();
    }
}
