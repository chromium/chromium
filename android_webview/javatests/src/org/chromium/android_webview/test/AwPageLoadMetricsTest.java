// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.test;

import android.os.SystemClock;
import android.view.KeyEvent;

import androidx.test.filters.SmallTest;

import org.junit.After;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.Parameterized;
import org.junit.runners.Parameterized.UseParametersRunnerFactory;

import org.chromium.android_webview.AwContents;
import org.chromium.android_webview.AwNavigationInitiator;
import org.chromium.android_webview.AwNavigationParams;
import org.chromium.android_webview.common.PlatformServiceBridge;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.blink.mojom.WebFeature;
import org.chromium.net.test.util.TestWebServer;

import java.util.concurrent.Callable;

/** Integration test for PageLoadMetrics. */
@Batch(Batch.PER_CLASS)
@RunWith(Parameterized.class)
@UseParametersRunnerFactory(AwJUnit4ClassRunnerWithParameters.Factory.class)
public class AwPageLoadMetricsTest extends AwParameterizedTest {
    private static final String MAIN_FRAME_FILE = "/main_frame.html";

    @Rule public AwActivityTestRule mRule;

    private AwTestContainerView mTestContainerView;
    private TestAwContentsClient mContentsClient;
    private TestWebServer mWebServer;

    @BeforeClass
    public static void setUpClass() {
        // Injected before the batch's first test starts the browser process, so the single
        // metrics consent query is answered by this bridge.
        PlatformServiceBridge.injectInstance(new MetricsTestPlatformServiceBridge());
    }

    public AwPageLoadMetricsTest(AwSettingsMutation param) {
        this.mRule = new AwActivityTestRule(param.getMutation());
    }

    @Before
    public void setUp() throws Exception {
        mContentsClient = new TestAwContentsClient();
        mTestContainerView = mRule.createAwTestContainerViewOnMainSync(mContentsClient);
        AwContents awContents = mTestContainerView.getAwContents();
        AwActivityTestRule.enableJavaScriptOnUiThread(awContents);
        mWebServer = TestWebServer.start();
    }

    @After
    public void tearDown() {
        mWebServer.shutdown();
    }

    private void loadUrlSync(String url) throws Exception {
        mRule.loadUrlSync(
                mTestContainerView.getAwContents(), mContentsClient.getOnPageFinishedHelper(), url);
    }

    /**
     * This test doesn't intent to cover all UseCounter metrics, and just test WebView integration
     * works
     */
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testUseCounterMetrics() throws Throwable {
        final String data = "<html><head></head><body><form></form></body></html>";
        final String url = mWebServer.setResponse(MAIN_FRAME_FILE, data, null);
        var histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Blink.UseCounter.MainFrame.Features", WebFeature.PAGE_VISITS)
                        .expectIntRecord("Blink.UseCounter.Features", WebFeature.FORM_ELEMENT)
                        .allowExtraRecordsForHistogramsAbove()
                        .build();
        loadUrlSync(url);
        loadUrlSync("about:blank");
        histograms.assertExpected();
    }

    /** This test covers WebView heartbeat metrics from CorePageLoadMetrics. */
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @RequiresRestart(
            "NavigationToFirstPaint is only recorded once, making the test fail "
                    + "when run in a batch and not being the first test.")
    public void testHeartbeatMetrics() throws Throwable {
        final String data = "<html><head></head><body><p>Hello World</p></body></html>";
        final String url = mWebServer.setResponse(MAIN_FRAME_FILE, data, null);
        var histograms =
                HistogramWatcher.newBuilder()
                        .expectAnyRecord("PageLoad.PaintTiming.NavigationToFirstPaint")
                        .expectAnyRecord("PageLoad.PaintTiming.NavigationToFirstContentfulPaint")
                        .build();
        loadUrlSync(url);
        histograms.pollInstrumentationThreadUntilSatisfied();

        // Flush NavigationToLargestContentfulPaint.
        histograms =
                HistogramWatcher.newBuilder()
                        .expectAnyRecord("PageLoad.PaintTiming.NavigationToLargestContentfulPaint2")
                        .build();
        loadUrlSync("about:blank");
        histograms.pollInstrumentationThreadUntilSatisfied();
    }

    /** This test covers WebView LoadUrl to first paint/network start metrics. */
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @RequiresRestart(
            "LoadUrlToFirstContentfulPaint is only recorded once, making the test fail "
                    + "when run in a batch and not being the first test.")
    public void testAwLoadUrlMetrics() throws Throwable {
        final String data = "<html><head></head><body><p>Hello World</p></body></html>";
        final String url = mWebServer.setResponse(MAIN_FRAME_FILE, data, null);
        var histograms =
                HistogramWatcher.newBuilder()
                        .expectAnyRecord("Android.WebView.PageLoad.LoadUrlToCommit")
                        .expectAnyRecord("Android.WebView.PageLoad.LoadUrlToFirstContentfulPaint")
                        .build();
        loadUrlSync(url);
        histograms.pollInstrumentationThreadUntilSatisfied();
    }

