// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.test;

import android.annotation.SuppressLint;
import android.content.Context;
import android.graphics.Bitmap;
import android.util.Pair;

import androidx.test.InstrumentationRegistry;
import androidx.test.filters.SmallTest;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.Parameterized;
import org.junit.runners.Parameterized.UseParametersRunnerFactory;

import org.chromium.android_webview.AwContents;
import org.chromium.android_webview.AwCookieManager;
import org.chromium.android_webview.AwSettings;
import org.chromium.android_webview.AwWebResourceRequest;
import org.chromium.android_webview.common.AwFeatures;
import org.chromium.android_webview.test.util.CommonResources;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.components.embedder_support.util.WebResourceResponseInfo;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.util.HistoryUtils;
import org.chromium.content_public.browser.test.util.TestCallbackHelperContainer;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.content_public.common.ContentUrlConstants;
import org.chromium.net.test.util.TestWebServer;
import org.chromium.net.test.util.WebServer;

import java.io.ByteArrayInputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.nio.charset.Charset;
import java.nio.charset.StandardCharsets;
import java.util.List;
import java.util.concurrent.CountDownLatch;

/**
 * Tests for the {@link android.webkit.WebView#loadDataWithBaseURL(String, String, String, String,
 * String)} method.
 */
@RunWith(Parameterized.class)
@UseParametersRunnerFactory(AwJUnit4ClassRunnerWithParameters.Factory.class)
public class LoadDataWithBaseUrlTest extends AwParameterizedTest {
    @Rule public AwActivityTestRule mActivityTestRule;

    private TestAwContentsClient mContentsClient;
    private AwContents mAwContents;
    private AwCookieManager mCookieManager;
    private WebContents mWebContents;

    public LoadDataWithBaseUrlTest(AwSettingsMutation param) {
        this.mActivityTestRule = new AwActivityTestRule(param.getMutation());
    }

    @Before
    public void setUp() {
        mContentsClient = new TestAwContentsClient();
        mCookieManager = new AwCookieManager();
        final AwTestContainerView testContainerView =
                mActivityTestRule.createAwTestContainerViewOnMainSync(mContentsClient);
        mAwContents = testContainerView.getAwContents();
        mWebContents = mAwContents.getWebContents();
        mCookieManager.setAcceptCookie(true);
    }

    protected void loadDataWithBaseUrlSync(
            final String data,
            final String mimeType,
            final boolean isBase64Encoded,
            final String baseUrl,
            final String historyUrl)
            throws Throwable {
        mActivityTestRule.loadDataWithBaseUrlSync(
                mAwContents,
                mContentsClient.getOnPageFinishedHelper(),
                data,
                mimeType,
                isBase64Encoded,
                baseUrl,
                historyUrl);
    }

    private static final String SCRIPT_FILE = "/script.js";
    private static final String SCRIPT_LOADED = "Loaded";
    private static final String SCRIPT_NOT_LOADED = "Not loaded";
    private static final String SCRIPT_JS = "script_was_loaded = true;";
    private static final String ASSET_URL = "file:///android_asset/asset_file.html";
    // URL committed by the browser process when a navigation is blocked.
    private static final String ABOUT_BLANK_BLOCKED_URL = "about:blank#blocked";

    private String getScriptFileTestPageHtml(final String scriptUrl) {
        return "<html>"
                + "  <head>"
                + "    <title>"
                + SCRIPT_NOT_LOADED
                + "</title>"
                + "    <script src='"
                + scriptUrl
                + "'></script>"
                + "  </head>"
                + "  <body onload=\"if(script_was_loaded) document.title='"
                + SCRIPT_LOADED
                + "'\">"
                + "  </body>"
                + "</html>";
    }

