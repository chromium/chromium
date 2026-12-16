// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.test;

import static androidx.test.espresso.intent.Intents.intending;

import static org.hamcrest.MatcherAssert.assertThat;
import static org.hamcrest.Matchers.greaterThanOrEqualTo;
import static org.hamcrest.Matchers.not;

import android.app.Activity;
import android.app.Instrumentation.ActivityResult;
import android.content.Intent;
import android.net.Uri;
import android.os.ParcelFileDescriptor;

import androidx.test.espresso.intent.Intents;
import androidx.test.espresso.intent.matcher.IntentMatchers;
import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.AfterClass;
import org.junit.Assert;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.Parameterized;
import org.junit.runners.Parameterized.UseParametersRunnerFactory;

import org.chromium.android_webview.AwContents;
import org.chromium.android_webview.ContentRestrictionRequestBypassedThrottleReason;
import org.chromium.android_webview.common.AwFeatures;
import org.chromium.android_webview.test.util.CommonResources;
import org.chromium.base.AconfigFlaggedApiDelegate;
import org.chromium.base.CallbackUtils;
import org.chromium.base.ContextUtils;
import org.chromium.base.Promise;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.net.test.util.TestWebServer;
import org.chromium.ui.base.DeviceFormFactor;

import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.Locale;
import java.util.concurrent.Executor;
import java.util.concurrent.atomic.AtomicInteger;

/** Test integration with content restriction on WebViews. */
@RunWith(Parameterized.class)
@UseParametersRunnerFactory(AwJUnit4ClassRunnerWithParameters.Factory.class)
@Batch(Batch.PER_CLASS)
public class AwContentRestrictionTest extends AwParameterizedTest {
    @Rule public AwActivityTestRule mActivityTestRule;

    private static final String ALLOWED_SITE_1_TITLE = "Allowed Site 1";
    private static final String ALLOWED_SITE_1_PATH = "/allowed1.html";
    private static final String ALLOWED_SITE_2_TITLE = "Allowed Site 2";
    private static final String ALLOWED_SITE_2_PATH = "/allowed2.html";
    private static final String BLOCKED_SITE_TITLE = "Blocked Site";
    private static final String BLOCKED_SITE_PATH = "/blocked.html";
    private static final String GO_BACK_LINK_ID = "back-link";
    private static final String LEARN_MORE_LINK_ID = "learn-more-link";
    private static final String ALLOWED_PAYLOAD = "allowed";
    private static final String BLOCKED_PAYLOAD = "blocked";
    private static final String REDIRECT_SITE_PATH = "/redirect.html";
    private static final String REQUEST_BYPASSED_THROTTLE_HISTOGRAM =
            "Android.WebView.ContentRestriction.RequestBypassedThrottleReason";
    private static final double MIN_TOUCH_TARGET_SIZE_PX = 48.0;

    private AwContents mAwContents;
    private TestWebServer mWebServer;
    private static TestAconfigDelegate sTestAconfigDelegate;
    private final TestAwContentsClient mContentsClient = new TestAwContentsClient();

    /**
     * Test implementation of {@link AconfigFlaggedApiDelegate} to mock out Android platform
     * dependencies for the content restriction feature. This is marked static to simplify
     * registration before app process startup that is shared across all tests.
     */
    private static class TestAconfigDelegate implements AconfigFlaggedApiDelegate {
        private final AtomicInteger mIsContentRestrictionEnabledCallCount = new AtomicInteger(0);

        @Override
        public boolean isContentRestrictionEnabled() {
            mIsContentRestrictionEnabledCallCount.incrementAndGet();
            return true;
        }

        public int getIsContentRestrictionEnabledCallCount() {
            return mIsContentRestrictionEnabledCallCount.get();
        }

        @Override
        public Promise<Boolean> requestContentRestrictionClassification(
                Uri uri, ParcelFileDescriptor requestBody, String mimeType, Executor executor) {
            boolean allow = true;
            if (uri.getPath() != null && uri.getPath().contains(BLOCKED_SITE_PATH)) {
                allow = false;
            }
            if (requestBody != null) {
                try (ParcelFileDescriptor.AutoCloseInputStream inputStream =
                                new ParcelFileDescriptor.AutoCloseInputStream(requestBody);
                        BufferedReader reader =
                                new BufferedReader(
                                        new InputStreamReader(
                                                inputStream, StandardCharsets.UTF_8))) {
                    StringBuilder bodyBuilder = new StringBuilder();
                    String line = reader.readLine();
                    while (line != null) {
                        bodyBuilder.append(line);
                        line = reader.readLine();
                    }
                    String requestPayload = bodyBuilder.toString();
                    if (requestPayload.equals(BLOCKED_PAYLOAD)) {
                        allow = false;
                    }
                } catch (Exception e) {
                    throw new RuntimeException("Failed to read request body", e);
                }
            }
            return Promise.fulfilled(allow);
        }