    /** This test covers WebView heartbeat metrics FirstInputDelay4. */
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testFirstInputDelay4() throws Throwable {
        final String data =
                "<html><head></head><body>"
                        + "<p>Hello World</p><input type='text' id='text1'>"
                        + "</body></html>";
        final String url = mWebServer.setResponse(MAIN_FRAME_FILE, data, null);
        var firstInputDelay4Histogram =
                HistogramWatcher.newBuilder()
                        .expectAnyRecord("PageLoad.InteractiveTiming.FirstInputDelay4")
                        .build();
        loadUrlSync(url);
        executeJavaScriptAndWaitForResult("document.getElementById('text1').select();");

        // On emulator, the page might not ready for accepting the input, multiple endeavor is
        // needed.
        AwActivityTestRule.pollInstrumentationThread(
                () -> {
                    try {
                        dispatchDownAndUpKeyEvents(KeyEvent.KEYCODE_A);
                        return !"\"\""
                                .equals(
                                        executeJavaScriptAndWaitForResult(
                                                "document.getElementById('text1').value;"));
                    } catch (Throwable e) {
                        return false;
                    }
                });
        firstInputDelay4Histogram.pollInstrumentationThreadUntilSatisfied();
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testPageLoadMetricsProvider() throws Throwable {
        final String data = "<html><head></head><body><input type='text' id='text1'></body></html>";
        final String url = mWebServer.setResponse(MAIN_FRAME_FILE, data, null);
        var foregroundDurationHistogram =
                HistogramWatcher.newBuilder()
                        .expectAnyRecord("PageLoad.PageTiming.ForegroundDuration")
                        .build();
        loadUrlSync(url);
        // Remove the WebView from the container, to simulate app going to background.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mRule.getActivity().removeAllViews();
                });
        foregroundDurationHistogram.pollInstrumentationThreadUntilSatisfied();
    }

    // Matches `page_load_metrics::navigation_initiator::kReload` (8) and `kOther` (0).
    private static final int RELOAD_INITIATOR_ID = 8;
    private static final int OTHER_INITIATOR_ID = 0;

    /**
     * Verifies WebView loadUrl records kWebViewLoadUrl, same-URL reload falls back to kReload (8),
     * and postUrl is excluded (kOther = 0) in Navigation.InitiatorType.All.
     */
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testNavigationInitiatorMetrics() throws Throwable {
        final String data = "<html><head></head><body><p>Hello World</p></body></html>";
        final String url = mWebServer.setResponse(MAIN_FRAME_FILE, data, null);
        final String postUrl = mWebServer.setResponse("/post_target.html", data, null);

        var loadHistograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Navigation.InitiatorType.All",
                                AwNavigationInitiator.WEBVIEW_LOAD_URL)
                        .build();
        loadUrlSync(url);
        loadHistograms.assertExpected();

        var reloadHistograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Navigation.InitiatorType.All", RELOAD_INITIATOR_ID)
                        .build();
        loadUrlSync(url);
        reloadHistograms.assertExpected();

        var postHistograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Navigation.InitiatorType.All", OTHER_INITIATOR_ID)
                        .build();
        mRule.postUrlSync(
                mTestContainerView.getAwContents(),
                mContentsClient.getOnPageFinishedHelper(),
                postUrl,
                new byte[] {1, 2, 3});
        postHistograms.assertExpected();
    }

    /** Verifies AwContents.navigate() records kWebViewNavigate in Navigation.InitiatorType. */
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testNavigationInitiatorMetricsForNavigate() throws Throwable {
        final String data = "<html><head></head><body><p>Hello World</p></body></html>";
        final String url = mWebServer.setResponse(MAIN_FRAME_FILE, data, null);
        final AwNavigationParams params =
                new AwNavigationParams(
                        url,
                        /* shouldReplaceCurrentEntry= */ false,
                        /* extraHeaders= */ null,
                        /* referrer= */ null);

        var navigateHistograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Navigation.InitiatorType.All",
                                AwNavigationInitiator.WEBVIEW_NAVIGATE)
                        .build();
        CallbackHelper onPageFinishedHelper = mContentsClient.getOnPageFinishedHelper();
        int currentCallCount = onPageFinishedHelper.getCallCount();
        ThreadUtils.runOnUiThreadBlocking(
                () -> mTestContainerView.getAwContents().navigate(params));
        onPageFinishedHelper.waitForCallback(currentCallCount);
        navigateHistograms.assertExpected();
    }

    private String executeJavaScriptAndWaitForResult(String code) throws Throwable {
        return mRule.executeJavaScriptAndWaitForResult(
                mTestContainerView.getAwContents(), mContentsClient, code);
    }

    private void dispatchDownAndUpKeyEvents(final int code) throws Throwable {
        dispatchKeyEvent(
                new KeyEvent(
                        SystemClock.uptimeMillis(),
                        SystemClock.uptimeMillis(),
                        KeyEvent.ACTION_DOWN,
                        code,
                        0));
        dispatchKeyEvent(
                new KeyEvent(
                        SystemClock.uptimeMillis(),
                        SystemClock.uptimeMillis(),
                        KeyEvent.ACTION_UP,
                        code,
                        0));
    }

    private boolean dispatchKeyEvent(final KeyEvent event) throws Throwable {
        return ThreadUtils.runOnUiThreadBlocking(
                new Callable<Boolean>() {
                    @Override
                    public Boolean call() {
                        return mTestContainerView.dispatchKeyEvent(event);
                    }
                });
    }
}