    private String getCrossOriginAccessTestPageHtml(final String iframeUrl) {
        return "<html>"
                + "  <head>"
                + "    <script>"
                + "      function onload() {"
                + "        try {"
                + "          document.title = "
                + "            document.getElementById('frame').contentWindow.location.href;"
                + "        } catch (e) {"
                + "          document.title = 'Exception';"
                + "        }"
                + "      }"
                + "    </script>"
                + "  </head>"
                + "  <body onload='onload()'>"
                + "    <iframe id='frame' src='"
                + iframeUrl
                + "'></iframe>"
                + "  </body>"
                + "</html>";
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testImageLoad() throws Throwable {
        TestWebServer webServer = TestWebServer.start();
        try {
            webServer.setResponseBase64(
                    "/" + CommonResources.FAVICON_FILENAME,
                    CommonResources.FAVICON_DATA_BASE64,
                    CommonResources.getImagePngHeaders(true));

            AwSettings contentSettings = mActivityTestRule.getAwSettingsOnUiThread(mAwContents);
            contentSettings.setImagesEnabled(true);
            contentSettings.setJavaScriptEnabled(true);

            loadDataWithBaseUrlSync(
                    CommonResources.getOnImageLoadedHtml(CommonResources.FAVICON_FILENAME),
                    "text/html",
                    false,
                    webServer.getBaseUrl(),
                    null);

            Assert.assertEquals("5", mActivityTestRule.getTitleOnUiThread(mAwContents));
        } finally {
            webServer.shutdown();
        }
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testScriptLoad() throws Throwable {
        TestWebServer webServer = TestWebServer.start();
        try {
            final String scriptUrl =
                    webServer.setResponse(
                            SCRIPT_FILE, SCRIPT_JS, CommonResources.getTextJavascriptHeaders(true));
            final String pageHtml = getScriptFileTestPageHtml(scriptUrl);

            mActivityTestRule.getAwSettingsOnUiThread(mAwContents).setJavaScriptEnabled(true);
            loadDataWithBaseUrlSync(pageHtml, "text/html", false, webServer.getBaseUrl(), null);
            Assert.assertEquals(SCRIPT_LOADED, mActivityTestRule.getTitleOnUiThread(mAwContents));
        } finally {
            webServer.shutdown();
        }
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testSameOrigin() throws Throwable {
        TestWebServer webServer = TestWebServer.start();
        try {
            final String frameUrl =
                    webServer.setResponse(
                            "/" + CommonResources.ABOUT_FILENAME,
                            CommonResources.ABOUT_HTML,
                            CommonResources.getTextHtmlHeaders(true));
            final String html = getCrossOriginAccessTestPageHtml(frameUrl);

            mActivityTestRule.getAwSettingsOnUiThread(mAwContents).setJavaScriptEnabled(true);
            loadDataWithBaseUrlSync(html, "text/html", false, webServer.getBaseUrl(), null);
            Assert.assertEquals(frameUrl, mActivityTestRule.getTitleOnUiThread(mAwContents));
        } finally {
            webServer.shutdown();
        }
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testCrossOrigin() throws Throwable {
        TestWebServer webServer = TestWebServer.start();
        try {
            final String frameUrl =
                    webServer.setResponse(
                            "/" + CommonResources.ABOUT_FILENAME,
                            CommonResources.ABOUT_HTML,
                            CommonResources.getTextHtmlHeaders(true));
            final String html = getCrossOriginAccessTestPageHtml(frameUrl);
            final String baseUrl = webServer.getBaseUrl().replaceFirst("localhost", "127.0.0.1");

            mActivityTestRule.getAwSettingsOnUiThread(mAwContents).setJavaScriptEnabled(true);
            loadDataWithBaseUrlSync(html, "text/html", false, baseUrl, null);

            Assert.assertEquals("Exception", mActivityTestRule.getTitleOnUiThread(mAwContents));
        } finally {
            webServer.shutdown();
        }
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testNullBaseUrl() throws Throwable {
        mActivityTestRule.getAwSettingsOnUiThread(mAwContents).setJavaScriptEnabled(true);
        final String pageHtml =
                "<html><body onload='document.title=document.location.href'>" + "</body></html>";
        loadDataWithBaseUrlSync(pageHtml, "text/html", false, null, null);
        Assert.assertEquals(
                ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL,
                mActivityTestRule.getTitleOnUiThread(mAwContents));
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testSetCookieInIframe() throws Throwable {
        // Regression test for http://crrev/c/822572 (the first half of crbug.com/793648).
        TestWebServer webServer = TestWebServer.start();
        try {
            List<Pair<String, String>> responseHeaders = CommonResources.getTextHtmlHeaders(true);
            final String cookie = "key=value";
            responseHeaders.add(Pair.create("Set-Cookie", cookie));
            final String frameUrl =
                    webServer.setResponse(
                            "/" + CommonResources.ABOUT_FILENAME,
                            CommonResources.ABOUT_HTML,
                            responseHeaders);
            final String html = getCrossOriginAccessTestPageHtml(frameUrl);
            final String baseUrl = frameUrl;

            loadDataWithBaseUrlSync(html, "text/html", false, baseUrl, null);
            Assert.assertEquals(cookie, mCookieManager.getCookie(frameUrl));
        } finally {
            webServer.shutdown();
        }
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testThirdPartyCookieInIframe() throws Throwable {
        // Regression test for http://crrev/c/827018 (the second half of crbug.com/793648).
        mActivityTestRule.getAwSettingsOnUiThread(mAwContents).setAcceptThirdPartyCookies(true);
        TestWebServer webServer = TestWebServer.start();
        try {
            List<Pair<String, String>> responseHeaders = CommonResources.getTextHtmlHeaders(true);
            final String cookie = "key=value";
            final String expectedCookieHeader = "Cookie: " + cookie;
            final String frameUrl =
                    webServer.setResponse(
                            "/" + CommonResources.ABOUT_FILENAME,
                            CommonResources.ABOUT_HTML,
                            responseHeaders);
            mCookieManager.setCookie(frameUrl, cookie);
            final String html = getCrossOriginAccessTestPageHtml(frameUrl);
            final String baseUrl = "http://www.google.com/"; // Treat the iframe as 3P.
            loadDataWithBaseUrlSync(html, "text/html", false, baseUrl, null);
            WebServer.HTTPRequest request =
                    webServer.getLastRequest("/" + CommonResources.ABOUT_FILENAME);
            Assert.assertEquals("Should send 3P cookies", cookie, request.headerValue("Cookie"));
        } finally {
            webServer.shutdown();
        }
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testInvalidBaseUrl() throws Throwable {
        final String invalidBaseUrl = "http://";
        mActivityTestRule.getAwSettingsOnUiThread(mAwContents).setJavaScriptEnabled(true);
        loadDataWithBaseUrlSync(
                CommonResources.ABOUT_HTML, "text/html", false, invalidBaseUrl, null);
        // Verify that the load succeeds. The actual base url is undefined.
        Assert.assertEquals(
                CommonResources.ABOUT_TITLE, mActivityTestRule.getTitleOnUiThread(mAwContents));
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testloadDataWithBaseUrlCallsOnPageStarted() throws Throwable {
        final String baseUrl = "http://base.com/";
        TestCallbackHelperContainer.OnPageStartedHelper onPageStartedHelper =
                mContentsClient.getOnPageStartedHelper();
        TestCallbackHelperContainer.OnPageFinishedHelper onPageFinishedHelper =
                mContentsClient.getOnPageFinishedHelper();
        final int pageStartedCount = onPageStartedHelper.getCallCount();
        final int pageFinishedCount = onPageFinishedHelper.getCallCount();
        mActivityTestRule.loadDataWithBaseUrlAsync(
                mAwContents,
                CommonResources.ABOUT_HTML,
                "text/html",
                false,
                baseUrl,
                ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);
        onPageStartedHelper.waitForCallback(pageStartedCount);
        Assert.assertEquals(baseUrl, onPageStartedHelper.getUrl());

        onPageFinishedHelper.waitForCallback(pageFinishedCount);
        Assert.assertEquals(
                "onPageStarted should only be called once",
                pageStartedCount + 1,
                onPageStartedHelper.getCallCount());
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testHistoryUrl() throws Throwable {
        final String pageHtml = "<html><body>Hello, world!</body></html>";
        final String baseUrl = "http://example.com";
        // TODO(mnaganov): Use the same string as Android CTS suite uses
        // once GURL issue is resolved (http://code.google.com/p/google-url/issues/detail?id=29)
        final String historyUrl = "http://history.com/";
        loadDataWithBaseUrlSync(pageHtml, "text/html", false, baseUrl, historyUrl);
        Assert.assertEquals(
                historyUrl,
                HistoryUtils.getUrlOnUiThread(
                        InstrumentationRegistry.getInstrumentation(), mWebContents));

        loadDataWithBaseUrlSync(pageHtml, "text/html", false, baseUrl, null);
        Assert.assertEquals(
                ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL,
                HistoryUtils.getUrlOnUiThread(
                        InstrumentationRegistry.getInstrumentation(), mWebContents));
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testOnPageFinishedUrlIsBaseUrl() throws Throwable {
        final String pageHtml = "<html><body>Hello, world!</body></html>";
        final String baseUrl = "http://example.com/";
        loadDataWithBaseUrlSync(pageHtml, "text/html", false, baseUrl, baseUrl);
        loadDataWithBaseUrlSync(pageHtml, "text/html", false, baseUrl, baseUrl);
        TestCallbackHelperContainer.OnPageFinishedHelper onPageFinishedHelper =
                mContentsClient.getOnPageFinishedHelper();
        Assert.assertEquals(baseUrl, onPageFinishedHelper.getUrl());
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testHistoryUrlIgnoredWithDataSchemeBaseUrl() throws Throwable {
        final String pageHtml = "<html><body>bar</body></html>";
        final String historyUrl = "http://history.com/";
        loadDataWithBaseUrlSync(pageHtml, "text/html", false, "data:foo", historyUrl);
        Assert.assertEquals(
                "data:text/html," + pageHtml,
                HistoryUtils.getUrlOnUiThread(
                        InstrumentationRegistry.getInstrumentation(), mWebContents));
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testHistoryUrlNavigation() throws Throwable {
        TestWebServer webServer = TestWebServer.start();
        try {
            final String historyUrl =
                    webServer.setResponse(
                            "/" + CommonResources.ABOUT_FILENAME,
                            CommonResources.ABOUT_HTML,
                            CommonResources.getTextHtmlHeaders(true));

            final String page1Title = "Page1";
            final String page1Html =
                    "<html><head><title>"
                            + page1Title
                            + "</title>"
                            + "<body>"
                            + page1Title
                            + "</body></html>";

            loadDataWithBaseUrlSync(page1Html, "text/html", false, null, historyUrl);
            Assert.assertEquals(page1Title, mActivityTestRule.getTitleOnUiThread(mAwContents));

            final String page2Title = "Page2";
            final String page2Html =
                    "<html><head><title>"
                            + page2Title
                            + "</title>"
                            + "<body>"
                            + page2Title
                            + "</body></html>";

            final TestCallbackHelperContainer.OnPageFinishedHelper onPageFinishedHelper =
                    mContentsClient.getOnPageFinishedHelper();
            mActivityTestRule.loadDataSync(
                    mAwContents, onPageFinishedHelper, page2Html, "text/html", false);
            Assert.assertEquals(page2Title, mActivityTestRule.getTitleOnUiThread(mAwContents));

            HistoryUtils.goBackSync(
                    InstrumentationRegistry.getInstrumentation(),
                    mWebContents,
                    onPageFinishedHelper);
            // The title of first page loaded with loadDataWithBaseUrl.
            Assert.assertEquals(page1Title, mActivityTestRule.getTitleOnUiThread(mAwContents));
        } finally {
            webServer.shutdown();
        }
    }

    private String getIframeTestPageHtml(final String iframeUrl) {
        return "<html><body><iframe src='" + iframeUrl + "'></iframe></body></html>";
    }

    private String getImageTestPageHtml(final String imageUrl) {
        return "<html><body><img src=\"" + imageUrl + "\"></body></html>";
    }

    /** Returns the URL the browser process recorded as committed in the page's only iframe. */
    private String getIframeLastCommittedUrl() {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    List<RenderFrameHost> frames =
                            mWebContents.getMainFrame().getAllRenderFrameHosts();
                    Assert.assertEquals(2, frames.size());
                    return frames.get(1).getLastCommittedURL().getSpec();
                });
    }

    /** Returns the URL the browser process recorded as committed in the top-level frame. */
    private String getTopFrameLastCommittedUrl() {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> mWebContents.getMainFrame().getLastCommittedURL().getSpec());
    }

    private void navigateTopFrameFromJsSync(final String url) throws Throwable {
        mActivityTestRule.getAwSettingsOnUiThread(mAwContents).setJavaScriptEnabled(true);
        TestCallbackHelperContainer.OnPageFinishedHelper onPageFinishedHelper =
                mContentsClient.getOnPageFinishedHelper();
        int currentCallCount = onPageFinishedHelper.getCallCount();
        mActivityTestRule.executeJavaScriptAndWaitForResult(
                mAwContents, mContentsClient, "location.href = '" + url + "';");
        onPageFinishedHelper.waitForCallback(currentCallCount);
    }

    private static final String CONTENT_URL_NAVIGATION_TARGET = "navigation_from_http";

    /** Loads an http page whose only iframe navigates to a content:// URL. */
    private void loadContentUrlIframeFromHttpPage() throws Throwable {
        // Set explicitly, because the mutations test suite turns content access off.
        mActivityTestRule.getAwSettingsOnUiThread(mAwContents).setAllowContentAccess(true);
        TestWebServer webServer = TestWebServer.start();
        try {
            final String pageUrl =
                    webServer.setResponse(
                            "/page.html",
                            getIframeTestPageHtml(
                                    TestContentProvider.createContentUrl(
                                            CONTENT_URL_NAVIGATION_TARGET)),
                            null);
            mActivityTestRule.loadUrlSync(
                    mAwContents, mContentsClient.getOnPageFinishedHelper(), pageUrl);
        } finally {
            webServer.shutdown();
        }
    }

    // The tests below check which renderers may request navigations to content:// URLs. They
    // disable web security, so that Blink doesn't block the navigation itself and the browser
    // process is the only enforcer. See crbug.com/498771668.

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add(ContentSwitches.DISABLE_WEB_SECURITY)
    @Features.EnableFeatures(AwFeatures.WEBVIEW_GRANT_CONTENT_SCHEME_ON_DEMAND)
    public void testHttpPageCannotNavigateIframeToContentUrl() throws Throwable {
        loadContentUrlIframeFromHttpPage();
        Assert.assertEquals(ABOUT_BLANK_BLOCKED_URL, getIframeLastCommittedUrl());
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add(ContentSwitches.DISABLE_WEB_SECURITY)
    @Features.EnableFeatures(AwFeatures.WEBVIEW_GRANT_CONTENT_SCHEME_ON_DEMAND)
    public void testHttpPageCannotNavigateTopFrameToContentUrl() throws Throwable {
        // Set explicitly, because the mutations test suite turns content access off.
        mActivityTestRule.getAwSettingsOnUiThread(mAwContents).setAllowContentAccess(true);
        TestWebServer webServer = TestWebServer.start();
        try {
            final String pageUrl =
                    webServer.setResponse("/page.html", CommonResources.ABOUT_HTML, null);
            mActivityTestRule.loadUrlSync(
                    mAwContents, mContentsClient.getOnPageFinishedHelper(), pageUrl);
            navigateTopFrameFromJsSync(
                    TestContentProvider.createContentUrl(CONTENT_URL_NAVIGATION_TARGET));
            Assert.assertEquals(ABOUT_BLANK_BLOCKED_URL, getTopFrameLastCommittedUrl());
        } finally {
            webServer.shutdown();
        }
    }

    // Shows that the browser process is what blocks the navigation in the tests above.
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add(ContentSwitches.DISABLE_WEB_SECURITY)
    @Features.DisableFeatures(AwFeatures.WEBVIEW_GRANT_CONTENT_SCHEME_ON_DEMAND)
    public void testHttpPageCanNavigateIframeToContentUrlWhenGrantOnDemandDisabled()
            throws Throwable {
        loadContentUrlIframeFromHttpPage();
        Assert.assertEquals(
                TestContentProvider.createContentUrl(CONTENT_URL_NAVIGATION_TARGET),
                getIframeLastCommittedUrl());
    }

    // Once a renderer has hosted local content, all of its pages may request navigations to
    // content:// URLs.
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add(ContentSwitches.DISABLE_WEB_SECURITY)
    @Features.EnableFeatures(AwFeatures.WEBVIEW_GRANT_CONTENT_SCHEME_ON_DEMAND)
    public void testHttpPageCanNavigateIframeToContentUrlAfterContentPage() throws Throwable {
        mActivityTestRule.getAwSettingsOnUiThread(mAwContents).setAllowContentAccess(true);
        mActivityTestRule.loadUrlSync(
                mAwContents,
                mContentsClient.getOnPageFinishedHelper(),
                TestContentProvider.createContentUrl("local_content_page"));
        loadContentUrlIframeFromHttpPage();
        Assert.assertEquals(
                TestContentProvider.createContentUrl(CONTENT_URL_NAVIGATION_TARGET),
                getIframeLastCommittedUrl());
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add(ContentSwitches.DISABLE_WEB_SECURITY)
    @Features.EnableFeatures(AwFeatures.WEBVIEW_GRANT_CONTENT_SCHEME_ON_DEMAND)
    public void testHttpPageCanNavigateIframeToContentUrlAfterFilePage() throws Throwable {
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), ASSET_URL);
        loadContentUrlIframeFromHttpPage();
        Assert.assertEquals(
                TestContentProvider.createContentUrl(CONTENT_URL_NAVIGATION_TARGET),
                getIframeLastCommittedUrl());
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add(ContentSwitches.DISABLE_WEB_SECURITY)
    @Features.EnableFeatures(AwFeatures.WEBVIEW_GRANT_CONTENT_SCHEME_ON_DEMAND)
    public void testHttpPageCanNavigateIframeToContentUrlAfterLoadDataWithBaseUrl()
            throws Throwable {
        loadDataWithBaseUrlSync(
                "<html><body></body></html>", "text/html", false, "http://example.com/", null);
        loadContentUrlIframeFromHttpPage();
        Assert.assertEquals(
                TestContentProvider.createContentUrl(CONTENT_URL_NAVIGATION_TARGET),
                getIframeLastCommittedUrl());
    }

    // Error pages don't count as local content. This uses a file:// URL, because the browser
    // process itself grants content: when a content:// error page commits.
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add(ContentSwitches.DISABLE_WEB_SECURITY)
    @Features.EnableFeatures(AwFeatures.WEBVIEW_GRANT_CONTENT_SCHEME_ON_DEMAND)
    public void testHttpPageCannotNavigateIframeToContentUrlAfterErrorPage() throws Throwable {
        mActivityTestRule.getAwSettingsOnUiThread(mAwContents).setAllowFileAccess(false);
        mActivityTestRule.loadUrlSyncAndExpectError(
                mAwContents,
                mContentsClient.getOnPageFinishedHelper(),
                mContentsClient.getOnReceivedErrorHelper(),
                "file:///blocked_page.html");
        loadContentUrlIframeFromHttpPage();
        Assert.assertEquals(ABOUT_BLANK_BLOCKED_URL, getIframeLastCommittedUrl());
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @Features.EnableFeatures(AwFeatures.WEBVIEW_GRANT_CONTENT_SCHEME_ON_DEMAND)
    public void testFilePageCanNavigateIframeToContentUrl() throws Throwable {
        AwSettings settings = mActivityTestRule.getAwSettingsOnUiThread(mAwContents);
        settings.setAllowContentAccess(true);
        settings.setAllowFileAccess(true);
        File file =
                new File(mActivityTestRule.getActivity().getCacheDir(), "file_page_iframe.html");
        try {
            try (FileOutputStream out = new FileOutputStream(file)) {
                out.write(
                        getIframeTestPageHtml(
                                        TestContentProvider.createContentUrl(
                                                CONTENT_URL_NAVIGATION_TARGET))
                                .getBytes(StandardCharsets.UTF_8));
            }
            mActivityTestRule.loadUrlSync(
                    mAwContents,
                    mContentsClient.getOnPageFinishedHelper(),
                    "file://" + file.getAbsolutePath());
            Assert.assertEquals(
                    TestContentProvider.createContentUrl(CONTENT_URL_NAVIGATION_TARGET),
                    getIframeLastCommittedUrl());
        } finally {
            file.delete();
        }
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @Features.EnableFeatures(AwFeatures.WEBVIEW_GRANT_CONTENT_SCHEME_ON_DEMAND)
    public void testLoadDataWithBaseUrlCanNavigateIframeToContentUrl() throws Throwable {
        mActivityTestRule.getAwSettingsOnUiThread(mAwContents).setAllowContentAccess(true);
        final String html =
                getIframeTestPageHtml(
                        TestContentProvider.createContentUrl(CONTENT_URL_NAVIGATION_TARGET));
        loadDataWithBaseUrlSync(html, "text/html", false, "http://example.com/", null);
        Assert.assertEquals(
                TestContentProvider.createContentUrl(CONTENT_URL_NAVIGATION_TARGET),
                getIframeLastCommittedUrl());
    }

    private static final String CONTENT_URL_IMAGE_TARGET = "content_from_http";

    private void enableImagesAndContentAccess() {
        AwSettings settings = mActivityTestRule.getAwSettingsOnUiThread(mAwContents);
        settings.setImagesEnabled(true);
        // Set explicitly, because the mutations test suite turns content access off.
        settings.setAllowContentAccess(true);
    }

    /**
     * Loads an http page containing a content:// image.
     *
     * @return how many times the content provider was asked for the image.
     */
    private int loadContentUrlImageFromHttpPage() throws Throwable {
        enableImagesAndContentAccess();

        final Context context = InstrumentationRegistry.getInstrumentation().getTargetContext();
        TestContentProvider.resetResourceRequestCount(context, CONTENT_URL_IMAGE_TARGET);
        final String page =
                getImageTestPageHtml(
                        TestContentProvider.createContentUrl(CONTENT_URL_IMAGE_TARGET));
        TestWebServer webServer = TestWebServer.start();
        try {
            final String pageUrl = webServer.setResponse("/page.html", page, null);
            mActivityTestRule.loadUrlSync(
                    mAwContents, mContentsClient.getOnPageFinishedHelper(), pageUrl);
        } finally {
            webServer.shutdown();
        }
        return TestContentProvider.getResourceRequestCount(context, CONTENT_URL_IMAGE_TARGET);
    }

    /** Loads an http page with a content:// image and checks that the browser blocked the image. */
    private void assertContentUrlImageFromHttpPageBlocked() throws Throwable {
        TestAwContentsClient.OnReceivedErrorHelper errorHelper =
                mContentsClient.getOnReceivedErrorHelper();
        int errorCount = errorHelper.getCallCount();
        Assert.assertEquals(0, loadContentUrlImageFromHttpPage());
        // Check that the browser blocked the image, rather than the page failing to load.
        errorHelper.waitForCallback(errorCount);
        Assert.assertEquals(
                TestContentProvider.createContentUrl(CONTENT_URL_IMAGE_TARGET),
                errorHelper.getRequest().getUrl());
        Assert.assertEquals("net::ERR_ACCESS_DENIED", errorHelper.getError().getDescription());
    }

    // The tests below check which renderers may load content:// subresources. They disable web
    // security, so that Blink doesn't block the load itself and the browser process is the only
    // enforcer. Each test starts with a new renderer. See crbug.com/498771668.

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add(ContentSwitches.DISABLE_WEB_SECURITY)
    @Features.EnableFeatures({
        AwFeatures.WEBVIEW_GRANT_CONTENT_SCHEME_ON_DEMAND,
        AwFeatures.WEBVIEW_RESTRICT_CONTENT_URL_SUBRESOURCES
    })
    public void testHttpPageCannotLoadContentUrlSubresource() throws Throwable {
        assertContentUrlImageFromHttpPageBlocked();
    }

    // Shows that the browser process is what blocks the load in the test above.
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add(ContentSwitches.DISABLE_WEB_SECURITY)
    @Features.EnableFeatures(AwFeatures.WEBVIEW_GRANT_CONTENT_SCHEME_ON_DEMAND)
    @Features.DisableFeatures(AwFeatures.WEBVIEW_RESTRICT_CONTENT_URL_SUBRESOURCES)
    public void testHttpPageCanLoadContentUrlSubresourceWhenRestrictionDisabled() throws Throwable {
        Assert.assertEquals(1, loadContentUrlImageFromHttpPage());
    }

    // Once a renderer has hosted local content, all of its pages may load content:// URLs.
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add(ContentSwitches.DISABLE_WEB_SECURITY)
    @Features.EnableFeatures({
        AwFeatures.WEBVIEW_GRANT_CONTENT_SCHEME_ON_DEMAND,
        AwFeatures.WEBVIEW_RESTRICT_CONTENT_URL_SUBRESOURCES
    })
    public void testHttpPageCanLoadContentUrlSubresourceAfterContentPage() throws Throwable {
        enableImagesAndContentAccess();
        mActivityTestRule.loadUrlSync(
                mAwContents,
                mContentsClient.getOnPageFinishedHelper(),
                TestContentProvider.createContentUrl("local_content_page"));
        Assert.assertEquals(1, loadContentUrlImageFromHttpPage());
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add(ContentSwitches.DISABLE_WEB_SECURITY)
    @Features.EnableFeatures({
        AwFeatures.WEBVIEW_GRANT_CONTENT_SCHEME_ON_DEMAND,
        AwFeatures.WEBVIEW_RESTRICT_CONTENT_URL_SUBRESOURCES
    })
    public void testHttpPageCanLoadContentUrlSubresourceAfterFilePage() throws Throwable {
        mActivityTestRule.loadUrlSync(
                mAwContents, mContentsClient.getOnPageFinishedHelper(), ASSET_URL);
        Assert.assertEquals(1, loadContentUrlImageFromHttpPage());
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add(ContentSwitches.DISABLE_WEB_SECURITY)
    @Features.EnableFeatures({
        AwFeatures.WEBVIEW_GRANT_CONTENT_SCHEME_ON_DEMAND,
        AwFeatures.WEBVIEW_RESTRICT_CONTENT_URL_SUBRESOURCES
    })
    public void testHttpPageCanLoadContentUrlSubresourceAfterLoadDataWithBaseUrl()
            throws Throwable {
        loadDataWithBaseUrlSync(
                "<html><body></body></html>", "text/html", false, "http://example.com/", null);
        Assert.assertEquals(1, loadContentUrlImageFromHttpPage());
    }

    // loadDataWithBaseURL() with a data: base URL doesn't give access to local resources, so it
    // doesn't grant content:.
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add(ContentSwitches.DISABLE_WEB_SECURITY)
    @Features.EnableFeatures({
        AwFeatures.WEBVIEW_GRANT_CONTENT_SCHEME_ON_DEMAND,
        AwFeatures.WEBVIEW_RESTRICT_CONTENT_URL_SUBRESOURCES
    })
    public void testHttpPageCannotLoadContentUrlSubresourceAfterLoadDataWithDataBaseUrl()
            throws Throwable {
        loadDataWithBaseUrlSync(
                "<html><body></body></html>", "text/html", false, "data:text/html,", null);
        assertContentUrlImageFromHttpPageBlocked();
    }

    // Error pages don't count as local content. This uses a file:// URL, because //content itself
    // grants content: when a content:// error page commits.
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add(ContentSwitches.DISABLE_WEB_SECURITY)
    @Features.EnableFeatures({
        AwFeatures.WEBVIEW_GRANT_CONTENT_SCHEME_ON_DEMAND,
        AwFeatures.WEBVIEW_RESTRICT_CONTENT_URL_SUBRESOURCES
    })
    public void testHttpPageCannotLoadContentUrlSubresourceAfterErrorPage() throws Throwable {
        mActivityTestRule.getAwSettingsOnUiThread(mAwContents).setAllowFileAccess(false);
        mActivityTestRule.loadUrlSyncAndExpectError(
                mAwContents,
                mContentsClient.getOnPageFinishedHelper(),
                mContentsClient.getOnReceivedErrorHelper(),
                "file:///blocked_page.html");
        assertContentUrlImageFromHttpPageBlocked();
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @Features.EnableFeatures({
        AwFeatures.WEBVIEW_GRANT_CONTENT_SCHEME_ON_DEMAND,
        AwFeatures.WEBVIEW_RESTRICT_CONTENT_URL_SUBRESOURCES
    })
    public void testContentPageCanLoadContentUrlSubresource() throws Throwable {
        enableImagesAndContentAccess();
        final Context context = InstrumentationRegistry.getInstrumentation().getTargetContext();
        TestContentProvider.resetResourceRequestCount(context, CONTENT_URL_IMAGE_TARGET);
        final String page =
                getImageTestPageHtml(
                        TestContentProvider.createContentUrl(CONTENT_URL_IMAGE_TARGET));
        TestContentProvider.register(
                "page_with_content_image", "text/html", page.getBytes(StandardCharsets.UTF_8));
        mActivityTestRule.loadUrlSync(
                mAwContents,
                mContentsClient.getOnPageFinishedHelper(),
                TestContentProvider.createContentUrl("page_with_content_image"));
        Assert.assertEquals(
                1, TestContentProvider.getResourceRequestCount(context, CONTENT_URL_IMAGE_TARGET));
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @Features.EnableFeatures({
        AwFeatures.WEBVIEW_GRANT_CONTENT_SCHEME_ON_DEMAND,
        AwFeatures.WEBVIEW_RESTRICT_CONTENT_URL_SUBRESOURCES
    })
    public void testFilePageCanLoadContentUrlSubresource() throws Throwable {
        enableImagesAndContentAccess();
        mActivityTestRule.getAwSettingsOnUiThread(mAwContents).setAllowFileAccess(true);
        final Context context = InstrumentationRegistry.getInstrumentation().getTargetContext();
        TestContentProvider.resetResourceRequestCount(context, CONTENT_URL_IMAGE_TARGET);
        File file = new File(mActivityTestRule.getActivity().getCacheDir(), "file_page_image.html");
        try {
            try (FileOutputStream out = new FileOutputStream(file)) {
                out.write(
                        getImageTestPageHtml(
                                        TestContentProvider.createContentUrl(
                                                CONTENT_URL_IMAGE_TARGET))
                                .getBytes(StandardCharsets.UTF_8));
            }
            mActivityTestRule.loadUrlSync(
                    mAwContents,
                    mContentsClient.getOnPageFinishedHelper(),
                    "file://" + file.getAbsolutePath());
            Assert.assertEquals(
                    1,
                    TestContentProvider.getResourceRequestCount(context, CONTENT_URL_IMAGE_TARGET));
        } finally {
            file.delete();
        }
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @Features.EnableFeatures({
        AwFeatures.WEBVIEW_GRANT_CONTENT_SCHEME_ON_DEMAND,
        AwFeatures.WEBVIEW_RESTRICT_CONTENT_URL_SUBRESOURCES
    })
    public void testLoadDataWithBaseUrlCanLoadContentUrlSubresource() throws Throwable {
        enableImagesAndContentAccess();
        final Context context = InstrumentationRegistry.getInstrumentation().getTargetContext();
        TestContentProvider.resetResourceRequestCount(context, CONTENT_URL_IMAGE_TARGET);
        final String html =
                getImageTestPageHtml(
                        TestContentProvider.createContentUrl(CONTENT_URL_IMAGE_TARGET));
        loadDataWithBaseUrlSync(html, "text/html", false, "http://example.com/", null);
        Assert.assertEquals(
                1, TestContentProvider.getResourceRequestCount(context, CONTENT_URL_IMAGE_TARGET));
    }

    // Navigating an iframe to an asset URL is allowed with a non-data: base URL.
    // See crbug.com/541264468.
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testIframeCanNavigateToAssetUrlWithNonDataBaseUrl() throws Throwable {
        final String html = getIframeTestPageHtml(ASSET_URL);
        loadDataWithBaseUrlSync(html, "text/html", false, "http://example.com", null);
        Assert.assertEquals(ASSET_URL, getIframeLastCommittedUrl());
    }

    // Navigating the top frame to an asset URL is allowed with a non-data: base URL.
    // See crbug.com/541264468.
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testTopFrameCanNavigateToAssetUrlWithNonDataBaseUrl() throws Throwable {
        loadDataWithBaseUrlSync(
                CommonResources.ABOUT_HTML, "text/html", false, "http://example.com", null);
        navigateTopFrameFromJsSync(ASSET_URL);
        Assert.assertEquals(ASSET_URL, getTopFrameLastCommittedUrl());
    }

    // Navigating an iframe to an asset URL is blocked with a data: base URL; the browser process
    // rewrites the blocked target URL to about:blank#blocked. Web security is disabled so that
    // Blink does not block the navigation itself, leaving the browser process as the sole enforcer.
    // See crbug.com/541264468.
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add(ContentSwitches.DISABLE_WEB_SECURITY)
    public void testIframeCannotNavigateToAssetUrlWithDataBaseUrl() throws Throwable {
        final String html = getIframeTestPageHtml(ASSET_URL);
        loadDataWithBaseUrlSync(html, "text/html", false, "data:", null);
        Assert.assertEquals(ABOUT_BLANK_BLOCKED_URL, getIframeLastCommittedUrl());
    }

    // Navigating the top frame to an asset URL is blocked with a data: base URL; the browser
    // process rewrites the blocked target URL to about:blank#blocked. Web security is disabled so
    // that Blink does not block the navigation itself, leaving the browser process as the sole
    // enforcer. See crbug.com/541264468.
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add(ContentSwitches.DISABLE_WEB_SECURITY)
    public void testTopFrameCannotNavigateToAssetUrlWithDataBaseUrl() throws Throwable {
        loadDataWithBaseUrlSync(CommonResources.ABOUT_HTML, "text/html", false, "data:", null);
        navigateTopFrameFromJsSync(ASSET_URL);
        Assert.assertEquals(ABOUT_BLANK_BLOCKED_URL, getTopFrameLastCommittedUrl());
    }

    // Same as above, but from a regular https origin rather than loadDataWithBaseURL. This is the
    // scenario from crbug.com/541264468.
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add(ContentSwitches.DISABLE_WEB_SECURITY)
    public void testIframeCannotNavigateToAssetUrlFromHttpsOrigin() throws Throwable {
        TestWebServer webServer = TestWebServer.startSsl();
        try {
            final String pageUrl =
                    webServer.setResponse(
                            "/page.html",
                            getIframeTestPageHtml(ASSET_URL),
                            CommonResources.getTextHtmlHeaders(true));
            mActivityTestRule.loadUrlSync(
                    mAwContents, mContentsClient.getOnPageFinishedHelper(), pageUrl);
            Assert.assertEquals(ABOUT_BLANK_BLOCKED_URL, getIframeLastCommittedUrl());
        } finally {
            webServer.shutdown();
        }
    }

    // Same as above, but navigating the top frame from a regular https origin.
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add(ContentSwitches.DISABLE_WEB_SECURITY)
    public void testTopFrameCannotNavigateToAssetUrlFromHttpsOrigin() throws Throwable {
        TestWebServer webServer = TestWebServer.startSsl();
        try {
            final String pageUrl =
                    webServer.setResponse(
                            "/page.html",
                            CommonResources.ABOUT_HTML,
                            CommonResources.getTextHtmlHeaders(true));
            mActivityTestRule.loadUrlSync(
                    mAwContents, mContentsClient.getOnPageFinishedHelper(), pageUrl);
            navigateTopFrameFromJsSync(ASSET_URL);
            Assert.assertEquals(ABOUT_BLANK_BLOCKED_URL, getTopFrameLastCommittedUrl());
        } finally {
            webServer.shutdown();
        }
    }

    /**
     * @return true if |fileUrl| was accessible from a data url with |baseUrl| as it's
     * base URL.
     */
    private boolean canAccessFileFromData(String baseUrl, String fileUrl) throws Throwable {
        final String imageLoaded = "LOADED";
        final String imageNotLoaded = "NOT_LOADED";
        String data =
                "<html><body>"
                        + "<img src=\""
                        + fileUrl
                        + "\" "
                        + "onload=\"document.title=\'"
                        + imageLoaded
                        + "\';\" "
                        + "onerror=\"document.title=\'"
                        + imageNotLoaded
                        + "\';\" />"
                        + "</body></html>";

        loadDataWithBaseUrlSync(data, "text/html", false, baseUrl, null);

        AwActivityTestRule.pollInstrumentationThread(
                () -> {
                    String title = mActivityTestRule.getTitleOnUiThread(mAwContents);
                    return imageLoaded.equals(title) || imageNotLoaded.equals(title);
                });

        return imageLoaded.equals(mActivityTestRule.getTitleOnUiThread(mAwContents));
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    @SuppressWarnings("Finally")
    public void testLoadDataWithBaseUrlAccessingFile() throws Throwable {
        // Create a temporary file on the filesystem we can try to read.
        File cacheDir = mActivityTestRule.getActivity().getCacheDir();
        File tempImage = File.createTempFile("test_image", ".png", cacheDir);
        Bitmap bitmap = Bitmap.createBitmap(1, 1, Bitmap.Config.RGB_565);
        FileOutputStream fos = new FileOutputStream(tempImage);
        try {
            bitmap.compress(Bitmap.CompressFormat.PNG, 100, fos);
        } finally {
            fos.close();
        }
        String imagePath = tempImage.getAbsolutePath();

        AwSettings contentSettings = mActivityTestRule.getAwSettingsOnUiThread(mAwContents);
        contentSettings.setImagesEnabled(true);
        contentSettings.setJavaScriptEnabled(true);

        try {
            final String dataBaseUrl = "data:";
            final String nonDataBaseUrl = "http://example.com";

            mAwContents.getSettings().setAllowFileAccess(false);
            String token = "" + System.currentTimeMillis();
            // All access to file://, including android_asset and android_res is blocked
            // with a data: base URL, regardless of AwSettings.getAllowFileAccess().
            Assert.assertFalse(
                    canAccessFileFromData(
                            dataBaseUrl, "file:///android_asset/asset_icon.png?" + token));
            Assert.assertFalse(
                    canAccessFileFromData(
                            dataBaseUrl, "file:///android_res/raw/resource_icon.png?" + token));
            Assert.assertFalse(
                    canAccessFileFromData(dataBaseUrl, "file://" + imagePath + "?" + token));

            // WebView always has access to android_asset and android_res for non-data
            // base URLs and can access other file:// URLs based on the value of
            // AwSettings.getAllowFileAccess().
            Assert.assertTrue(
                    canAccessFileFromData(
                            nonDataBaseUrl, "file:///android_asset/asset_icon.png?" + token));
            Assert.assertTrue(
                    canAccessFileFromData(
                            nonDataBaseUrl, "file:///android_res/raw/resource_icon.png?" + token));
            Assert.assertFalse(
                    canAccessFileFromData(nonDataBaseUrl, "file://" + imagePath + "?" + token));

            token += "a";
            mAwContents.getSettings().setAllowFileAccess(true);
            // We should still be unable to access any file:// with when loading with a
            // data: base URL, but we should now be able to access the wider file system
            // (still restricted by OS-level permission checks) with a non-data base URL.
            Assert.assertFalse(
                    canAccessFileFromData(
                            dataBaseUrl, "file:///android_asset/asset_icon.png?" + token));
            Assert.assertFalse(
                    canAccessFileFromData(
                            dataBaseUrl, "file:///android_res/raw/resource_icon.png?" + token));
            Assert.assertFalse(
                    canAccessFileFromData(dataBaseUrl, "file://" + imagePath + "?" + token));

            Assert.assertTrue(
                    canAccessFileFromData(
                            nonDataBaseUrl, "file:///android_asset/asset_icon.png?" + token));
            Assert.assertTrue(
                    canAccessFileFromData(
                            nonDataBaseUrl, "file:///android_res/raw/resource_icon.png?" + token));
            Assert.assertTrue(
                    canAccessFileFromData(nonDataBaseUrl, "file://" + imagePath + "?" + token));
        } finally {
            if (!tempImage.delete()) throw new AssertionError();
        }
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testLoadDataWithBaseUrlRecordsFileAccessDestinationHistogram() throws Throwable {
        AwSettings contentSettings = mActivityTestRule.getAwSettingsOnUiThread(mAwContents);
        contentSettings.setImagesEnabled(true);
        contentSettings.setJavaScriptEnabled(true);

        String histogramName = "Android.WebView.LoadDataWithBaseUrl.FileAccessDestination";
        // RequestDestination.IMAGE is 8 (defined in services/network/public/mojom/fetch_api.mojom)
        int destinationImage = 8;
        String nonDataBaseUrl = "http://example.com";
        String dataBaseUrl = "data:text/html,";

        // Loading with a non-data base URL that loads two local images should record
        // the IMAGE destination exactly once for the page load.
        var watcher = HistogramWatcher.newSingleRecordWatcher(histogramName, destinationImage);
        String imageLoaded = "LOADED";
        String htmlWithTwoImages =
                "<html><body>"
                        + "<img src=\"file:///android_asset/asset_icon.png\" "
                        + "onload=\"document.title=\'"
                        + imageLoaded
                        + "\';\" />"
                        + "<img src=\"file:///android_res/raw/resource_icon.png\" />"
                        + "</body></html>";
        loadDataWithBaseUrlSync(htmlWithTwoImages, "text/html", false, nonDataBaseUrl, null);
        AwActivityTestRule.pollInstrumentationThread(
                () -> imageLoaded.equals(mActivityTestRule.getTitleOnUiThread(mAwContents)));
        watcher.assertExpected();

        // Loading with a data: base URL should not record the histogram because its origin
        // is opaque/data: and local access is blocked.
        var noRecordsWatcher = HistogramWatcher.newBuilder().expectNoRecords(histogramName).build();
        loadDataWithBaseUrlSync(htmlWithTwoImages, "text/html", false, dataBaseUrl, null);
        noRecordsWatcher.assertExpected();
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testLoadDataWithBaseUrlRecordsContentAccessDestinationHistogram() throws Throwable {
        AwSettings contentSettings = mActivityTestRule.getAwSettingsOnUiThread(mAwContents);
        contentSettings.setImagesEnabled(true);
        contentSettings.setJavaScriptEnabled(true);
        contentSettings.setAllowContentAccess(true);

        String histogramName = "Android.WebView.LoadDataWithBaseUrl.ContentAccessDestination";
        int destinationImage = 8;
        String nonDataBaseUrl = "http://example.com";
        String contentImageUrl = TestContentProvider.createContentUrl("image");

        var watcher = HistogramWatcher.newSingleRecordWatcher(histogramName, destinationImage);
        String imageLoaded = "LOADED";
        String htmlWithTwoContentImages =
                "<html><body>"
                        + "<img src=\""
                        + contentImageUrl
                        + "\" "
                        + "onload=\"document.title=\'"
                        + imageLoaded
                        + "\';\" />"
                        + "<img src=\""
                        + contentImageUrl
                        + "\" />"
                        + "</body></html>";
        loadDataWithBaseUrlSync(
                htmlWithTwoContentImages, "text/html", false, nonDataBaseUrl, null);
        AwActivityTestRule.pollInstrumentationThread(
                () -> imageLoaded.equals(mActivityTestRule.getTitleOnUiThread(mAwContents)));
        watcher.assertExpected();
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testLoadDataWithBaseUrlTopLevelNavigationRecordsDocumentDestination()
            throws Throwable {
        AwSettings contentSettings = mActivityTestRule.getAwSettingsOnUiThread(mAwContents);
        contentSettings.setJavaScriptEnabled(true);

        String contentHistogramName =
                "Android.WebView.LoadDataWithBaseUrl.ContentAccessDestination";
        // RequestDestination.DOCUMENT is 3.
        // Defined in services/network/public/mojom/fetch_api.mojom.
        int destinationDocument = 3;
        String nonDataBaseUrl = "http://example.com";
        String targetContentUrl = TestContentProvider.createContentUrl("target");

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(contentHistogramName, destinationDocument);

        TestCallbackHelperContainer.OnPageFinishedHelper onPageFinishedHelper =
                mContentsClient.getOnPageFinishedHelper();
        int currentCallCount = onPageFinishedHelper.getCallCount();

        String htmlWithScript =
                "<html><body><script>location.href = '"
                        + targetContentUrl
                        + "';</script></body></html>";
        loadDataWithBaseUrlSync(htmlWithScript, "text/html", false, nonDataBaseUrl, null);
        onPageFinishedHelper.waitForCallback(currentCallCount, 1);

        watcher.assertExpected();
    }

    /** Disallowed from running on Svelte devices due to OOM errors: crbug.com/598013 */
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testLoadLargeData() throws Throwable {
        // Chrome only allows URLs up to 2MB in IPC. Test something larger than this.
        // Note that the real URI may be significantly large if it gets encoded into
        // base64.
        final int kDataLength = 5 * 1024 * 1024;
        StringBuilder doc = new StringBuilder();
        doc.append("<html><head></head><body><!-- ");
        int i = doc.length();
        doc.setLength(i + kDataLength);
        while (i < doc.length()) doc.setCharAt(i++, 'A');
        doc.append("--><script>window.gotToEndOfBody=true;</script></body></html>");

        AwActivityTestRule.enableJavaScriptOnUiThread(mAwContents);
        loadDataWithBaseUrlSync(doc.toString(), "text/html", false, null, null);
        Assert.assertEquals(
                "true",
                mActivityTestRule.executeJavaScriptAndWaitForResult(
                        mAwContents, mContentsClient, "window.gotToEndOfBody"));
    }

    @SuppressLint("SetJavaScriptEnabled")
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testOnPageFinishedBaseUrlSpoof() throws Throwable {
        CountDownLatch stallLatch = new CountDownLatch(1);
        try (TestWebServer webServer = TestWebServer.start();
                TestWebServer stallServer = TestWebServer.startAdditional()) {
            try {
                stallServer.setResponseWithRunnableAction(
                        "/stall",
                        "<html><body>stalled</body></html>",
                        java.util.Collections.emptyList(),
                        () -> {
                            try {
                                stallLatch.await();
                            } catch (InterruptedException e) {
                            }
                        });
                String maliciousUrl =
                        webServer.setResponse(
                                "/evil.html",
                                "<html><body>malicious</body></html>",
                                java.util.Collections.emptyList());

                final String trustedBaseUrl = "https://trusted.example/";
                final String pageHtml =
                        "<html><body>"
                                + "<img src='"
                                + stallServer.getBaseUrl()
                                + "stall'>"
                                + "<script>setTimeout(() => { location.href = '"
                                + maliciousUrl
                                + "'; }, 100);</script>"
                                + "</body></html>";

                mActivityTestRule.getAwSettingsOnUiThread(mAwContents).setJavaScriptEnabled(true);

                TestCallbackHelperContainer.OnPageFinishedHelper onPageFinishedHelper =
                        mContentsClient.getOnPageFinishedHelper();
                int callCount = onPageFinishedHelper.getCallCount();

                mActivityTestRule.loadDataWithBaseUrlAsync(
                        mAwContents, pageHtml, "text/html", false, trustedBaseUrl, null);

                onPageFinishedHelper.waitForCallback(callCount, 2);
                Assert.assertEquals(maliciousUrl, onPageFinishedHelper.getUrl());
            } finally {
                stallLatch.countDown();
            }
        }
    }

    @SuppressLint("SetJavaScriptEnabled")
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testOnPageFinishedWhenInterrupted() throws Throwable {
        // See crbug.com/594001 -- when a javascript: URL is loaded, the pending entry
        // gets discarded and the previous load goes through a different path
        // inside NavigationController.
        final String pageHtml = "<html><body>Hello, world!</body></html>";
        final String baseUrl = "http://example.com/";
        mActivityTestRule.getAwSettingsOnUiThread(mAwContents).setJavaScriptEnabled(true);
        final TestCallbackHelperContainer.OnPageFinishedHelper onPageFinishedHelper =
                mContentsClient.getOnPageFinishedHelper();
        final int callCount = onPageFinishedHelper.getCallCount();

        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(
                        () -> {
                            mAwContents.loadDataWithBaseURL(
                                    baseUrl, pageHtml, "text/html", "utf-8", null);
                            // The UI thread does not yield, so the commit IPC cannot be processed.
                            // This guarantees the javascript URL hits the pending entry.
                            mAwContents.loadUrl("javascript:42+42");
                        });

        onPageFinishedHelper.waitForCallback(callCount);
        Assert.assertEquals(baseUrl, onPageFinishedHelper.getUrl());
    }

    @SuppressLint("SetJavaScriptEnabled")
    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testOnPageFinishedWithInvalidBaseUrlWhenInterrupted() throws Throwable {
        final String pageHtml = CommonResources.ABOUT_HTML;
        final String invalidBaseUrl = "http://";
        mActivityTestRule.getAwSettingsOnUiThread(mAwContents).setJavaScriptEnabled(true);
        final TestCallbackHelperContainer.OnPageFinishedHelper onPageFinishedHelper =
                mContentsClient.getOnPageFinishedHelper();
        final int callCount = onPageFinishedHelper.getCallCount();

        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(
                        () -> {
                            mAwContents.loadDataWithBaseURL(
                                    invalidBaseUrl, pageHtml, "text/html", "utf-8", null);
                            // The UI thread does not yield, so the commit IPC cannot be processed.
                            // This guarantees the javascript URL hits the pending entry.
                            mAwContents.loadUrl("javascript:42+42");
                        });

        onPageFinishedHelper.waitForCallback(callCount);
        // Verify that the load succeeds. The actual base url is undefined.
        Assert.assertEquals(
                CommonResources.ABOUT_TITLE, mActivityTestRule.getTitleOnUiThread(mAwContents));
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testWindowOriginForHttpSchemeUrl() throws Throwable {
        String baseUri = "https://google.com";
        AwSettings contentSettings = mActivityTestRule.getAwSettingsOnUiThread(mAwContents);
        contentSettings.setJavaScriptEnabled(true);
        loadDataWithBaseUrlSync("", "text/html", false, baseUri, null);
        Assert.assertEquals(
                "\"https://google.com\"",
                mActivityTestRule.executeJavaScriptAndWaitForResult(
                        mAwContents, mContentsClient, "window.origin;"));
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testWindowOriginForCustomSchemeUrl() throws Throwable {
        String baseUri = "x-thread://-86516399/2465766146407674724";
        AwSettings contentSettings = mActivityTestRule.getAwSettingsOnUiThread(mAwContents);
        contentSettings.setJavaScriptEnabled(true);
        loadDataWithBaseUrlSync("", "text/html", false, baseUri, null);
        Assert.assertEquals(
                "\"x-thread://\"",
                mActivityTestRule.executeJavaScriptAndWaitForResult(
                        mAwContents, mContentsClient, "window.origin;"));
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    public void testXhrForHttpSchemeUrl() throws Throwable {
        Assert.assertTrue(verifyXhrForUrls("https://google.com/1", "https://google.com/2"));
    }

    @Test
    @SmallTest
    @Feature({"AndroidWebView"})
    // https://crbug.com/900528
    public void testXhrForCustomSchemeUrl() throws Throwable {
        Assert.assertTrue(verifyXhrForUrls("myscheme://mydomain/1", "myscheme://mydomain/2"));
    }

    /**
     * Verify that XHR can be correctly run with the set base URI, regardless of its scheme.
     *
     * @param baseUri Base URI to start from.
     * @param textUri The text URI to fetch the text from.
     */
    private boolean verifyXhrForUrls(String baseUri, String textUri) throws Throwable {
        final String successMsg = "SUCCESS";
        final String errorMsg = "ERROR";
        final String data =
                "<html><head><script type='text/javascript'>"
                        + "var xhr = new XMLHttpRequest();"
                        + "xhr.open('GET', '"
                        + textUri
                        + "', true);"
                        + "xhr.onload = function(e) {"
                        + "  if (xhr.readyState === 4 && xhr.status === 200) {"
                        + "    document.title = xhr.responseText;"
                        + "  } else {"
                        + "    console.log('Error status: ' + xhr.statusText);"
                        + "    document.title = '"
                        + errorMsg
                        + "';"
                        + "  }"
                        + "};"
                        + "xhr.onerror = function(e) {"
                        + "  console.log('Error status: ' + xhr.statusText);"
                        + "  document.title = '"
                        + errorMsg
                        + "';"
                        + "};"
                        + "xhr.send(null);"
                        + "</script></head></html>";

        // Intercept TEXT URI request, and respond with 'SUCCESS'.
        TestAwContentsClient client =
                new TestAwContentsClient() {
                    @Override
                    public WebResourceResponseInfo shouldInterceptRequest(
                            AwWebResourceRequest request) {
                        String url = request.getUrl();
                        if (textUri.equals(url)) {
                            return new WebResourceResponseInfo(
                                    "text/plaintext",
                                    "utf-8",
                                    createInputStreamForString(successMsg));
                        } else {
                            return super.shouldInterceptRequest(request);
                        }
                    }
                };

        // We need extra setup with the new client.
        final AwTestContainerView testContainerView =
                mActivityTestRule.createAwTestContainerViewOnMainSync(client);
        AwContents awContents = testContainerView.getAwContents();
        mActivityTestRule.getAwSettingsOnUiThread(awContents).setJavaScriptEnabled(true);

        // Starting from BASE URI, load data that loads JS URI.
        mActivityTestRule.loadDataWithBaseUrlSync(
                awContents,
                client.getOnPageFinishedHelper(),
                data,
                "text/html",
                false,
                baseUri,
                null);

        // Polling here as XHR may take extra steps to change the title.
        AwActivityTestRule.pollInstrumentationThread(
                () -> {
                    String title = mActivityTestRule.getTitleOnUiThread(awContents);
                    return successMsg.equals(title) || errorMsg.equals(title);
                });
        return successMsg.equals(mActivityTestRule.getTitleOnUiThread(awContents));
    }

    private InputStream createInputStreamForString(String str) {
        return new ByteArrayInputStream(str.getBytes(Charset.defaultCharset()));
    }
}