        @Override
        public boolean sendShowRestrictedContentIntent(Uri uri) {
            Intent intent = new Intent(Intent.ACTION_VIEW, uri);
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            ContextUtils.getApplicationContext().startActivity(intent);
            return true;
        }
    }

    @BeforeClass
    public static void setUpClass() {
        sTestAconfigDelegate = new TestAconfigDelegate();
        AconfigFlaggedApiDelegate.setInstanceForTesting(sTestAconfigDelegate);
    }

    @AfterClass
    public static void tearDownClass() {
        AconfigFlaggedApiDelegate.setInstanceForTesting(null);
        sTestAconfigDelegate = null;
    }

    public AwContentRestrictionTest(AwSettingsMutation param) {
        this.mActivityTestRule = new AwActivityTestRule(param.getMutation());
    }

    @Before
    public void setUp() throws Exception {
        mWebServer = TestWebServer.start();

        AwTestContainerView testContainerView =
                mActivityTestRule.createAwTestContainerViewOnMainSync(mContentsClient);
        mAwContents = testContainerView.getAwContents();
        AwActivityTestRule.enableJavaScriptOnUiThread(mAwContents);
        setUpWebServer();
    }

    @After
    public void tearDown() throws Exception {
        mActivityTestRule.destroyAwContentsOnMainSync(mAwContents);
        mWebServer.shutdown();
    }

    private void setUpWebServer() {
        mWebServer.setResponse(
                ALLOWED_SITE_1_PATH,
                "<html><head><title>" + ALLOWED_SITE_1_TITLE + "</title></head></html>",
                null);
        mWebServer.setResponse(
                ALLOWED_SITE_2_PATH,
                "<html><head><title>" + ALLOWED_SITE_2_TITLE + "</title></head></html>",
                null);
        mWebServer.setResponse(
                BLOCKED_SITE_PATH,
                "<html><head><title>" + BLOCKED_SITE_TITLE + "</title></head></html>",
                null);
    }

    private void clickLinkById(String id) throws Exception {
        final String script = "document.getElementById('" + id + "').click()";
        mActivityTestRule.executeJavaScriptAndWaitForResult(mAwContents, mContentsClient, script);
    }

    private void assertMinTouchTargetSize(String id) throws Exception {
        for (String dimension : new String[] {"width", "height"}) {
            String script =
                    String.format(
                            Locale.US,
                            "document.getElementById('%s').getBoundingClientRect().%s",
                            id,
                            dimension);
            double size =
                    Double.parseDouble(
                            mActivityTestRule.executeJavaScriptAndWaitForResult(
                                    mAwContents, mContentsClient, script));
            assertThat(
                    "Element " + id + " " + dimension,
                    size,
                    greaterThanOrEqualTo(MIN_TOUCH_TARGET_SIZE_PX));
        }
    }

    private boolean isElementVisible(String id) {
        try {
            String script =
                    "var el = document.getElementById('"
                            + id
                            + "'); el != null && window.getComputedStyle(el).display !== 'none'";
            String result =
                    mActivityTestRule.executeJavaScriptAndWaitForResult(
                            mAwContents, mContentsClient, script, false);
            return result.equals("true");
        } catch (Exception e) {
            return false;
        }
    }

    private void waitForInterstitialPageLoad() {
        CriteriaHelper.pollInstrumentationThread(
                () -> isElementVisible(LEARN_MORE_LINK_ID),
                "Interstitial element should appear to confirm page load",
                AwActivityTestRule.WAIT_TIMEOUT_MS,
                AwActivityTestRule.CHECK_INTERVAL);
    }

