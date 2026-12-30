// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.test;

import android.os.SystemClock;
import android.util.Pair;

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
import org.chromium.android_webview.AwNavigation;
import org.chromium.android_webview.AwNavigationState;
import org.chromium.android_webview.AwPage;
import org.chromium.android_webview.AwPageState;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.net.test.util.TestWebServer;

import java.util.ArrayList;
import java.util.List;
import java.util.Map;

/** Tests for AwNavigation APIs. */
@RunWith(Parameterized.class)
@UseParametersRunnerFactory(AwJUnit4ClassRunnerWithParameters.Factory.class)
@Batch(Batch.PER_CLASS)
public class AwNavigationTest extends AwParameterizedTest {
    @Rule public AwActivityTestRule mActivityTestRule;

    private TestAwContentsClient mContentsClient;
    private TestAwNavigationListener mNavigationListener;
    private CallbackHelper mCallbackHelper;
    private AwTestContainerView mTestContainerView;
    private TestWebServer mWebServer;

    public AwNavigationTest(AwSettingsMutation param) {
        this.mActivityTestRule = new AwActivityTestRule(param.getMutation());
    }

    @Before
    public void setUp() throws Exception {
        mContentsClient = new TestAwContentsClient();
        mCallbackHelper = new CallbackHelper();
        mNavigationListener = new TestAwNavigationListener(mCallbackHelper);
        mTestContainerView = mActivityTestRule.createAwTestContainerViewOnMainSync(mContentsClient);
        mTestContainerView.getAwContents().getNavigationClient().addListener(mNavigationListener);
        mWebServer = TestWebServer.start();
    }

