// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.test;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Picture;
import android.graphics.Rect;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.accessibility.AccessibilityNodeProvider;

import androidx.test.filters.MediumTest;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.Parameterized;
import org.junit.runners.Parameterized.UseParametersRunnerFactory;

import org.chromium.android_webview.AwContents;
import org.chromium.android_webview.PopupTouchHandleDrawable;
import org.chromium.android_webview.test.util.GraphicsTestUtils;
import org.chromium.android_webview.test.util.JSUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Feature;
import org.chromium.content_public.browser.test.util.DOMUtils;
import org.chromium.net.test.util.TestWebServer;
import org.chromium.ui.accessibility.AccessibilityStateTestHelper;
import org.chromium.ui.base.DeviceFormFactor;

import java.util.Arrays;
import java.util.Locale;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * End-to-end smoke tests for {@link AwContents#setTopInsets}. Controller state rules are covered in
 * {@code AwTopInsetsControllerTest}.
 */
@RunWith(Parameterized.class)
@UseParametersRunnerFactory(AwJUnit4ClassRunnerWithParameters.Factory.class)
@DoNotBatch(reason = "The hardware readbacks fail when the tests share an activity.")
public class AwTopInsetsTest extends AwParameterizedTest {
    private static final int PAGE_COLOR = Color.rgb(0, 0, 255);
    private static final int BAND_COLOR = Color.rgb(0, 255, 0);
    private static final int REST_COLOR = Color.rgb(255, 0, 0);
    private static final int FOOTER_COLOR = Color.rgb(255, 0, 255);
    private static final int CANVAS_COLOR = Color.rgb(255, 255, 0);
    private static final int ROW_TOLERANCE = 2;

    // Fractions of the view height chosen so the top quadrants stay under the bar (at both full
    // and part-way heights) while the bottom quadrants sample the band when fully shown and the
    // rest of the page when moved part-way.
    private static final float MAX_INSET_FRACTION = 0.5f;
    private static final float PART_WAY_INSET_FRACTION = 5f / 16f;
    private static final float BAND_HEIGHT_FRACTION = 3f / 8f;
    private static final float FOOTER_HEIGHT_FRACTION = 1f / 8f;
    private static final int REST_HEIGHT_MULTIPLIER = 2;

    @Rule public AwActivityTestRule mActivityTestRule;

    private FullScreenVideoTestAwContentsClient mContentsClient;
    private AwTestContainerView mTestView;
    private AwContents mAwContents;
    private float mDipScale;
    private int mViewHeight;
    private int mMaxInset;
    private int mPartWayInset;
    private int mBandHeightPx;
    private int mFooterHeightPx;
    private int mLayoutInset;

    public AwTopInsetsTest(AwSettingsMutation param) {
        mActivityTestRule = new AwActivityTestRule(param.getMutation());
    }

    @Before
    public void setUp() throws Throwable {
        mContentsClient =
                new FullScreenVideoTestAwContentsClient(
                        mActivityTestRule.getActivity(),
                        mActivityTestRule.isHardwareAcceleratedTest());
        mContentsClient.setOnHideCustomViewRunnable(
                () -> {
                    View customView = mContentsClient.getCustomView();
                    if (customView != null && customView.getParent() instanceof ViewGroup parent) {
                        parent.removeView(customView);
                    }
                });
        mTestView = mActivityTestRule.createAwTestContainerViewOnMainSync(mContentsClient);
        mAwContents = mTestView.getAwContents();
        AwActivityTestRule.enableJavaScriptOnUiThread(mAwContents);
        mAwContents.getSettings().setFullscreenSupported(true);
        mActivityTestRule.pollUiThread(() -> mTestView.getHeight() > 0);
        mViewHeight = ThreadUtils.runOnUiThreadBlocking(() -> mTestView.getHeight());
        mDipScale = GraphicsTestUtils.dipScaleForContext(mTestView.getContext());
        mMaxInset = Math.round(mViewHeight * MAX_INSET_FRACTION);
        mPartWayInset = Math.round(mViewHeight * PART_WAY_INSET_FRACTION);
        mBandHeightPx = Math.round(mViewHeight * BAND_HEIGHT_FRACTION);
        mFooterHeightPx = Math.round(mViewHeight * FOOTER_HEIGHT_FRACTION);
        loadPage(/* withFooter= */ false);
    }

    private static String cssRgb(int color) {
        return String.format(
                Locale.US,
                "rgb(%d, %d, %d)",
                Color.red(color),
                Color.green(color),
                Color.blue(color));
    }

    private void loadPage(boolean withFooter) throws Throwable {
        int bandHeightCss = cssPixels(mBandHeightPx);
        int restHeightCss = cssPixels(mViewHeight * REST_HEIGHT_MULTIPLIER);
        int footerHeightCss = cssPixels(mFooterHeightPx);
        String html =
                String.format(
                        Locale.US,
                        """
                        <html>
                          <head>
                            <meta name="viewport" content="width=device-width">
                            <style>
                              body { margin: 0; background: %s; }
                              .band { height: %dpx; background: %s; }
                              .rest { height: %dpx; background: %s; }
                              .footer { position: fixed; bottom: 0; width: 100%%; height: %dpx;
                                        background: %s; }
                            </style>
                          </head>
                          <body><div class="band"></div><div class="rest"></div>%s</body>
                        </html>
                        """,
                        cssRgb(PAGE_COLOR),
                        bandHeightCss,
                        cssRgb(BAND_COLOR),
                        restHeightCss,
                        cssRgb(REST_COLOR),
                        footerHeightCss,
                        cssRgb(FOOTER_COLOR),
                        withFooter ? "<div class=\"footer\"></div>" : "");
        mActivityTestRule.loadDataSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), html, "text/html", false);
        mActivityTestRule.waitForVisualStateCallback(mAwContents);
    }

    private void setTopInsets(int visualInset, int layoutInset) {
        mLayoutInset = layoutInset;
        ThreadUtils.runOnUiThreadBlocking(() -> mAwContents.setTopInsets(visualInset, layoutInset));
    }

    private void moveBar(int inset) {
        setTopInsets(inset, mLayoutInset);
    }

    private void layOutForBar(int inset) {
        setTopInsets(inset, inset);
    }

    private void showBar() {
        layOutForBar(mMaxInset);
        waitForLayoutHeight(mViewHeight - mMaxInset);
    }

    private int cssPixels(int pixels) {
        return Math.round(pixels / mDipScale);
    }

    private int viewPixels(int cssPixels) {
        return Math.round(cssPixels * mDipScale);
    }

    private int evaluateInt(String script) throws Exception {
        String raw =
                mActivityTestRule.executeJavaScriptAndWaitForResult(
                        mAwContents, mContentsClient, script);
        double value = Double.parseDouble(raw);
        Assert.assertTrue("Non-finite JS number: " + raw, Double.isFinite(value));
        return Math.toIntExact(Math.round(value));
    }

    private int elementMetricPx(String selector, String metric) throws Exception {
        return viewPixels(
                evaluateInt(
                        String.format(
                                Locale.US,
                                "Math.round(document.querySelector('%s')"
                                        + ".getBoundingClientRect().%s)",
                                selector,
                                metric)));
    }

    private int cssHeightOf(String length) throws Exception {
        return evaluateInt(
                "(function() {"
                        + "  var div = document.createElement('div');"
                        + "  div.style.cssText = 'position: absolute; height: "
                        + length
                        + "';"
                        + "  document.body.appendChild(div);"
                        + "  var height = Math.round(div.getBoundingClientRect().height);"
                        + "  div.remove();"
                        + "  return height;"
                        + "})()");
    }

    private void waitForLayoutHeight(int height) {
        int expected = cssPixels(height);
        AwActivityTestRule.pollInstrumentationThread(
                () -> Math.abs(evaluateInt("window.innerHeight") - expected) <= 1);
    }

    private void assertLayoutHeight(int height) throws Exception {
        Assert.assertEquals(cssPixels(height), evaluateInt("window.innerHeight"), 1);
    }

    private void waitForVisibleHeight(int height) {
        int expected = cssPixels(height);
        AwActivityTestRule.pollInstrumentationThread(
                () ->
                        Math.abs(evaluateInt("Math.round(window.visualViewport.height)") - expected)
                                <= 1);
    }

    private Bitmap drawInSoftware() {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Bitmap bitmap = newCanvasBitmap();
                    Canvas canvas = new Canvas(bitmap);
                    // A view gets its canvas moved by its scroll offset.
                    canvas.translate(-mTestView.getScrollX(), -mTestView.getScrollY());
                    mAwContents.getViewMethods().onDraw(canvas);
                    return bitmap;
                });
    }

    private Bitmap newCanvasBitmap() {
        Bitmap bitmap =
                Bitmap.createBitmap(
                        mTestView.getWidth(), mTestView.getHeight(), Bitmap.Config.ARGB_8888);
        bitmap.eraseColor(CANVAS_COLOR);
        return bitmap;
    }

    private static int[] quadrantColors(Bitmap bitmap) {
        int x = bitmap.getWidth() / 4;
        int y = bitmap.getHeight() / 4;
        return new int[] {
            bitmap.getPixel(x, y),
            bitmap.getPixel(3 * x, y),
            bitmap.getPixel(x, 3 * y),
            bitmap.getPixel(3 * x, 3 * y)
        };
    }

    private void pollForQuadrantColorsInSoftware(int[] expected) {
        AwActivityTestRule.pollInstrumentationThread(
                () -> Arrays.equals(expected, quadrantColors(drawInSoftware())));
    }

    private void assertDrawn(int topColor, int bottomColor) throws Throwable {
        int[] expected = {topColor, topColor, bottomColor, bottomColor};
        GraphicsTestUtils.pollForQuadrantColors(mTestView, expected);
        pollForQuadrantColorsInSoftware(expected);
    }

    private static int firstRowOf(Bitmap bitmap, int color) {
        int x = bitmap.getWidth() / 2;
        for (int y = 0; y < bitmap.getHeight(); y++) {
            if (bitmap.getPixel(x, y) == color) return y;
        }
        return -1;
    }

    private void pollForFirstRowOf(int color, int row) {
        AwActivityTestRule.pollInstrumentationThread(
                () -> {
                    int found = firstRowOf(drawInSoftware(), color);
                    return found >= 0 && Math.abs(found - row) <= ROW_TOLERANCE;
                });
    }

    private void tapView(float x, float y) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    long t = SystemClock.uptimeMillis();
                    MotionEvent down = MotionEvent.obtain(t, t, MotionEvent.ACTION_DOWN, x, y, 0);
                    MotionEvent up = MotionEvent.obtain(t, t, MotionEvent.ACTION_UP, x, y, 0);
                    try {
                        mTestView.onTouchEvent(down);
                        mTestView.onTouchEvent(up);
                    } finally {
                        down.recycle();
                        up.recycle();
                    }
                });
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testShowMoveAndHideBar() throws Throwable {
        assertDrawn(BAND_COLOR, REST_COLOR);

        showBar();
        assertDrawn(PAGE_COLOR, BAND_COLOR);
        Bitmap bitmap = drawInSoftware();
        int centerX = bitmap.getWidth() / 2;
        Assert.assertEquals(PAGE_COLOR, bitmap.getPixel(centerX, mMaxInset - 1));
        Assert.assertEquals(BAND_COLOR, bitmap.getPixel(centerX, mMaxInset));
        Assert.assertEquals(REST_COLOR, bitmap.getPixel(centerX, mViewHeight - 1));
        Assert.assertEquals(cssPixels(mViewHeight - mMaxInset), cssHeightOf("100svh"), 1);
        Assert.assertEquals(cssPixels(mViewHeight), cssHeightOf("100lvh"), 1);
        Assert.assertEquals(cssPixels(mViewHeight - mMaxInset), cssHeightOf("100dvh"), 1);

        moveBar(mPartWayInset);
        assertDrawn(PAGE_COLOR, REST_COLOR);
        moveBar(0);
        assertDrawn(BAND_COLOR, REST_COLOR);
        mActivityTestRule.waitForVisualStateCallback(mAwContents);
        assertLayoutHeight(mViewHeight - mMaxInset);

        layOutForBar(0);
        waitForLayoutHeight(mViewHeight);
        assertDrawn(BAND_COLOR, REST_COLOR);
        Assert.assertEquals(cssPixels(mViewHeight - mMaxInset), cssHeightOf("100svh"), 1);
        Assert.assertEquals(cssPixels(mViewHeight), cssHeightOf("100lvh"), 1);
        Assert.assertEquals(cssPixels(mViewHeight), cssHeightOf("100dvh"), 1);
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testScrolledPageAndFooterStayInPlace() throws Throwable {
        loadPage(/* withFooter= */ true);
        showBar();
        int footerTop = mViewHeight - elementMetricPx(".footer", "height");
        pollForFirstRowOf(FOOTER_COLOR, footerTop);
        Assert.assertEquals(
                cssPixels(mViewHeight - mMaxInset),
                evaluateInt(
                        "Math.round(document.querySelector('.footer')"
                                + ".getBoundingClientRect().bottom)"),
                1);

        // Leave scroll headroom above zero so counter-scrolling does not clamp at y == 0.
        int scrollYCss = cssPixels(mBandHeightPx * 2 / 3);
        mActivityTestRule.executeJavaScriptAndWaitForResult(
                mAwContents, mContentsClient, "window.scrollTo(0, " + scrollYCss + ")");
        mActivityTestRule.waitForVisualStateCallback(mAwContents);
        int restTop = mMaxInset + elementMetricPx(".band", "bottom");
        pollForFirstRowOf(BAND_COLOR, mMaxInset);
        pollForFirstRowOf(REST_COLOR, restTop);

        moveBar(mPartWayInset);
        pollForFirstRowOf(BAND_COLOR, mPartWayInset);
        pollForFirstRowOf(REST_COLOR, restTop);
        pollForFirstRowOf(FOOTER_COLOR, footerTop);

        layOutForBar(mPartWayInset);
        waitForLayoutHeight(mViewHeight - mPartWayInset);
        mActivityTestRule.waitForVisualStateCallback(mAwContents);
        pollForFirstRowOf(BAND_COLOR, mPartWayInset);
        pollForFirstRowOf(REST_COLOR, restTop);
        pollForFirstRowOf(FOOTER_COLOR, footerTop);
        Assert.assertEquals(
                scrollYCss - cssPixels(mMaxInset - mPartWayInset),
                evaluateInt("Math.round(window.scrollY)"),
                2);
        Assert.assertEquals(
                cssPixels(mViewHeight - mPartWayInset),
                evaluateInt(
                        "Math.round(document.querySelector('.footer')"
                                + ".getBoundingClientRect().bottom)"),
                1);
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testPageAtItsBottomStaysThereWhileBarHidesAndShows() throws Throwable {
        showBar();
        waitForVisibleHeight(mViewHeight - mMaxInset);

        int tailHeightCss = cssPixels(mFooterHeightPx);
        mActivityTestRule.executeJavaScriptAndWaitForResult(
                mAwContents,
                mContentsClient,
                String.format(
                        Locale.US,
                        "(function() {"
                                + "  var tail = document.createElement('div');"
                                + "  tail.className = 'tail';"
                                + "  tail.style.cssText = 'height: %dpx; background: %s';"
                                + "  document.body.appendChild(tail);"
                                + "  window.scrollTo(0, document.documentElement.scrollHeight);"
                                + "})()",
                        tailHeightCss,
                        cssRgb(FOOTER_COLOR)));
        int tailTop = mViewHeight - elementMetricPx(".tail", "height");
        pollForFirstRowOf(FOOTER_COLOR, tailTop);

        moveBar(0);
        waitForVisibleHeight(mViewHeight);
        layOutForBar(0);
        waitForLayoutHeight(mViewHeight);
        mActivityTestRule.waitForVisualStateCallback(mAwContents);
        pollForFirstRowOf(FOOTER_COLOR, tailTop);
        Assert.assertEquals(0, distanceFromBottom(), 1);

        moveBar(mMaxInset);
        waitForVisibleHeight(mViewHeight - mMaxInset);
        layOutForBar(mMaxInset);
        waitForLayoutHeight(mViewHeight - mMaxInset);
        mActivityTestRule.waitForVisualStateCallback(mAwContents);
        pollForFirstRowOf(FOOTER_COLOR, tailTop);
        Assert.assertEquals(0, distanceFromBottom(), 1);
    }

    private int distanceFromBottom() throws Exception {
        return evaluateInt(
                "Math.round(document.documentElement.scrollHeight - window.visualViewport.height"
                        + " - window.scrollY)");
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @DisableIf.Device(DeviceFormFactor.AUTOMOTIVE) // crbug.com/597110044
    public void testPageOpenedAtFragmentLandsBelowShownBar() throws Throwable {
        showBar();

        TestWebServer server = TestWebServer.start();
        try {
            String url =
                    server.setResponse(
                            "/fragment.html",
                            """
                            <html>
                              <head>
                                <meta name="viewport" content="width=device-width">
                                <style>
                                  body { margin: 0; height: 5000px; }
                                  #target { position: absolute; top: 2000px; width: 20px;
                                            height: 20px; }
                                </style>
                              </head>
                              <body><div id="target"></div></body>
                            </html>
                            """,
                            null);
            mActivityTestRule.loadUrlSync(
                    mAwContents, mContentsClient.getOnPageFinishedHelper(), url + "#target");
            mActivityTestRule.waitForVisualStateCallback(mAwContents);
            mActivityTestRule.waitForVisualStateCallback(mAwContents);
            Assert.assertEquals(2000, evaluateInt("Math.round(window.scrollY)"));
            Assert.assertEquals(
                    0,
                    evaluateInt(
                            "Math.round(document.getElementById('target')"
                                    + ".getBoundingClientRect().top)"));
        } finally {
            server.shutdown();
        }
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testSpaceAboveSeeThroughPageIsLeftEmpty() throws Throwable {
        ThreadUtils.runOnUiThreadBlocking(() -> mAwContents.setBackgroundColor(Color.TRANSPARENT));
        mActivityTestRule.executeJavaScriptAndWaitForResult(
                mAwContents, mContentsClient, "document.body.style.background = 'transparent'");
        mActivityTestRule.waitForVisualStateCallback(mAwContents);
        showBar();

        pollForQuadrantColorsInSoftware(
                new int[] {CANVAS_COLOR, CANVAS_COLOR, BAND_COLOR, BAND_COLOR});
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testCapturePictureReturnsEmptyWhenBarShown() throws Throwable {
        showBar();
        assertDrawn(PAGE_COLOR, BAND_COLOR);

        int scrollYCss = cssPixels(mBandHeightPx * 2 / 3);
        mActivityTestRule.executeJavaScriptAndWaitForResult(
                mAwContents, mContentsClient, "window.scrollTo(0, " + scrollYCss + ")");
        mActivityTestRule.waitForVisualStateCallback(mAwContents);

        Picture picture = ThreadUtils.runOnUiThreadBlocking(() -> mAwContents.capturePicture());
        Assert.assertEquals(0, picture.getWidth());
        Assert.assertEquals(0, picture.getHeight());

        // The view is drawn again after the capture; the page stays where it was scrolled.
        mActivityTestRule.waitForVisualStateCallback(mAwContents);
        mActivityTestRule.waitForVisualStateCallback(mAwContents);
        Assert.assertEquals(scrollYCss, evaluateInt("Math.round(window.scrollY)"), 1);
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testCapturePictureCapturesPageWhenBarHidden() throws Throwable {
        showBar();
        layOutForBar(0);
        waitForLayoutHeight(mViewHeight);
        assertDrawn(BAND_COLOR, REST_COLOR);

        int bandBottomPx = elementMetricPx(".band", "bottom");
        Bitmap bitmap =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Bitmap captured = newCanvasBitmap();
                            mAwContents.capturePicture().draw(new Canvas(captured));
                            return captured;
                        });
        int x = bitmap.getWidth() / 2;
        Assert.assertEquals(BAND_COLOR, bitmap.getPixel(x, 0));
        Assert.assertEquals(BAND_COLOR, bitmap.getPixel(x, bandBottomPx / 2));
        Assert.assertEquals(REST_COLOR, bitmap.getPixel(x, bandBottomPx + ROW_TOLERANCE));
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testTouchHitsShiftedPage() throws Throwable {
        String html =
                """
                <html>
                  <head>
                    <meta name="viewport" content="width=device-width">
                    <style>
                      body { margin: 0; }
                      button { display: block; margin: 0; border: 0; padding: 0;
                               width: 100%; height: 100px; }
                    </style>
                  </head>
                  <body>
                    <button id="target" onclick="window.clicks = (window.clicks || 0) + 1">
                      tap
                    </button>
                  </body>
                </html>
                """;
        mActivityTestRule.loadDataSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), html, "text/html", false);
        mActivityTestRule.waitForVisualStateCallback(mAwContents);

        showBar();
        mActivityTestRule.waitForVisualStateCallback(mAwContents);

        int viewCenterX = ThreadUtils.runOnUiThreadBlocking(() -> mTestView.getWidth() / 2);
        int buttonHalfHeightPx = elementMetricPx("button", "height") / 2;

        tapView(viewCenterX, mMaxInset + buttonHalfHeightPx);
        AwActivityTestRule.pollInstrumentationThread(() -> evaluateInt("window.clicks || 0") == 1);

        moveBar(mPartWayInset);
        mActivityTestRule.waitForVisualStateCallback(mAwContents);
        tapView(viewCenterX, mPartWayInset + buttonHalfHeightPx);
        AwActivityTestRule.pollInstrumentationThread(() -> evaluateInt("window.clicks || 0") == 2);

        tapView(viewCenterX, mPartWayInset / 2f);
        mActivityTestRule.waitForVisualStateCallback(mAwContents);
        Assert.assertEquals(2, evaluateInt("window.clicks || 0"));
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testFullscreenHidesBarAndRestoresIt() throws Throwable {
        String html =
                String.format(
                        Locale.US,
                        """
                        <html>
                          <head>
                            <meta name="viewport" content="width=device-width">
                            <style>
                              body { margin: 0; background: %s; }
                              .band { height: %dpx; background: %s; }
                              .rest { height: %dpx; background: %s; }
                            </style>
                          </head>
                          <body>
                            <div class="band">
                              <button id="fs"
                                  onclick="document.documentElement.requestFullscreen()">fs</button>
                            </div>
                            <div class="rest"></div>
                          </body>
                        </html>
                        """,
                        cssRgb(PAGE_COLOR),
                        cssPixels(mBandHeightPx),
                        cssRgb(BAND_COLOR),
                        cssPixels(mViewHeight * REST_HEIGHT_MULTIPLIER),
                        cssRgb(REST_COLOR));
        mActivityTestRule.loadDataSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), html, "text/html", false);
        mActivityTestRule.waitForVisualStateCallback(mAwContents);

        showBar();
        Assert.assertEquals(cssPixels(mViewHeight - mMaxInset), cssHeightOf("100svh"), 1);

        JSUtils.clickNodeWithUserGesture(mAwContents.getWebContents(), "fs");
        mContentsClient.waitForCustomViewShown();
        AwActivityTestRule.pollInstrumentationThread(
                () -> Math.abs(cssHeightOf("100svh") - cssHeightOf("100lvh")) <= 1);

        ThreadUtils.runOnUiThreadBlocking(
                () -> mContentsClient.getExitCallback().onCustomViewHidden());
        mContentsClient.waitForCustomViewHidden();
        // The view is taller until the test activity has its status bar back, a moment later.
        mActivityTestRule.pollUiThread(() -> mTestView.getHeight() == mViewHeight);
        waitForLayoutHeight(mViewHeight - mMaxInset);
        int smallViewportHeight = cssPixels(mViewHeight - mMaxInset);
        AwActivityTestRule.pollInstrumentationThread(
                () -> Math.abs(cssHeightOf("100svh") - smallViewportHeight) <= 1);
        assertDrawn(PAGE_COLOR, BAND_COLOR);
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testReparentAwContentsPreservesBar() throws Throwable {
        showBar();
        assertDrawn(PAGE_COLOR, BAND_COLOR);

        mTestView = mActivityTestRule.reparentAwContents(mTestView);
        mContentsClient.setActivity(mActivityTestRule.getActivity());
        mActivityTestRule.pollUiThread(() -> mTestView.getHeight() > 0);
        mActivityTestRule.waitForVisualStateCallback(mAwContents);

        int newViewHeight = ThreadUtils.runOnUiThreadBlocking(() -> mTestView.getHeight());
        assertLayoutHeight(newViewHeight - mMaxInset);
        assertDrawn(PAGE_COLOR, BAND_COLOR);

        layOutForBar(0);
        waitForLayoutHeight(newViewHeight);
        assertDrawn(BAND_COLOR, REST_COLOR);
    }

    private int focusedButtonTopOnUiThread() {
        AccessibilityNodeProvider provider = mTestView.getAccessibilityNodeProvider();
        if (provider == null) return -1;
        AccessibilityNodeInfo node = provider.findFocus(AccessibilityNodeInfo.FOCUS_INPUT);
        if (node == null || !"target".contentEquals(String.valueOf(node.getText()))) return -1;
        Rect bounds = new Rect();
        node.getBoundsInScreen(bounds);
        return bounds.top;
    }

    private void pollForFocusedNodeTop(int expected) {
        AwActivityTestRule.pollInstrumentationThread(
                () -> {
                    int found = ThreadUtils.runOnUiThreadBlocking(this::focusedButtonTopOnUiThread);
                    return found >= 0 && Math.abs(found - expected) <= ROW_TOLERANCE;
                });
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testAccessibilityNodeBoundsFollowBar() throws Throwable {
        // Avoid '#' in CSS because loadDataSync uses a data URL where '#' starts a fragment.
        String html =
                """
                <html>
                  <head>
                    <meta name="viewport" content="width=device-width">
                    <style>
                      body { margin: 0; }
                      button { display: block; margin: 0; border: 0; padding: 0;
                               width: 100px; height: 50px; }
                    </style>
                  </head>
                  <body><button id="target">target</button></body>
                </html>
                """;
        mActivityTestRule.loadDataSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), html, "text/html", false);
        mActivityTestRule.waitForVisualStateCallback(mAwContents);

        try {
            int viewTop =
                    ThreadUtils.runOnUiThreadBlocking(
                            () -> {
                                AccessibilityStateTestHelper
                                        .setIsAnyAccessibilityServiceEnabledForTesting(true);
                                mTestView.requestFocus();
                                int[] location = new int[2];
                                mTestView.getLocationOnScreen(location);
                                return location[1];
                            });
            mActivityTestRule.executeJavaScriptAndWaitForResult(
                    mAwContents, mContentsClient, "document.getElementById('target').focus()");

            pollForFocusedNodeTop(viewTop);

            showBar();
            pollForFocusedNodeTop(viewTop + mMaxInset);

            moveBar(mPartWayInset);
            pollForFocusedNodeTop(viewTop + mPartWayInset);

            moveBar(0);
            pollForFocusedNodeTop(viewTop);
        } finally {
            ThreadUtils.runOnUiThreadBlocking(AccessibilityStateTestHelper::uninitializeForTesting);
        }
    }

    private PopupTouchHandleDrawable showingHandleOnUiThread() {
        for (PopupTouchHandleDrawable handle : mAwContents.getTouchHandleDrawablesForTesting()) {
            if (handle.isShowingForTesting()) return handle;
        }
        return null;
    }

    // The top of the showing handle relative to the WebView, or -1 while no handle is showing or
    // its window has not moved into place yet.
    private int showingHandleTopOnUiThread() {
        PopupTouchHandleDrawable handle = showingHandleOnUiThread();
        if (handle == null) return -1;
        int[] handleOnScreen = new int[2];
        int[] viewOnScreen = new int[2];
        handle.getLocationOnScreen(handleOnScreen);
        mTestView.getLocationOnScreen(viewOnScreen);
        int top = handleOnScreen[1] - viewOnScreen[1];
        return top == handle.getOriginYPixForTesting() ? top : -1;
    }

    private void pollForShowingHandleTop(int expected) {
        AwActivityTestRule.pollInstrumentationThread(
                () -> {
                    int found = ThreadUtils.runOnUiThreadBlocking(this::showingHandleTopOnUiThread);
                    return found >= 0 && Math.abs(found - expected) <= ROW_TOLERANCE * 2;
                });
    }

    private boolean tapShowingHandleOnUiThread() {
        PopupTouchHandleDrawable handle = showingHandleOnUiThread();
        if (handle == null) return false;
        int[] handleOnScreen = new int[2];
        handle.getLocationOnScreen(handleOnScreen);
        float x = handleOnScreen[0] + handle.getWidth() / 2f;
        float y = handleOnScreen[1] + handle.getHeight() / 2f;
        long t = SystemClock.uptimeMillis();
        MotionEvent down = MotionEvent.obtain(t, t, MotionEvent.ACTION_DOWN, x, y, 0);
        MotionEvent up = MotionEvent.obtain(t, t, MotionEvent.ACTION_UP, x, y, 0);
        try {
            boolean handled = handle.onTouchEvent(down);
            handle.onTouchEvent(up);
            return handled;
        } finally {
            down.recycle();
            up.recycle();
        }
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testSelectionHandlesFollowBar() throws Throwable {
        String html =
                """
                <html>
                  <head>
                    <meta name="viewport" content="width=device-width">
                    <style>
                      body { margin: 0; }
                      p { margin: 0; font-size: 24px; }
                    </style>
                  </head>
                  <body><p id="text">selectable</p></body>
                </html>
                """;
        mActivityTestRule.loadDataSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), html, "text/html", false);
        mActivityTestRule.waitForVisualStateCallback(mAwContents);

        DOMUtils.longPressNode(mAwContents.getWebContents(), "text");
        AtomicInteger baseTop = new AtomicInteger(-1);
        AwActivityTestRule.pollInstrumentationThread(
                () -> {
                    int top = ThreadUtils.runOnUiThreadBlocking(this::showingHandleTopOnUiThread);
                    baseTop.set(top);
                    return top >= 0;
                });

        mActivityTestRule.executeJavaScriptAndWaitForResult(
                mAwContents, mContentsClient, "window.getSelection().removeAllRanges()");
        AwActivityTestRule.pollInstrumentationThread(
                () -> ThreadUtils.runOnUiThreadBlocking(() -> showingHandleOnUiThread() == null));

        showBar();
        mActivityTestRule.waitForVisualStateCallback(mAwContents);

        DOMUtils.longPressNode(mAwContents.getWebContents(), "text");
        pollForShowingHandleTop(baseTop.get() + mMaxInset);

        // The bar moves with no touch on the WebView in between.
        moveBar(0);
        pollForShowingHandleTop(baseTop.get());
        Assert.assertTrue(ThreadUtils.runOnUiThreadBlocking(this::tapShowingHandleOnUiThread));
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    public void testPageLoadedWhileBarIsHiddenKnowsBothViewportSizes() throws Throwable {
        showBar();
        layOutForBar(0);
        waitForLayoutHeight(mViewHeight);

        loadPage(/* withFooter= */ false);

        // The small viewport is the space below the shown bar and the large one is the whole
        // view, as for a page that has seen the bar move.
        Assert.assertEquals(cssPixels(mViewHeight - mMaxInset), cssHeightOf("100svh"), 1);
        Assert.assertEquals(cssPixels(mViewHeight), cssHeightOf("100lvh"), 1);
        Assert.assertEquals(cssPixels(mViewHeight), cssHeightOf("100dvh"), 1);
    }
}
