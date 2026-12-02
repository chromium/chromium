// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.test;

import androidx.test.filters.SmallTest;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.Parameterized;
import org.junit.runners.Parameterized.UseParametersRunnerFactory;

import org.chromium.android_webview.AwContents;
import org.chromium.android_webview.AwRenderProcess;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Feature;
import org.chromium.net.test.util.TestWebServer;

import java.util.HashSet;
import java.util.Set;

/** Integration tests for WebView WebUI handling. */
@RunWith(Parameterized.class)
@UseParametersRunnerFactory(AwJUnit4ClassRunnerWithParameters.Factory.class)
@Batch(Batch.PER_CLASS)
public class AwWebUiTest extends AwParameterizedTest {
    @Rule public AwActivityTestRule mActivityTestRule;

    private TestAwContentsClient mContentsClient;
    private AwContents mAwContents;

    public AwWebUiTest(AwSettingsMutation param) {
        mActivityTestRule = new AwActivityTestRule(param.getMutation());
    }

    @Before
    public void setUp() {
        mContentsClient = new TestAwContentsClient();
        AwTestContainerView testContainerView =
                mActivityTestRule.createAwTestContainerViewOnMainSync(mContentsClient);
        mAwContents = testContainerView.getAwContents();
        AwActivityTestRule.enableJavaScriptOnUiThread(mAwContents);
    }

    private AwRenderProcess getRenderProcessOnUiThread(final AwContents awContents)
            throws Exception {
        return ThreadUtils.runOnUiThreadBlocking(() -> awContents.getRenderProcess());
    }

    @Test
    @Feature({"AndroidWebView"})
    @SmallTest
    public void testNonChromeSchemeWebUiHostIframeDoesNotCrash() throws Throwable {
        TestWebMessageListener listener = new TestWebMessageListener();
        TestWebMessageListener.addWebMessageListenerOnUiThread(
                mAwContents, "listener", new String[] {"*"}, listener);

        final String iframeHtml =
                """
                <html><body><script>
                  listener.postMessage(
                      String(typeof chrome !== 'undefined' && typeof chrome.send === 'function'));
                </script></body></html>
                """;
        for (String url : new String[] {"https://user-actions/", "https://safe-browsing/"}) {
            mContentsClient
                    .getShouldInterceptRequestHelper()
                    .enqueueHtmlResponseForUrl(url, iframeHtml, null);
        }

        TestWebServer webServer = TestWebServer.start();
        try {
            final String pageUrl =
                    webServer.setResponse(
                            "/webui_host_iframe.html",
                            """
                            <html>
                              <head><title>Host Page</title></head>
                              <body>
                                <iframe src="https://user-actions/"></iframe>
                                <iframe src="https://safe-browsing/"></iframe>
                              </body>
                            </html>
                            """,
                            null);
            mActivityTestRule.loadUrlSync(
                    mAwContents, mContentsClient.getOnPageFinishedHelper(), pageUrl);
            Assert.assertEquals("Host Page", mActivityTestRule.getTitleOnUiThread(mAwContents));
            Assert.assertEquals(
                    0, mContentsClient.getShouldOverrideUrlLoadingHelper().getCallCount());

            Set<String> observedOrigins = new HashSet<>();
            for (int i = 0; i < 2; i++) {
                TestWebMessageListener.Data data = listener.waitForOnPostMessage();
                Assert.assertFalse(data.mIsMainFrame);
                Assert.assertEquals(
                        "Iframe at "
                                + data.mSourceOrigin
                                + " must not receive WebUI chrome.send bindings",
                        "false",
                        data.getAsString());
                observedOrigins.add(data.mSourceOrigin.toString());
            }
            Assert.assertEquals(
                    Set.of("https://user-actions", "https://safe-browsing"), observedOrigins);
        } finally {
            webServer.shutdown();
        }
    }

    @Test
    @Feature({"AndroidWebView"})
    @SmallTest
    public void testNonChromeMainFrameDoesNotGetBindings() throws Throwable {
        final String html =
                """
                <html>
                <head>
                <title>Not WebUI</title>
                </head>
                <body>
                <p>This is not a WebUI page</p>
                </body>
                </html>
                """;
        for (String url : new String[] {"https://safe-browsing/", "https://user-actions/"}) {
            mContentsClient
                    .getShouldInterceptRequestHelper()
                    .enqueueHtmlResponseForUrl(url, html, null);
            mActivityTestRule.loadUrlSync(
                    mAwContents, mContentsClient.getOnPageFinishedHelper(), url);
            Assert.assertEquals("Not WebUI", mActivityTestRule.getTitleOnUiThread(mAwContents));
            String hasChromeSend =
                    mActivityTestRule.executeJavaScriptAndWaitForResult(
                            mAwContents,
                            mContentsClient,
                            "typeof chrome !== 'undefined' && typeof chrome.send === 'function'");
            Assert.assertEquals(
                    "Non-chrome:// URL " + url + " must not receive WebUI chrome.send bindings",
                    "false",
                    hasChromeSend);
            final AwRenderProcess rendererProcess = getRenderProcessOnUiThread(mAwContents);
            if (rendererProcess != null) {
                boolean isLocked =
                        ThreadUtils.runOnUiThreadBlocking(
                                () -> rendererProcess.isProcessLockedToSiteForTesting());
                Assert.assertFalse("Ordinary https:// URL should not lock process", isLocked);
            }
        }
    }
}