    @After
    public void tearDown() {
        if (mWebServer != null) {
            mWebServer.shutdown();
        }
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testBasicNavigationProperties() throws Throwable {
        String url = mWebServer.setResponse("/page.html", "<html><body>Hello</body></html>", null);

        mActivityTestRule.loadUrlSync(
                mTestContainerView.getAwContents(), mContentsClient.getOnPageFinishedHelper(), url);

        AwNavigation navigation = mNavigationListener.getLastCompletedNavigation();
        Assert.assertNotNull(navigation);
        Assert.assertEquals(url, navigation.getUrl());
        Assert.assertFalse(navigation.wasInitiatedByPage());
        Assert.assertFalse(navigation.isSameDocument());
        Assert.assertFalse(navigation.isReload());
        Assert.assertFalse(navigation.isHistory());
        Assert.assertFalse(navigation.isRestore());
        Assert.assertFalse(navigation.isBack());
        Assert.assertFalse(navigation.isForward());
        Assert.assertTrue(navigation.didCommit());
        Assert.assertFalse(navigation.didCommitErrorPage());
        Assert.assertEquals(200, navigation.getStatusCode());
        Assert.assertNull(navigation.getWebResourceError());
        Assert.assertNotNull(navigation.getPage());
        Assert.assertEquals(url, navigation.getPage().getUrl());
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testNavigationResponseHeadersCombine() throws Throwable {
        List<Pair<String, String>> headers =
                List.of(
                        new Pair<>("Custom-Header", "Value1"),
                        new Pair<>("Custom-Header", "Value2"));

        String url =
                mWebServer.setResponse("/page.html", "<html><body>Hello</body></html>", headers);

        mActivityTestRule.loadUrlSync(
                mTestContainerView.getAwContents(), mContentsClient.getOnPageFinishedHelper(), url);

        AwNavigation navigation = mNavigationListener.getLastCompletedNavigation();
        Assert.assertNotNull(navigation);

        Map<String, String> responseHeaders = navigation.getResponseHeaders();
        Assert.assertNotNull(responseHeaders);
        Assert.assertEquals("Value1, Value2", responseHeaders.get("Custom-Header"));
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testNavigationResponseHeadersOnRedirect() throws Throwable {
        String destinationUrl =
                mWebServer.setResponse(
                        "/destination.html", "<html><body>Hello</body></html>", null);
        List<Pair<String, String>> redirectHeaders =
                new ArrayList<>(List.of(new Pair<>("Custom-Header", "RedirectValue")));
        String redirectUrl =
                mWebServer.setRedirect("/redirect.html", destinationUrl, redirectHeaders);

        mActivityTestRule.loadUrlSync(
                mTestContainerView.getAwContents(),
                mContentsClient.getOnPageFinishedHelper(),
                redirectUrl);

        // The headers and status code of the redirect response are given to the
        // onNavigationRedirected callback.
        Map<String, String> redirectResponseHeaders =
                mNavigationListener.getLastRedirectResponseHeaders();
        Assert.assertNotNull(redirectResponseHeaders);
        Assert.assertEquals("RedirectValue", redirectResponseHeaders.get("Custom-Header"));
        Assert.assertEquals(destinationUrl, redirectResponseHeaders.get("Location"));
        Assert.assertEquals(Integer.valueOf(302), mNavigationListener.getLastRedirectStatusCode());

        // The navigation itself only holds the headers and status code of the final response, even
        // though it's the same navigation object that was redirected.
        AwNavigation navigation = mNavigationListener.getLastCompletedNavigation();
        Assert.assertNotNull(navigation);
        Assert.assertSame(navigation, mNavigationListener.getLastRedirectedNavigation());
        Assert.assertEquals(destinationUrl, navigation.getUrl());
        Map<String, String> responseHeaders = navigation.getResponseHeaders();
        Assert.assertNotNull(responseHeaders);
        Assert.assertFalse(responseHeaders.containsKey("Custom-Header"));
        Assert.assertEquals(200, navigation.getStatusCode());
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testRendererInitiatedNavigation() throws Throwable {
        AwActivityTestRule.enableJavaScriptOnUiThread(mTestContainerView.getAwContents());

        String page1Url =
                mWebServer.setResponse("/page1.html", "<html><body>Page 1</body></html>", null);
        String page2Url =
                mWebServer.setResponse("/page2.html", "<html><body>Page 2</body></html>", null);

        // Load Page 1
        mActivityTestRule.loadUrlSync(
                mTestContainerView.getAwContents(),
                mContentsClient.getOnPageFinishedHelper(),
                page1Url);

        // Navigate to Page 2 via JS
        int currentCallCount = mContentsClient.getOnPageFinishedHelper().getCallCount();
        mActivityTestRule.executeJavaScriptAndWaitForResult(
                mTestContainerView.getAwContents(),
                mContentsClient,
                "location.href = '" + page2Url + "';");
        mContentsClient.getOnPageFinishedHelper().waitForCallback(currentCallCount);

        AwNavigation navigation = mNavigationListener.getLastCompletedNavigation();
        Assert.assertNotNull(navigation);
        Assert.assertEquals(page2Url, navigation.getUrl());
        Assert.assertTrue(navigation.wasInitiatedByPage());
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testSameDocumentNavigation() throws Throwable {
        String url = mWebServer.setResponse("/page.html", "<html><body>Hello</body></html>", null);
        String fragmentUrl = url + "#fragment";

        // Load initial page
        mActivityTestRule.loadUrlSync(
                mTestContainerView.getAwContents(), mContentsClient.getOnPageFinishedHelper(), url);
        AwPage initialPage = mNavigationListener.getLastCompletedNavigation().getPage();
        AwNavigationState navigationState =
                mNavigationListener.getLastCompletedNavigation().snapshotState();
        AwPageState pageState = navigationState.getPageState();
        Assert.assertNotNull(initialPage);
        Assert.assertNotNull(pageState);

        // Navigate to fragment
        mActivityTestRule.loadUrlSync(
                mTestContainerView.getAwContents(),
                mContentsClient.getOnPageFinishedHelper(),
                fragmentUrl);

        AwNavigation navigation = mNavigationListener.getLastCompletedNavigation();
        navigationState = navigation.snapshotState();
        Assert.assertNotNull(navigation);
        Assert.assertEquals(fragmentUrl, navigation.getUrl());
        Assert.assertTrue(navigation.isSameDocument());
        Assert.assertTrue(navigation.didCommit());
        Assert.assertSame(initialPage, navigation.getPage());
        Assert.assertSame(pageState.getPage(), navigationState.getPageState().getPage());
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testNavigationAndPageUrls() throws Throwable {
        String url = mWebServer.setResponse("/page.html", "<html><body>Hello</body></html>", null);
        String fragmentUrl = url + "#fragment";

        // Load initial page
        mActivityTestRule.loadUrlSync(
                mTestContainerView.getAwContents(), mContentsClient.getOnPageFinishedHelper(), url);
        AwNavigationState navigationState =
                mNavigationListener.getLastCompletedNavigation().snapshotState();
        assertUrls(url, navigationState);

        // Navigate to fragment
        mActivityTestRule.loadUrlSync(
                mTestContainerView.getAwContents(),
                mContentsClient.getOnPageFinishedHelper(),
                fragmentUrl);
        AwNavigationState fragmentNavigationState =
                mNavigationListener.getLastCompletedNavigation().snapshotState();
        Assert.assertTrue(fragmentNavigationState.isSameDocument());
        assertUrls(fragmentUrl, fragmentNavigationState);

        // The page state is a snapshot, so the initial navigation's one keeps the initial URL.
        Assert.assertEquals(url, navigationState.getPageState().getUrl());
    }

    /** Asserts that the navigation, its page and their states all have the given URL. */
    private static void assertUrls(String url, AwNavigationState navigationState) {
        AwNavigation navigation = navigationState.getNavigation();
        AwPageState pageState = navigationState.getPageState();
        Assert.assertNotNull(pageState);
        Assert.assertEquals(url, navigation.getUrl());
        Assert.assertEquals(url, navigation.getPage().getUrl());
        Assert.assertEquals(url, navigationState.getUrl());
        Assert.assertEquals(url, pageState.getUrl());
        Assert.assertEquals(url, pageState.getPage().getUrl());
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testReload() throws Throwable {
        String url = mWebServer.setResponse("/page.html", "<html><body>Hello</body></html>", null);

        // Load initial page
        mActivityTestRule.loadUrlSync(
                mTestContainerView.getAwContents(), mContentsClient.getOnPageFinishedHelper(), url);

        // Reload
        mActivityTestRule.reloadSync(
                mTestContainerView.getAwContents(), mContentsClient.getOnPageFinishedHelper());

        AwNavigation navigation = mNavigationListener.getLastCompletedNavigation();
        Assert.assertNotNull(navigation);
        Assert.assertEquals(url, navigation.getUrl());
        Assert.assertTrue(navigation.isReload());
        Assert.assertFalse(navigation.isHistory());
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testHistoryNavigation() throws Throwable {
        String url1 =
                mWebServer.setResponse("/page1.html", "<html><body>Page 1</body></html>", null);
        String url2 =
                mWebServer.setResponse("/page2.html", "<html><body>Page 2</body></html>", null);

        // Load Page 1
        mActivityTestRule.loadUrlSync(
                mTestContainerView.getAwContents(),
                mContentsClient.getOnPageFinishedHelper(),
                url1);

        // Load Page 2
        mActivityTestRule.loadUrlSync(
                mTestContainerView.getAwContents(),
                mContentsClient.getOnPageFinishedHelper(),
                url2);

        // Go Back
        int currentCallCount = mContentsClient.getOnPageStartedHelper().getCallCount();
        ThreadUtils.runOnUiThreadBlocking(() -> mTestContainerView.getAwContents().goBack());
        mContentsClient.getOnPageStartedHelper().waitForCallback(currentCallCount);

        AwNavigation backNavigation = mNavigationListener.getLastCompletedNavigation();
        Assert.assertNotNull(backNavigation);
        Assert.assertEquals(url1, backNavigation.getUrl());
        Assert.assertTrue(backNavigation.isHistory());
        Assert.assertTrue(backNavigation.isBack());
        Assert.assertFalse(backNavigation.isForward());

        // Go Forward
        currentCallCount = mContentsClient.getOnPageStartedHelper().getCallCount();
        ThreadUtils.runOnUiThreadBlocking(() -> mTestContainerView.getAwContents().goForward());
        mContentsClient.getOnPageStartedHelper().waitForCallback(currentCallCount);

        AwNavigation forwardNavigation = mNavigationListener.getLastCompletedNavigation();
        Assert.assertNotNull(forwardNavigation);
        Assert.assertEquals(url2, forwardNavigation.getUrl());
        Assert.assertTrue(forwardNavigation.isHistory());
        Assert.assertFalse(forwardNavigation.isBack());
        Assert.assertTrue(forwardNavigation.isForward());
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testErrorPageNavigation() throws Throwable {
        String badUrl = "http://fake.domain.test/a.html";

        // Load bad URL
        mActivityTestRule.loadUrlAsync(mTestContainerView.getAwContents(), badUrl);

        // Wait for navigation to complete using polling to avoid race conditions with
        // onPageFinished
        AwActivityTestRule.pollInstrumentationThread(
                () -> mNavigationListener.getLastCompletedNavigation() != null);

        AwNavigation navigation = mNavigationListener.getLastCompletedNavigation();
        Assert.assertNotNull(navigation);
        Assert.assertEquals(badUrl, navigation.getUrl());
        Assert.assertTrue(navigation.didCommit()); // Error pages do commit in Chromium
        Assert.assertTrue(navigation.didCommitErrorPage());
        Assert.assertNotNull(navigation.getWebResourceError());
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testNavigationVisibleCallback() throws Throwable {
        String url = mWebServer.setResponse("/page.html", "<html><body>Hello</body></html>", null);

        mActivityTestRule.loadUrlSync(
                mTestContainerView.getAwContents(), mContentsClient.getOnPageFinishedHelper(), url);
        // Wait for navigation to be visible
        AwActivityTestRule.pollInstrumentationThread(
                () -> mNavigationListener.getLastVisibleNavigation() != null);

        AwNavigation navigation = mNavigationListener.getLastVisibleNavigation();
        Assert.assertNotNull(navigation);
        Assert.assertEquals(url, navigation.getUrl());
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testNavigationVisibleCallback_followUpCrossDocumentNavigation() throws Throwable {
        String page1Url =
mWebServer.setResponse("/page1.html", "<html><body>Page 1</body></html>", null);
        String page2Url =
                mWebServer.setResponse("/page2.html", "<html><body>Page 2</body></html>", null);
        // Load initial page
        mActivityTestRule.loadUrlSync(
                mTestContainerView.getAwContents(),
                mContentsClient.getOnPageFinishedHelper(),
                page1Url);
        // Wait for navigation to be visible
        AwActivityTestRule.pollInstrumentationThread(
                () -> mNavigationListener.getLastVisibleNavigation() != null);
        AwNavigation firstNavigation = mNavigationListener.getLastVisibleNavigation();
        Assert.assertNotNull(firstNavigation);
        Assert.assertEquals(page1Url, firstNavigation.getUrl());

        // Navigate to page 2
        mActivityTestRule.loadUrlSync(
                mTestContainerView.getAwContents(),
                mContentsClient.getOnPageFinishedHelper(),
                page2Url);
        // Wait for navigation to be visible
        AwActivityTestRule.pollInstrumentationThread(
                () -> {
                    AwNavigation visibleNavigation = mNavigationListener.getLastVisibleNavigation();
                    return visibleNavigation != null && !visibleNavigation.equals(firstNavigation);
                });

        AwNavigation navigation = mNavigationListener.getLastVisibleNavigation();
        Assert.assertNotNull(navigation);
        Assert.assertEquals(page2Url, navigation.getUrl());
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testNavigationVisibleCallback_followUpSameDocumentNavigation() throws Throwable {
        String url = mWebServer.setResponse("/page.html", "<html><body>Hello</body></html>", null);
        String fragmentUrl = url + "#fragment";
        // Load initial page
        mActivityTestRule.loadUrlSync(
                mTestContainerView.getAwContents(), mContentsClient.getOnPageFinishedHelper(), url);
        // Wait for navigation to be visible
        AwActivityTestRule.pollInstrumentationThread(
                () -> mNavigationListener.getLastVisibleNavigation() != null);
        AwNavigation firstNavigation = mNavigationListener.getLastVisibleNavigation();
        Assert.assertNotNull(firstNavigation);
        Assert.assertEquals(url, firstNavigation.getUrl());

        // Navigate to fragment
        mActivityTestRule.loadUrlSync(
                mTestContainerView.getAwContents(),
                mContentsClient.getOnPageFinishedHelper(),
                fragmentUrl);
        // Wait for navigation to be visible
        AwActivityTestRule.pollInstrumentationThread(
                () -> {
                    AwNavigation visibleNavigation = mNavigationListener.getLastVisibleNavigation();
                    return visibleNavigation != null && !visibleNavigation.equals(firstNavigation);
                });

        AwNavigation navigation = mNavigationListener.getLastVisibleNavigation();
        Assert.assertNotNull(navigation);
        Assert.assertEquals(fragmentUrl, navigation.getUrl());
        Assert.assertTrue(navigation.isSameDocument());
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testNavigationStartTime() throws Throwable {
        long timeBeforeStart = SystemClock.uptimeMillis();
        String url = mWebServer.setResponse("/time.html", "<html><body>Time</body></html>", null);

        mActivityTestRule.loadUrlSync(
                mTestContainerView.getAwContents(), mContentsClient.getOnPageFinishedHelper(), url);

        AwNavigation navigation = mNavigationListener.getLastCompletedNavigation();
        Assert.assertNotNull(navigation);

        long startTime = navigation.getNavigationStartUptimeMillis();
        long timeAfterFinished = SystemClock.uptimeMillis();

        Assert.assertTrue("Start time should be positive", startTime > 0);
        Assert.assertTrue(
                "Start time should be after test start",
                startTime >= timeBeforeStart);
        Assert.assertTrue(
                "Start time should be before or equal to finish time",
                startTime <= timeAfterFinished);
    }

    /** Calls stopLoading() from onNavigationStarted() or onNavigationRedirected(). */
    private static class StopLoadingNavigationListener extends TestAwNavigationListener {
        private final AwContents mAwContents;
        private final boolean mStopOnRedirect;

        StopLoadingNavigationListener(AwContents awContents, boolean stopOnRedirect) {
            super(new CallbackHelper());
            mAwContents = awContents;
            mStopOnRedirect = stopOnRedirect;
        }

        @Override
        public void onNavigationStarted(AwNavigationState navigationState) {
            super.onNavigationStarted(navigationState);
            if (!mStopOnRedirect) mAwContents.stopLoading();
        }

        @Override
        public void onNavigationRedirected(
                AwNavigationState navigationState,
                Map<String, String> responseHeaders,
                int statusCode) {
            super.onNavigationRedirected(navigationState, responseHeaders, statusCode);
            if (mStopOnRedirect) mAwContents.stopLoading();
        }
    }

    private void doTestStopLoadingInNavigationCallback(boolean stopOnRedirect) throws Throwable {
        AwContents awContents = mTestContainerView.getAwContents();
        String page1Url =
                mWebServer.setResponse("/page1.html", "<html><body>Page 1</body></html>", null);
        String page2Url =
                mWebServer.setResponse("/page2.html", "<html><body>Page 2</body></html>", null);
        mActivityTestRule.loadUrlSync(
                awContents, mContentsClient.getOnPageFinishedHelper(), page1Url);
        AwNavigation page1Navigation = mNavigationListener.getLastCompletedNavigation();
        // Wait for page 1's onNavigationVisible(), so that listeners added below don't get it.
        AwActivityTestRule.pollInstrumentationThread(
                () -> page1Navigation.equals(mNavigationListener.getLastVisibleNavigation()));

        // Added after `mNavigationListener`, so `mNavigationListener` gets each callback before
        // the navigation is stopped. Listeners added after `stopper` would currently get
        // onNavigationCompleted() before onNavigationStarted() (https://crbug.com/577964537).
        StopLoadingNavigationListener stopper =
                new StopLoadingNavigationListener(awContents, stopOnRedirect);
        ThreadUtils.runOnUiThreadBlocking(
                () -> awContents.getNavigationClient().addListener(stopper));

        mActivityTestRule.loadUrlAsync(
                awContents,
                stopOnRedirect ? mWebServer.setRedirect("/redirect.html", page2Url) : page2Url);
        AwActivityTestRule.pollInstrumentationThread(
                () -> {
                    AwNavigation navigation = mNavigationListener.getLastCompletedNavigation();
                    return navigation != null && !navigation.equals(page1Navigation);
                });

        // The navigation was stopped, and the WebView stays on the previous page.
        Assert.assertFalse(mNavigationListener.getLastCompletedNavigation().didCommit());
        Assert.assertEquals(
                page1Url,
                ThreadUtils.runOnUiThreadBlocking(() -> awContents.getLastCommittedUrl()));
    }

    // Tests that calling stopLoading() from onNavigationStarted() doesn't crash and keeps the
    // WebView on the previous page.
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testStopLoadingInOnNavigationStarted() throws Throwable {
        doTestStopLoadingInNavigationCallback(/* stopOnRedirect= */ false);
    }

    // Same as above, but calls stopLoading() from onNavigationRedirected().
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testStopLoadingInOnNavigationRedirected() throws Throwable {
        doTestStopLoadingInNavigationCallback(/* stopOnRedirect= */ true);
    }
}
