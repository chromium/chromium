// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.test;

import static org.chromium.android_webview.test.AwActivityTestRule.SCALED_WAIT_TIMEOUT_MS;

import android.view.ViewGroup;
import android.webkit.JavascriptInterface;
import android.webkit.WebSettings;

import androidx.test.InstrumentationRegistry;
import androidx.test.filters.LargeTest;

import com.google.common.util.concurrent.SettableFuture;

import org.json.JSONObject;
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
import org.chromium.android_webview.AwSettings;
import org.chromium.android_webview.client_hints.AwUserAgentMetadata;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.content_public.browser.test.util.HistoryUtils;
import org.chromium.content_public.browser.test.util.TestCallbackHelperContainer.OnPageCommitVisibleHelper;
import org.chromium.content_public.browser.test.util.TestCallbackHelperContainer.OnPageFinishedHelper;
import org.chromium.content_public.browser.test.util.TestCallbackHelperContainer.OnPageStartedHelper;
import org.chromium.net.test.EmbeddedTestServer;

import java.util.ArrayList;
import java.util.Map;
import java.util.concurrent.TimeUnit;

@RunWith(Parameterized.class)
@UseParametersRunnerFactory(AwJUnit4ClassRunnerWithParameters.Factory.class)
@DoNotBatch(reason = "Tests that need browser start are incompatible with @Batch")
public class AwBackForwardCacheTest extends AwParameterizedTest {

    private static final String TAG = "AwBackForwardCacheTest";

    @Rule public AwActivityTestRule mActivityTestRule;

    private AwTestContainerView mTestContainerView;
    private AwContents mAwContents;

    private static final String INITIAL_URL = "/android_webview/test/data/verify_bfcache.html";
    private static final String FORWARD_URL = "/android_webview/test/data/verify_bfcache2.html";
    private static final String THIRD_URL = "/android_webview/test/data/green.html";

    private String mInitialUrl;
    private String mForwardUrl;
    private String mThirdUrl;

    private TestAwContentsClient mContentsClient = new TestAwContentsClient();

    private EmbeddedTestServer mTestServer;

    private TestPageLoadedNotifier mLoadedNotifier;

    public AwBackForwardCacheTest(AwSettingsMutation param) {
        this.mActivityTestRule = new AwActivityTestRule(param.getMutation());
    }

    @Before
    public void setUp() throws Exception {
        mContentsClient = new TestAwContentsClient();
        mTestContainerView = mActivityTestRule.createAwTestContainerViewOnMainSync(mContentsClient);

        mAwContents = mTestContainerView.getAwContents();
        AwActivityTestRule.enableJavaScriptOnUiThread(mAwContents);
        mTestServer =
                EmbeddedTestServer.createAndStartServer(
                        InstrumentationRegistry.getInstrumentation().getContext());
        mInitialUrl = mTestServer.getURL(INITIAL_URL);
        mForwardUrl = mTestServer.getURL(FORWARD_URL);
        mThirdUrl = mTestServer.getURL(THIRD_URL);

        // The future is for waiting until page fully loaded.
        // We use this future instead of `DidFinishLoad` since this callback
        // will not get called if a page is restored from BFCache.
        mLoadedNotifier = new TestPageLoadedNotifier();
        mLoadedNotifier.setFuture(SettableFuture.create());
        String name = "awFullyLoadedFuture";
        AwActivityTestRule.addJavascriptInterfaceOnUiThread(mAwContents, mLoadedNotifier, name);
    }

    @After
    public void tearDown() {
        mTestServer.stopAndDestroyServer();
    }