    private int getNavigationHistoryEntryCount() throws Exception {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> mAwContents.getNavigationHistory().getEntryCount());
    }

    private int getNavigationHistoryCurrentEntryIndex() throws Exception {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> mAwContents.getNavigationHistory().getCurrentEntryIndex());
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @EnableFeatures({AwFeatures.WEBVIEW_CONTENT_RESTRICTION_SUPPORT})
    public void testAllowedSites() throws Throwable {
        int initialHistoryCount = getNavigationHistoryEntryCount();
        mActivityTestRule.loadUrlSync(
                mAwContents,
                mContentsClient.getOnPageFinishedHelper(),
                mWebServer.getResponseUrl(ALLOWED_SITE_1_PATH));

        // The first load replaces the initial empty entry, so the count does not increase.
        Assert.assertEquals(initialHistoryCount, getNavigationHistoryEntryCount());
        mActivityTestRule.loadUrlSync(
                mAwContents,
                mContentsClient.getOnPageFinishedHelper(),
                mWebServer.getResponseUrl(ALLOWED_SITE_2_PATH));

        // The second load adds a new entry, so the count increases by 1.
        Assert.assertEquals(initialHistoryCount + 1, getNavigationHistoryEntryCount());
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @EnableFeatures({AwFeatures.WEBVIEW_CONTENT_RESTRICTION_SUPPORT})
    public void testClickLearnMoreDispatchesIntent() throws Throwable {
        mActivityTestRule.loadUrlAsync(mAwContents, mWebServer.getResponseUrl(BLOCKED_SITE_PATH));
        waitForInterstitialPageLoad();
        try {
            Intents.init();
            intending(not(IntentMatchers.isInternal()))
                    .respondWith(new ActivityResult(Activity.RESULT_OK, null));
            clickLinkById(LEARN_MORE_LINK_ID);
            CriteriaHelper.pollInstrumentationThread(
                    () -> Intents.getIntents().size() > 0, "An intent should be received");

            Intent intent = Intents.getIntents().get(0);
            Assert.assertEquals(Intent.ACTION_VIEW, intent.getAction());
            Assert.assertEquals(
                    mWebServer.getResponseUrl(BLOCKED_SITE_PATH), intent.getDataString());
        } finally {
            Intents.release();
        }
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @EnableFeatures({AwFeatures.WEBVIEW_CONTENT_RESTRICTION_SUPPORT})
    public void testClickGoBackTriggersNavigation() throws Throwable {
        mActivityTestRule.loadUrlSync(
                mAwContents,
                mContentsClient.getOnPageFinishedHelper(),
                mWebServer.getResponseUrl(ALLOWED_SITE_1_PATH));
        int initialHistoryCount = getNavigationHistoryEntryCount();
        int initialHistoryIndex = getNavigationHistoryCurrentEntryIndex();

        mActivityTestRule.loadUrlAsync(mAwContents, mWebServer.getResponseUrl(BLOCKED_SITE_PATH));
        waitForInterstitialPageLoad();
        Assert.assertTrue("Go back link should be visible", isElementVisible(GO_BACK_LINK_ID));
        int afterBlockedHistoryCount = getNavigationHistoryEntryCount();
        Assert.assertEquals(
                "Blocked navigation should add a history entry",
                initialHistoryCount + 1,
                afterBlockedHistoryCount);
        clickLinkById(GO_BACK_LINK_ID);

        // Wait for the current history index to point back to the initial index.
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    try {
                        int currentIndex = getNavigationHistoryCurrentEntryIndex();
                        return currentIndex == initialHistoryIndex;
                    } catch (Exception e) {
                        return false;
                    }
                },
                "History index should return to initial after clicking go back",
                AwActivityTestRule.WAIT_TIMEOUT_MS,
                AwActivityTestRule.CHECK_INTERVAL);
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @EnableFeatures({
        AwFeatures.WEBVIEW_CONTENT_RESTRICTION_SUPPORT,
        AwFeatures.WEBVIEW_CONTENT_RESTRICTION_REQUEST_BODY_SUPPORT
    })
    public void testAllowedRequestPayloadClassification() throws Throwable {
        int initialHistoryCount = getNavigationHistoryEntryCount();
        mActivityTestRule.loadUrlSync(
                mAwContents,
                mContentsClient.getOnPageFinishedHelper(),
                mWebServer.getResponseUrl(ALLOWED_SITE_1_PATH));

        // The first load replaces the initial empty entry, so the count does not increase.
        Assert.assertEquals(initialHistoryCount, getNavigationHistoryEntryCount());
        mActivityTestRule.postUrlSync(
                mAwContents,
                mContentsClient.getOnPageFinishedHelper(),
                mWebServer.getResponseUrl(ALLOWED_SITE_2_PATH),
                ALLOWED_PAYLOAD.getBytes(java.nio.charset.StandardCharsets.UTF_8));

        // The second load adds a new entry, so the count increases by 1.
        Assert.assertEquals(initialHistoryCount + 1, getNavigationHistoryEntryCount());
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @EnableFeatures({
        AwFeatures.WEBVIEW_CONTENT_RESTRICTION_SUPPORT,
        AwFeatures.WEBVIEW_CONTENT_RESTRICTION_REQUEST_BODY_SUPPORT
    })
    public void testBlockedRequestPayloadClassification() throws Throwable {
        mActivityTestRule.postUrlAsync(
                mAwContents,
                mWebServer.getResponseUrl(ALLOWED_SITE_1_PATH),
                BLOCKED_PAYLOAD.getBytes(java.nio.charset.StandardCharsets.UTF_8));
        waitForInterstitialPageLoad();
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @EnableFeatures({AwFeatures.WEBVIEW_CONTENT_RESTRICTION_SUPPORT})
    @DisableFeatures({AwFeatures.WEBVIEW_CONTENT_RESTRICTION_REQUEST_BODY_SUPPORT})
    public void testBlockedRequestPayloadAllowedWhenRequestBodySupportDisabled() throws Throwable {
        mActivityTestRule.postUrlSync(
                mAwContents,
                mContentsClient.getOnPageFinishedHelper(),
                mWebServer.getResponseUrl(ALLOWED_SITE_1_PATH),
                BLOCKED_PAYLOAD.getBytes(java.nio.charset.StandardCharsets.UTF_8));
        Assert.assertEquals(
                ALLOWED_SITE_1_TITLE, mActivityTestRule.getTitleOnUiThread(mAwContents));
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @EnableFeatures({AwFeatures.WEBVIEW_CONTENT_RESTRICTION_SUPPORT})
    public void testGoBackLinkHiddenWhenCannotGoBack() throws Throwable {
        mActivityTestRule.loadUrlAsync(mAwContents, mWebServer.getResponseUrl(BLOCKED_SITE_PATH));
        waitForInterstitialPageLoad();
        Assert.assertFalse("Go back link should be hidden", isElementVisible(GO_BACK_LINK_ID));
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @EnableFeatures({AwFeatures.WEBVIEW_CONTENT_RESTRICTION_SUPPORT})
    @DisableIf.Device(DeviceFormFactor.AUTOMOTIVE) // crbug.com/597508278
    public void testInterstitialLinksMeetMinTouchTargetSize() throws Throwable {
        // Navigate to an allowed site first so both Back and Learn more links are visible.
        mActivityTestRule.loadUrlSync(
                mAwContents,
                mContentsClient.getOnPageFinishedHelper(),
                mWebServer.getResponseUrl(ALLOWED_SITE_1_PATH));
        mActivityTestRule.loadUrlAsync(mAwContents, mWebServer.getResponseUrl(BLOCKED_SITE_PATH));
        waitForInterstitialPageLoad();
        Assert.assertTrue("Go back link should be visible", isElementVisible(GO_BACK_LINK_ID));

        assertMinTouchTargetSize(GO_BACK_LINK_ID);
        assertMinTouchTargetSize(LEARN_MORE_LINK_ID);
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @EnableFeatures({AwFeatures.WEBVIEW_CONTENT_RESTRICTION_SUPPORT})
    public void testRedirectToBlockedSite() throws Throwable {
        String redirectUrl =
                mWebServer.setRedirect(
                        REDIRECT_SITE_PATH, mWebServer.getResponseUrl(BLOCKED_SITE_PATH));
        mActivityTestRule.loadUrlAsync(mAwContents, redirectUrl);
        waitForInterstitialPageLoad();
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @EnableFeatures({AwFeatures.WEBVIEW_CONTENT_RESTRICTION_SUPPORT})
    public void testRedirectToAllowedSite() throws Throwable {
        String redirectUrl =
                mWebServer.setRedirect(
                        REDIRECT_SITE_PATH, mWebServer.getResponseUrl(ALLOWED_SITE_2_PATH));
        int initialHistoryCount = getNavigationHistoryEntryCount();
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), redirectUrl);

        Assert.assertEquals(initialHistoryCount, getNavigationHistoryEntryCount());
        Assert.assertEquals(
                ALLOWED_SITE_2_TITLE, mActivityTestRule.getTitleOnUiThread(mAwContents));
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @EnableFeatures({AwFeatures.WEBVIEW_CONTENT_RESTRICTION_SUPPORT})
    @RequiresRestart(
            "SyncContentRestrictionEnabledState runs once on AwBrowserContext creation, "
                    + "so subsequent parameterized runs in the same batched process never "
                    + "trigger the startup check on the fresh TestAconfigDelegate.")
    public void testContentRestrictionEnabledCached() throws Throwable {
        // Ensure the initial asynchronous check on startup has completed.
        CriteriaHelper.pollInstrumentationThread(
                () -> sTestAconfigDelegate.getIsContentRestrictionEnabledCallCount() > 0,
                "Initial content restriction check should complete");
        int initialCallCount = sTestAconfigDelegate.getIsContentRestrictionEnabledCallCount();

        // Perform multiple navigations (both allowed and blocked sites) to track JNI call count.
        mActivityTestRule.loadUrlSync(
                mAwContents,
                mContentsClient.getOnPageFinishedHelper(),
                mWebServer.getResponseUrl(ALLOWED_SITE_1_PATH));
        Assert.assertEquals(
                ALLOWED_SITE_1_TITLE, mActivityTestRule.getTitleOnUiThread(mAwContents));

        mActivityTestRule.loadUrlSync(
                mAwContents,
                mContentsClient.getOnPageFinishedHelper(),
                mWebServer.getResponseUrl(ALLOWED_SITE_2_PATH));
        Assert.assertEquals(
                ALLOWED_SITE_2_TITLE, mActivityTestRule.getTitleOnUiThread(mAwContents));

        mActivityTestRule.loadUrlAsync(mAwContents, mWebServer.getResponseUrl(BLOCKED_SITE_PATH));
        waitForInterstitialPageLoad();

        // Ensure that the cached value of the content restriction enabled state is used across all
        // navigations.
        Assert.assertEquals(
                "isContentRestrictionEnabled JNI should not be queried during navigations",
                initialCallCount,
                sTestAconfigDelegate.getIsContentRestrictionEnabledCallCount());
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @EnableFeatures({AwFeatures.WEBVIEW_CONTENT_RESTRICTION_SUPPORT})
    public void testRecordRequestBypassedThrottle_samePageNavigation() throws Throwable {
        mActivityTestRule.loadUrlSync(
                mAwContents,
                mContentsClient.getOnPageFinishedHelper(),
                mWebServer.getResponseUrl(ALLOWED_SITE_1_PATH));
        try (HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        REQUEST_BYPASSED_THROTTLE_HISTOGRAM,
                        ContentRestrictionRequestBypassedThrottleReason.SAME_PAGE_NAVIGATION)) {
            mActivityTestRule.loadUrlSync(
                    mAwContents,
                    mContentsClient.getOnPageFinishedHelper(),
                    mWebServer.getResponseUrl(ALLOWED_SITE_1_PATH) + "#section");
        }
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @EnableFeatures({AwFeatures.WEBVIEW_CONTENT_RESTRICTION_SUPPORT})
    public void testRecordRequestBypassedThrottle_urlOverride() throws Throwable {
        // shouldOverrideUrlLoading is only triggered with renderer initiated navigations,
        // so we create a page with a link and simulate a link click.
        final String pageWithLink =
                CommonResources.makeHtmlPageWithSimpleLinkTo(
                        mWebServer.getResponseUrl(ALLOWED_SITE_2_PATH));
        final String pageWithLinkUrl =
                mWebServer.setResponse("/page_with_link.html", pageWithLink, null);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), pageWithLinkUrl);

        TestAwContentsClient.ShouldOverrideUrlLoadingHelper urlOverrideHelper =
                mContentsClient.getShouldOverrideUrlLoadingHelper();
        urlOverrideHelper.setShouldOverrideUrlLoadingReturnValue(true);
        int callCount = urlOverrideHelper.getCallCount();
        try (HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        REQUEST_BYPASSED_THROTTLE_HISTOGRAM,
                        ContentRestrictionRequestBypassedThrottleReason.URL_OVERRIDE)) {
            clickLinkById("link");
            urlOverrideHelper.waitForCallback(callCount);
        } finally {
            urlOverrideHelper.setShouldOverrideUrlLoadingReturnValue(false);
        }
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @EnableFeatures({AwFeatures.WEBVIEW_CONTENT_RESTRICTION_SUPPORT})
    public void testRecordRequestBypassedThrottle_requestIntercept() throws Throwable {
        final String interceptedPath = "/intercepted.html";
        TestAwContentsClient.ShouldInterceptRequestHelper interceptHelper =
                mContentsClient.getShouldInterceptRequestHelper();
        interceptHelper.enqueueHtmlResponse("<html><body>intercepted</body></html>", null);
        int callCount = interceptHelper.getCallCount();
        try (HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        REQUEST_BYPASSED_THROTTLE_HISTOGRAM,
                        ContentRestrictionRequestBypassedThrottleReason.REQUEST_INTERCEPT)) {
            mActivityTestRule.loadUrlSync(
                    mAwContents,
                    mContentsClient.getOnPageFinishedHelper(),
                    mWebServer.getResponseUrl(interceptedPath));
            interceptHelper.waitForCallback(callCount);
            // Ensure UI thread has processed the posted histogram recording task.
            ThreadUtils.runOnUiThreadBlocking(CallbackUtils.emptyRunnable());
        }
    }
}