    private void navigateForward() throws Throwable {
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mForwardUrl);
    }

    private void navigateBack() throws Throwable {
        navigateBackToUrl(mInitialUrl);
    }

    private void navigateBackToUrl(String url) throws Throwable {
        // Create a new future to avoid the future set in the initial load.
        SettableFuture<Boolean> pageFullyLoadedFuture = SettableFuture.create();
        mLoadedNotifier.setFuture(pageFullyLoadedFuture);
        // Traditionally we use onPageFinishedHelper which is no longer
        // valid with BFCache working.
        // The onPageFinishedHelper is called in `DidFinishLoad` callback
        // in the web contents observer. If the page is restored from the
        // BFCache, this function will not get called since the onload event
        // is already fired when the page was navigated into for the first time.
        // We use onPageStartedHelper instead. This function correspond to
        // `didFinishNavigationInPrimaryMainFrame`.
        OnPageStartedHelper startHelper = mContentsClient.getOnPageStartedHelper();
        int originalCallCount = startHelper.getCallCount();
        HistoryUtils.goBackSync(
                InstrumentationRegistry.getInstrumentation(),
                mAwContents.getWebContents(),
                startHelper);
        Assert.assertEquals(startHelper.getUrl(), url);
        Assert.assertEquals(startHelper.getCallCount(), originalCallCount + 1);
        // Wait for the page to be fully loaded
        Assert.assertEquals(
                true, pageFullyLoadedFuture.get(SCALED_WAIT_TIMEOUT_MS, TimeUnit.MILLISECONDS));
    }

    private void navigateForwardToUrl(String url) throws Throwable {
        // Create a new future to avoid the future set in the initial load.
        SettableFuture<Boolean> pageFullyLoadedFuture = SettableFuture.create();
        mLoadedNotifier.setFuture(pageFullyLoadedFuture);
        // Traditionally we use onPageFinishedHelper which is no longer
        // valid with BFCache working.
        // The onPageFinishedHelper is called in `DidFinishLoad` callback
        // in the web contents observer. If the page is restored from the
        // BFCache, this function will not get called since the onload event
        // is already fired when the page was navigated into for the first time.
        // We use onPageStartedHelper instead. This function correspond to
        // `didFinishNavigationInPrimaryMainFrame`.
        OnPageStartedHelper startHelper = mContentsClient.getOnPageStartedHelper();
        int originalCallCount = startHelper.getCallCount();
        HistoryUtils.goForwardSync(
                InstrumentationRegistry.getInstrumentation(),
                mAwContents.getWebContents(),
                startHelper);
        Assert.assertEquals(startHelper.getUrl(), url);
        Assert.assertEquals(startHelper.getCallCount(), originalCallCount + 1);
        // Wait for the page to be fully loaded
        Assert.assertEquals(
                true, pageFullyLoadedFuture.get(SCALED_WAIT_TIMEOUT_MS, TimeUnit.MILLISECONDS));
    }

    private void navigateForwardAndBack() throws Throwable {
        navigateForward();
        navigateBack();
    }

    private boolean isPageShowPersisted() throws Exception {
        String isPersisted =
                mActivityTestRule.executeJavaScriptAndWaitForResult(
                        mAwContents, mContentsClient, "isPageShowPersisted");
        return isPersisted.equals("true");
    }

    private String getNotRestoredReasons() throws Exception {
        // https://github.com/WICG/bfcache-not-restored-reason/blob/main/NotRestoredReason.md
        // If a page is not restored from the BFCache. The notRestoredReasons will contain a
        // detailed description about the reason. Otherwise it will be null (i.e. it's
        // restored from the BFCache).
        return mActivityTestRule.executeJavaScriptAndWaitForResult(
                mAwContents,
                mContentsClient,
                "JSON.stringify("
                        + "performance.getEntriesByType('navigation')[0].notRestoredReasons);");
    }

    private String extractSimpleReasonString(String notRestoredReasons) throws Exception {
        // Remove the escape character and the beginning and trailing quotes
        notRestoredReasons = notRestoredReasons.replace("\\", "");
        notRestoredReasons = notRestoredReasons.substring(1, notRestoredReasons.length() - 1);
        JSONObject jsonObj = new JSONObject(notRestoredReasons);
        return jsonObj.getJSONArray("reasons").getJSONObject(0).getString("reason");
    }

    private HistogramWatcher getNotRestoredReasonsHistogramWatcher(int reason) {
        return HistogramWatcher.newBuilder()
                .expectIntRecord(
                        "BackForwardCache.HistoryNavigationOutcome.NotRestoredReason", reason)
                .build();
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add({"enable-features=WebViewBackForwardCache"})
    public void testBFCacheEnabledWithFeatureFlag() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(false);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        navigateForwardAndBack();
        Assert.assertEquals("\"null\"", getNotRestoredReasons());
        Assert.assertTrue(isPageShowPersisted());
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testBFCacheEnabledThroughSettings() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheMaxPagesInCache(3);
        mAwContents.getSettings().setBackForwardCacheTimeoutInSeconds(600);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        navigateForwardAndBack();
        Assert.assertEquals("\"null\"", getNotRestoredReasons());
        Assert.assertTrue(isPageShowPersisted());
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testBFCacheWithMultiplePages() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mForwardUrl);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mThirdUrl);
        navigateBackToUrl(mForwardUrl);
        Assert.assertEquals("\"null\"", getNotRestoredReasons());
        Assert.assertTrue(isPageShowPersisted());
        navigateBackToUrl(mInitialUrl);
        Assert.assertEquals("\"null\"", getNotRestoredReasons());
        Assert.assertTrue(isPageShowPersisted());
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testBFCacheWithMultiplePages_MoreThanSettings() throws Exception, Throwable {
        // Only allow 1 page in BFCache at a time.
        mAwContents.getSettings().setBackForwardCacheMaxPagesInCache(1);
        mAwContents.getSettings().setBackForwardCacheTimeoutInSeconds(600);
        // Navigate three times.
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mForwardUrl);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mThirdUrl);
        // The middle page got restored.
        navigateBackToUrl(mForwardUrl);
        Assert.assertEquals("\"null\"", getNotRestoredReasons());
        Assert.assertTrue(isPageShowPersisted());
        // The first page got evicted when the middle page got into BFCache.
        navigateBackToUrl(mInitialUrl);
        Assert.assertNotEquals("\"null\"", getNotRestoredReasons());
        Assert.assertFalse(isPageShowPersisted());
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testBFCacheWithTimeout() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);
        mAwContents.getSettings().setBackForwardCacheTimeoutInSeconds(1);

        // Navigate to the initial page.
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);

        // Navigate forward to put the initial page in BFCache.
        navigateForward();

        // Wait for the cache entry to expire.
        Thread.sleep(1100);

        // Navigate back. The page should be evicted due to timeout and not restored from BFCache.
        navigateBack();
        Assert.assertNotEquals("\"null\"", getNotRestoredReasons());
        Assert.assertFalse(isPageShowPersisted());

        // Verify that BFCache still works for subsequent navigations.
        navigateForwardAndBack();
        Assert.assertTrue(isPageShowPersisted());
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testBFCacheWithKeepForwardEntriesDefaultValue() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);
        Assert.assertTrue(
                mAwContents.getSettings().getBackForwardCacheSettingsKeepForwardEntries());
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testBFCacheWithKeepForwardEntriesEnabled() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);

        mAwContents.getSettings().setBackForwardCacheMaxPagesInCache(3);
        mAwContents.getSettings().setBackForwardCacheTimeoutInSeconds(600);
        mAwContents.getSettings().setBackForwardCacheKeepForwardEntries(true);

        // Navigate to the initial page.
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);

        // Navigate forward and back. The page should be restored from BFCache.
        navigateForwardAndBack();
        Assert.assertEquals("\"null\"", getNotRestoredReasons());
        Assert.assertTrue(isPageShowPersisted());

        // Navigate forward again to mForwardUrl. The page should be restored from BFCache.
        navigateForwardToUrl(mForwardUrl);
        Assert.assertEquals("\"null\"", getNotRestoredReasons());
        Assert.assertTrue(isPageShowPersisted());
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testBFCacheWithKeepForwardEntriesDisabled() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);

        mAwContents.getSettings().setBackForwardCacheMaxPagesInCache(3);
        mAwContents.getSettings().setBackForwardCacheTimeoutInSeconds(600);
        mAwContents.getSettings().setBackForwardCacheKeepForwardEntries(false);

        // Navigate to the initial page.
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);

        // Navigate forward and back. The page should be restored from BFCache.
        navigateForwardAndBack();
        Assert.assertEquals("\"null\"", getNotRestoredReasons());
        Assert.assertTrue(isPageShowPersisted());

        // Navigate forward again to mForwardUrl. The page should NOT be restored from BFCache.
        navigateForwardToUrl(mForwardUrl);
        Assert.assertNotEquals("\"null\"", getNotRestoredReasons());
        Assert.assertFalse(isPageShowPersisted());
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add({"disable-features=WebViewBackForwardCache"})
    public void testBackNavigationFollowsSettings() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        navigateForwardAndBack();
        Assert.assertEquals("\"null\"", getNotRestoredReasons());
        Assert.assertTrue(isPageShowPersisted());
        mAwContents.getSettings().setBackForwardCacheEnabled(false);
        navigateForwardAndBack();
        String notRestoredReasons = getNotRestoredReasons();
        Assert.assertEquals("masked", extractSimpleReasonString(notRestoredReasons));
        Assert.assertFalse(isPageShowPersisted());
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testPageEvictedWhenModifyingJSInterface() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);

        // Test adding javascript interface
        navigateForward();
        HistogramWatcher histogramWatcher =
                getNotRestoredReasonsHistogramWatcher(/* kWebViewJavaScriptObjectChanged */ 65);
        Object testInjectedObject =
                new Object() {
                    @JavascriptInterface
                    public void mock() {}
                };
        AwActivityTestRule.addJavascriptInterfaceOnUiThread(
                mAwContents, testInjectedObject, "testInjectedObject");
        navigateBack();
        String notRestoredReasons = getNotRestoredReasons();
        Assert.assertEquals("masked", extractSimpleReasonString(notRestoredReasons));
        Assert.assertFalse(isPageShowPersisted());
        histogramWatcher.assertExpected();

        // Test removing javascript interface
        histogramWatcher =
                getNotRestoredReasonsHistogramWatcher(/* kWebViewJavaScriptObjectChanged */ 65);
        navigateForward();
        ThreadUtils.runOnUiThreadBlocking(
                () -> mAwContents.removeJavascriptInterface("testInjectedObject"));
        navigateBack();
        notRestoredReasons = getNotRestoredReasons();
        Assert.assertEquals("masked", extractSimpleReasonString(notRestoredReasons));
        Assert.assertFalse(isPageShowPersisted());
        histogramWatcher.assertExpected();

        // Test BFCache can still work for future navigations
        navigateForwardAndBack();
        Assert.assertTrue(isPageShowPersisted());
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testPageEvictedWhenAddingWebMessageListener() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        HistogramWatcher histogramWatcher =
                getNotRestoredReasonsHistogramWatcher(/* kWebViewMessageListenerInjected */ 66);
        navigateForward();
        TestWebMessageListener listener = new TestWebMessageListener();
        TestWebMessageListener.addWebMessageListenerOnUiThread(
                mAwContents, "awMessagePort", new String[] {"*"}, listener);
        navigateBack();
        String notRestoredReasons = getNotRestoredReasons();
        Assert.assertTrue(notRestoredReasons.indexOf("reasons") >= 0);
        Assert.assertFalse(isPageShowPersisted());
        histogramWatcher.assertExpected();

        // Test BFCache can still work for future navigations
        navigateForwardAndBack();
        Assert.assertTrue(isPageShowPersisted());
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testPageEvictedWhenRemovingWebMessageListener() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);
        TestWebMessageListener listener = new TestWebMessageListener();
        TestWebMessageListener.addWebMessageListenerOnUiThread(
                mAwContents, "awMessagePort", new String[] {"*"}, listener);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        HistogramWatcher histogramWatcher =
                getNotRestoredReasonsHistogramWatcher(/* kWebViewMessageListenerInjected */ 66);
        navigateForward();
        TestWebMessageListener.removeWebMessageListenerOnUiThread(mAwContents, "awMessagePort");
        navigateBack();
        String notRestoredReasons = getNotRestoredReasons();
        Assert.assertTrue(notRestoredReasons.indexOf("reasons") >= 0);
        Assert.assertFalse(isPageShowPersisted());
        histogramWatcher.assertExpected();

        // Test BFCache can still work for future navigations
        navigateForwardAndBack();
        Assert.assertTrue(isPageShowPersisted());
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testRemoveWebMessageListenerWithBFCache_NoCrash() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);
        TestWebMessageListener listener = new TestWebMessageListener();
        TestWebMessageListener.addWebMessageListenerOnUiThread(
                mAwContents, "awMessagePort", new String[] {"*"}, listener);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        navigateForward();
        TestWebMessageListener.removeWebMessageListenerOnUiThread(mAwContents, "awMessagePort");
        navigateBack();

        // Posting a message after navigating back should not crash the browser.
        mActivityTestRule.executeJavaScriptAndWaitForResult(
                mAwContents,
                mContentsClient,
                "if (window.awMessagePort) { window.awMessagePort.postMessage('hello'); }");
    }

    // TODO(crbug.com/335767367): Consider calling onPageFinished for BFCache restores.
    // For now `onPageFinished` callback will not be called. The clients
    // shall listen for the web messages for BFCache related events.
    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testPageFinishEventNotCalled() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        navigateForward();
        final OnPageFinishedHelper finishHelper = mContentsClient.getOnPageFinishedHelper();
        int originalCallCount = finishHelper.getCallCount();
        navigateBack();
        Assert.assertEquals("\"null\"", getNotRestoredReasons());
        Assert.assertTrue(isPageShowPersisted());
        Assert.assertEquals(finishHelper.getCallCount(), originalCallCount);
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testShouldInterceptRequestNotCalled() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        navigateForward();
        final TestAwContentsClient.ShouldInterceptRequestHelper helper =
                mContentsClient.getShouldInterceptRequestHelper();
        int originalCallCount = helper.getCallCount();
        navigateBack();
        Assert.assertEquals("\"null\"", getNotRestoredReasons());
        Assert.assertTrue(isPageShowPersisted());
        Assert.assertEquals(helper.getCallCount(), originalCallCount);
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testShouldOverrideUrlLoadingNotCalled() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        navigateForward();
        final TestAwContentsClient.ShouldOverrideUrlLoadingHelper helper =
                mContentsClient.getShouldOverrideUrlLoadingHelper();
        int originalCallCount = helper.getCallCount();
        navigateBack();
        Assert.assertEquals("\"null\"", getNotRestoredReasons());
        Assert.assertTrue(isPageShowPersisted());
        Assert.assertEquals(helper.getCallCount(), originalCallCount);
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testOnLoadResourceNotCalled() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        navigateForward();
        final TestAwContentsClient.OnLoadResourceHelper helper =
                mContentsClient.getOnLoadResourceHelper();
        int originalCallCount = helper.getCallCount();
        navigateBack();
        Assert.assertEquals("\"null\"", getNotRestoredReasons());
        Assert.assertTrue(isPageShowPersisted());
        Assert.assertEquals(helper.getCallCount(), originalCallCount);
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testPageRestoredWhenHardwareAccelerationToggled() throws Throwable {
        AwSettings settings = mAwContents.getSettings();
        settings.setBackForwardCacheEnabled(true);
        settings.setClearBfCacheOnHardwareAcceleration(false);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        navigateForward();
        settings.setEnableSupportedHardwareAcceleratedFeatures(false);
        settings.setEnableSupportedHardwareAcceleratedFeatures(true);
        navigateBack();
        Assert.assertEquals("\"null\"", getNotRestoredReasons());
        Assert.assertTrue(isPageShowPersisted());
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testPageRestoredAfterDetachAndReattach() throws Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        navigateForward();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ViewGroup parent = (ViewGroup) mTestContainerView.getParent();
                    parent.removeView(mTestContainerView);
                    parent.addView(mTestContainerView);
                });
        navigateBack();
        Assert.assertEquals("\"null\"", getNotRestoredReasons());
        Assert.assertTrue(isPageShowPersisted());
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testPageRestoredWhenForceFullscreenUnsupportedToggled() throws Throwable {
        AwSettings settings = mAwContents.getSettings();
        settings.setBackForwardCacheEnabled(true);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        navigateForward();
        settings.setForceFullscreenUnsupported(true);
        settings.setForceFullscreenUnsupported(false);
        navigateBack();
        Assert.assertEquals("\"null\"", getNotRestoredReasons());
        Assert.assertTrue(isPageShowPersisted());
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testManualFlushCache() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        HistogramWatcher histogramWatcher =
                getNotRestoredReasonsHistogramWatcher(/* kCacheFlushed */ 21);
        navigateForward();
        ThreadUtils.runOnUiThreadBlocking(() -> mAwContents.flushBackForwardCache());
        navigateBack();
        String notRestoredReasons = getNotRestoredReasons();
        Assert.assertTrue(notRestoredReasons.indexOf("reasons") >= 0);
        Assert.assertFalse(isPageShowPersisted());
        histogramWatcher.assertExpected();

        // Test BFCache can still work for future navigations
        navigateForwardAndBack();
        Assert.assertTrue(isPageShowPersisted());
    }

    private void verifyPageEvictedWithSettingsChange(Runnable r) throws Exception, Throwable {
        HistogramWatcher histogramWatcher =
                getNotRestoredReasonsHistogramWatcher(/* kWebViewSettingsChanged */ 64);
        navigateForward();
        r.run();
        // wait for the page finished callback to avoid interfering with the next forward
        // navigation.
        final OnPageFinishedHelper finishHelper = mContentsClient.getOnPageFinishedHelper();
        int callCount = finishHelper.getCallCount();
        navigateBack();
        finishHelper.waitForCallback(callCount, 1, SCALED_WAIT_TIMEOUT_MS, TimeUnit.MILLISECONDS);
        Assert.assertFalse(isPageShowPersisted());
        histogramWatcher.assertExpected();
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testPageEvictedWhenSettingsChanged() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);
        // Set some options before the test to ensure changes are triggered.
        AwSettings settings = mAwContents.getSettings();
        settings.setSafeBrowsingEnabled(false);
        settings.setAllowContentAccess(false);
        settings.setCssHexAlphaColorEnabled(false);
        settings.setScrollTopLeftInteropEnabled(false);
        settings.setMixedContentMode(WebSettings.MIXED_CONTENT_ALWAYS_ALLOW);
        settings.setForceDarkMode(AwSettings.FORCE_DARK_OFF);
        settings.setForceDarkBehavior(AwSettings.FORCE_DARK_ONLY);
        settings.setShouldFocusFirstNode(true);
        settings.setSpatialNavigationEnabled(false);
        settings.setFullscreenSupported(false);
        settings.setGeolocationEnabled(false);
        settings.setBlockSpecialFileUrls(false);
        settings.setDisabledActionModeMenuItems(WebSettings.MENU_ITEM_NONE);

        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        verifyPageEvictedWithSettingsChange(
                () -> {
                    settings.setBlockNetworkLoads(true);
                    settings.setBlockNetworkLoads(false);
                });
        // Test not restored reasons only for the first navigation
        String notRestoredReasons = getNotRestoredReasons();
        Assert.assertTrue(notRestoredReasons.indexOf("reasons") >= 0);
        verifyPageEvictedWithSettingsChange(() -> settings.setAcceptThirdPartyCookies(false));
        verifyPageEvictedWithSettingsChange(() -> settings.setSafeBrowsingEnabled(true));
        verifyPageEvictedWithSettingsChange(() -> settings.setAllowFileAccess(true));
        verifyPageEvictedWithSettingsChange(() -> settings.setAllowContentAccess(true));
        verifyPageEvictedWithSettingsChange(
                () -> settings.setCacheMode(WebSettings.LOAD_CACHE_ELSE_NETWORK));
        verifyPageEvictedWithSettingsChange(() -> settings.setShouldFocusFirstNode(false));
        verifyPageEvictedWithSettingsChange(() -> settings.setInitialPageScale(50));
        verifyPageEvictedWithSettingsChange(() -> settings.setSpatialNavigationEnabled(true));
        verifyPageEvictedWithSettingsChange(() -> settings.setFullscreenSupported(true));
        verifyPageEvictedWithSettingsChange(() -> settings.setGeolocationEnabled(true));
        verifyPageEvictedWithSettingsChange(() -> settings.setUserAgentString("testUserAgent"));
        verifyPageEvictedWithSettingsChange(
                () -> {
                    settings.setUserAgentMetadataFromMap(
                            Map.of(AwUserAgentMetadata.MetadataKeys.PLATFORM, "fake_platform"));
                });
        verifyPageEvictedWithSettingsChange(
                () -> settings.setLoadWithOverviewMode(!settings.getLoadWithOverviewMode()));
        verifyPageEvictedWithSettingsChange(
                () -> settings.setTextZoom(settings.getTextZoom() + 100));
        verifyPageEvictedWithSettingsChange(() -> settings.setFixedFontFamily("cursive"));
        verifyPageEvictedWithSettingsChange(() -> settings.setSansSerifFontFamily("cursive"));
        verifyPageEvictedWithSettingsChange(() -> settings.setSerifFontFamily("cursive"));
        verifyPageEvictedWithSettingsChange(() -> settings.setCursiveFontFamily("serif"));
        verifyPageEvictedWithSettingsChange(() -> settings.setFantasyFontFamily("cursive"));
        verifyPageEvictedWithSettingsChange(
                () -> settings.setMinimumFontSize(settings.getMinimumFontSize() + 1));
        verifyPageEvictedWithSettingsChange(
                () -> {
                    settings.setMinimumLogicalFontSize(settings.getMinimumLogicalFontSize() + 1);
                });
        verifyPageEvictedWithSettingsChange(
                () -> {
                    settings.setDefaultFontSize(settings.getDefaultFontSize() + 1);
                });
        verifyPageEvictedWithSettingsChange(
                () -> {
                    settings.setDefaultFixedFontSize(settings.getDefaultFixedFontSize() + 1);
                });
        // Make sure javascript is enabled when navigating back so that we can
        // receive the web message.
        settings.setJavaScriptEnabled(false);
        verifyPageEvictedWithSettingsChange(() -> settings.setJavaScriptEnabled(true));
        verifyPageEvictedWithSettingsChange(
                () -> {
                    settings.setAllowUniversalAccessFromFileUrls(
                            !settings.getAllowUniversalAccessFromFileUrls());
                });
        verifyPageEvictedWithSettingsChange(
                () -> {
                    settings.setAllowFileAccessFromFileUrls(
                            !settings.getAllowFileAccessFromFileUrls());
                });
        verifyPageEvictedWithSettingsChange(
                () -> {
                    settings.setLoadsImagesAutomatically(!settings.getLoadsImagesAutomatically());
                });
        verifyPageEvictedWithSettingsChange(
                () -> settings.setImagesEnabled(!settings.getImagesEnabled()));
        verifyPageEvictedWithSettingsChange(
                () -> {
                    settings.setJavaScriptCanOpenWindowsAutomatically(
                            !settings.getJavaScriptCanOpenWindowsAutomatically());
                });
        verifyPageEvictedWithSettingsChange(
                () -> settings.setLayoutAlgorithm(AwSettings.LAYOUT_ALGORITHM_SINGLE_COLUMN));
        verifyPageEvictedWithSettingsChange(
                () -> settings.setSupportMultipleWindows(!settings.supportMultipleWindows()));
        verifyPageEvictedWithSettingsChange(() -> settings.setBlockSpecialFileUrls(true));
        verifyPageEvictedWithSettingsChange(() -> settings.setCssHexAlphaColorEnabled(true));
        verifyPageEvictedWithSettingsChange(() -> settings.setScrollTopLeftInteropEnabled(true));
        verifyPageEvictedWithSettingsChange(
                () -> settings.setUseWideViewPort(!settings.getUseWideViewPort()));
        verifyPageEvictedWithSettingsChange(
                () -> {
                    settings.setZeroLayoutHeightDisablesViewportQuirk(
                            !settings.getZeroLayoutHeightDisablesViewportQuirk());
                });
        verifyPageEvictedWithSettingsChange(
                () -> settings.setForceZeroLayoutHeight(!settings.getForceZeroLayoutHeight()));
        verifyPageEvictedWithSettingsChange(
                () -> settings.setDomStorageEnabled(!settings.getDomStorageEnabled()));
        verifyPageEvictedWithSettingsChange(() -> settings.setDefaultTextEncodingName("Latin-1"));
        verifyPageEvictedWithSettingsChange(
                () -> {
                    settings.setMediaPlaybackRequiresUserGesture(
                            !settings.getMediaPlaybackRequiresUserGesture());
                });
        verifyPageEvictedWithSettingsChange(() -> settings.setSupportZoom(!settings.supportZoom()));
        verifyPageEvictedWithSettingsChange(
                () -> settings.setBuiltInZoomControls(!settings.getBuiltInZoomControls()));
        verifyPageEvictedWithSettingsChange(
                () -> settings.setDisplayZoomControls(!settings.getDisplayZoomControls()));
        verifyPageEvictedWithSettingsChange(
                () -> settings.setMixedContentMode(WebSettings.MIXED_CONTENT_COMPATIBILITY_MODE));
        verifyPageEvictedWithSettingsChange(
                () -> settings.setForceDarkMode(AwSettings.FORCE_DARK_AUTO));
        verifyPageEvictedWithSettingsChange(
                () -> {
                    settings.setAlgorithmicDarkeningAllowed(
                            !settings.isAlgorithmicDarkeningAllowed());
                });
        verifyPageEvictedWithSettingsChange(
                () -> settings.setForceDarkBehavior(AwSettings.MEDIA_QUERY_ONLY));
        verifyPageEvictedWithSettingsChange(
                () -> settings.setOffscreenPreRaster(!settings.getOffscreenPreRaster()));
        verifyPageEvictedWithSettingsChange(
                () -> settings.setDisabledActionModeMenuItems(WebSettings.MENU_ITEM_SHARE));
        verifyPageEvictedWithSettingsChange(() -> settings.updateAcceptLanguages());
        verifyPageEvictedWithSettingsChange(
                () -> settings.setWillSuppressErrorPage(!settings.getWillSuppressErrorPage()));
        verifyPageEvictedWithSettingsChange(
                () -> settings.setDefaultVideoPosterUrl("http://test_url"));
        // Test BFCache can still work for future navigations
        navigateForwardAndBack();
        Assert.assertTrue(isPageShowPersisted());
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testDoUpdateVisitedHistory() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        navigateForward();
        final TestAwContentsClient.DoUpdateVisitedHistoryHelper helper =
                mContentsClient.getDoUpdateVisitedHistoryHelper();
        int originalCallCount = helper.getCallCount();
        navigateBack();
        Assert.assertEquals("\"null\"", getNotRestoredReasons());
        Assert.assertTrue(isPageShowPersisted());
        helper.waitForCallback(originalCallCount, 1, SCALED_WAIT_TIMEOUT_MS, TimeUnit.MILLISECONDS);
        Assert.assertEquals(helper.getUrl(), mInitialUrl);
        Assert.assertEquals(false, helper.getIsReload());
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testOnPageCommitVisible() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);
        final OnPageCommitVisibleHelper helper = mContentsClient.getOnPageCommitVisibleHelper();
        int originalCallCount = helper.getCallCount();
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        helper.waitForCallback(originalCallCount, 1, SCALED_WAIT_TIMEOUT_MS, TimeUnit.MILLISECONDS);
        Assert.assertEquals(helper.getUrl(), mInitialUrl);

        originalCallCount = helper.getCallCount();
        navigateForward();
        helper.waitForCallback(originalCallCount, 1, SCALED_WAIT_TIMEOUT_MS, TimeUnit.MILLISECONDS);
        Assert.assertEquals(helper.getUrl(), mForwardUrl);

        originalCallCount = helper.getCallCount();
        navigateBack();
        Assert.assertEquals("\"null\"", getNotRestoredReasons());
        Assert.assertTrue(isPageShowPersisted());
        helper.waitForCallback(originalCallCount, 1, SCALED_WAIT_TIMEOUT_MS, TimeUnit.MILLISECONDS);
        Assert.assertEquals(helper.getUrl(), mInitialUrl);
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testPageEvictedWhenSafeBrowsingAllowlistSet() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        HistogramWatcher histogramWatcher =
                getNotRestoredReasonsHistogramWatcher(
                        /* kWebViewSafeBrowsingAllowlistChanged */ 67);
        navigateForward();
        ArrayList<String> allowlist = new ArrayList<>();
        allowlist.add("google.com");
        SettableFuture<Boolean> allowlistSetFuture = SettableFuture.create();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        AwContentsStatics.setSafeBrowsingAllowlist(
                                allowlist,
                                result -> {
                                    allowlistSetFuture.set(true);
                                }));
        Assert.assertTrue(allowlistSetFuture.get(SCALED_WAIT_TIMEOUT_MS, TimeUnit.MILLISECONDS));
        navigateBack();
        String notRestoredReasons = getNotRestoredReasons();
        Assert.assertEquals("masked", extractSimpleReasonString(notRestoredReasons));
        Assert.assertFalse(isPageShowPersisted());
        histogramWatcher.assertExpected();

        // Test BFCache can still work for future navigations
        navigateForwardAndBack();
        Assert.assertTrue(isPageShowPersisted());
    }

    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testPageEvictedWhenAddingDocumentStartJavascript() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        HistogramWatcher histogramWatcher =
                getNotRestoredReasonsHistogramWatcher(
                        /* kWebViewDocumentStartJavascriptChanged */ 68);
        navigateForward();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mAwContents.addDocumentStartJavaScript(
                                "console.log(\"hello world\");", new String[] {"*"}));
        navigateBack();
        String notRestoredReasons = getNotRestoredReasons();
        Assert.assertEquals("masked", extractSimpleReasonString(notRestoredReasons));
        Assert.assertFalse(isPageShowPersisted());
        histogramWatcher.assertExpected();

        // Test BFCache can still work for future navigations
        navigateForwardAndBack();
        Assert.assertTrue(isPageShowPersisted());
    }

    /**
     * Regression test for https://crbug.com/390075233. Tests that the scroll position is preserved
     * when the page is restored from back-forward cache.
     */
    @Test
    @LargeTest
    @Feature({"AndroidWebView"})
    public void testBfcacheScrollPreservation() throws Exception, Throwable {
        mAwContents.getSettings().setBackForwardCacheEnabled(true);

        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), mInitialUrl);
        mActivityTestRule.executeJavaScriptAndWaitForResult(
                mAwContents, mContentsClient, "document.body.style.height = '2000px';");

        // Scroll to a position in the middle of the page.
        final double targetScrollY = 500.0;
        mActivityTestRule.executeJavaScriptAndWaitForResult(
                mAwContents, mContentsClient, "window.scrollTo(0, " + targetScrollY + ");");

        // Verify that the scroll position is set to the target scroll position.
        double initialScroll =
                Double.parseDouble(
                        mActivityTestRule.executeJavaScriptAndWaitForResult(
                                mAwContents, mContentsClient, "window.scrollY"));
        // Use a delta of 1.0 to handle subpixel precision in scroll offsets.
        Assert.assertEquals(targetScrollY, initialScroll, 1.0);

        // Navigate forward and back to restore the page from back-forward cache.
        navigateForwardAndBack();

        // Verify that the page is restored from back-forward cache.
        Assert.assertEquals("\"null\"", getNotRestoredReasons());
        Assert.assertTrue(isPageShowPersisted());

        // Verify that the scroll position is preserved.
        double restoredScroll =
                Double.parseDouble(
                        mActivityTestRule.executeJavaScriptAndWaitForResult(
                                mAwContents, mContentsClient, "window.scrollY"));
        // Use a delta of 1.0 to handle subpixel precision in scroll offsets.
        Assert.assertEquals(
                "Scroll position should be preserved", targetScrollY, restoredScroll, 1.0);

        // Verify that the scroll position is preserved even after a frame.
        mActivityTestRule.executeJavaScriptAndWaitForResult(
                mAwContents,
                mContentsClient,
                "window.afterFrameScroll = -1;"
                        + "requestAnimationFrame(() => {"
                        + "  window.afterFrameScroll = window.scrollY;"
                        + "});");
        org.chromium.base.test.util.CriteriaHelper.pollInstrumentationThread(
                () -> {
                    String val =
                            mActivityTestRule.executeJavaScriptAndWaitForResult(
                                    mAwContents, mContentsClient, "window.afterFrameScroll");
                    return !val.equals("-1");
                });
        double restoredScrollAfterFrame =
                Double.parseDouble(
                        mActivityTestRule.executeJavaScriptAndWaitForResult(
                                mAwContents, mContentsClient, "window.afterFrameScroll"));
        // Use a delta of 1.0 to handle subpixel precision in scroll offsets.
        Assert.assertEquals(targetScrollY, restoredScrollAfterFrame, 1.0);
    }
}
