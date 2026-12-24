// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.test;

import android.net.Uri;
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
import org.chromium.android_webview.common.AwFeatures;
import org.chromium.android_webview.permission.AwPermissionRequest;
import org.chromium.android_webview.permission.Resource;
import org.chromium.android_webview.test.util.CommonResources;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.net.test.util.TestWebServer;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.atomic.AtomicLong;
import java.util.concurrent.atomic.AtomicReference;

/** Test MediaAccessPermissionRequest. */
@RunWith(Parameterized.class)
@UseParametersRunnerFactory(AwJUnit4ClassRunnerWithParameters.Factory.class)
public class MediaAccessPermissionRequestTest extends AwParameterizedTest {
    @Rule public AwActivityTestRule mActivityTestRule;

    private static class OnPermissionRequestHelper extends CallbackHelper {
        private boolean mCanceled;

        public void notifyCanceled() {
            mCanceled = true;
            notifyCalled();
        }

        public boolean canceled() {
            return mCanceled;
        }
    }

    private static final String DATA =
            """
            <html>
              <script>
                var constraints = {audio: true, video: true};
                var video = document.querySelector('video');
                function successCallback(stream) {
                  window.document.title = 'grant';
                  video.srcObject = stream;
                }
                function errorCallback(error) {
                  window.document.title = 'deny';
                  console.log('navigator.getUserMedia error: ', error);
                }
                navigator.webkitGetUserMedia(constraints, successCallback, errorCallback);
              </script>
              <body>
                <video autoplay></video>
              </body>
            </html>
            """;

    private static final String SPEECH_DATA =
            """
            <html>
              <script>
                var recognition = new webkitSpeechRecognition();
                recognition.onerror = function(event) {
                  var msg = 'error:' + event.error;
                  window.document.title = msg;
                  if (window.parent !== window) window.parent.postMessage(msg, '*');
                };
                recognition.start();
              </script>
            </html>
            """;

    private TestWebServer mTestWebServer;
    private String mWebRtcPage;

    public MediaAccessPermissionRequestTest(AwSettingsMutation param) {
        this.mActivityTestRule = new AwActivityTestRule(param.getMutation());
    }

    @Before
    public void setUp() throws Exception {
        mTestWebServer = TestWebServer.start();
        mWebRtcPage =
                mTestWebServer.setResponse(
                        "/WebRTC", DATA, CommonResources.getTextHtmlHeaders(true));
    }

    @After
    public void tearDown() {
        mTestWebServer.shutdown();
        mTestWebServer = null;
    }

    @Test
    @Feature({"AndroidWebView"})
    @SmallTest
    @CommandLineFlags.Add(ContentSwitches.USE_FAKE_DEVICE_FOR_MEDIA_STREAM)
    public void testGrantAccess() throws Throwable {
        final OnPermissionRequestHelper helper = new OnPermissionRequestHelper();
        TestAwContentsClient contentsClient =
                new TestAwContentsClient() {
                    @Override
                    public void onPermissionRequest(AwPermissionRequest awPermissionRequest) {
                        awPermissionRequest.grant();
                        helper.notifyCalled();
                    }
                };
        final AwTestContainerView testContainerView =
                mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        final AwContents awContents = testContainerView.getAwContents();
        AwActivityTestRule.enableJavaScriptOnUiThread(awContents);
        int callCount = helper.getCallCount();
        mActivityTestRule.loadUrlAsync(awContents, mWebRtcPage, null);
        helper.waitForCallback(callCount);
        pollTitleAs("grant", awContents);
    }

    @Test
    @Feature({"AndroidWebView"})
    @SmallTest
    @CommandLineFlags.Add(ContentSwitches.USE_FAKE_DEVICE_FOR_MEDIA_STREAM)
    public void testDenyAccess() throws Throwable {
        final OnPermissionRequestHelper helper = new OnPermissionRequestHelper();
        TestAwContentsClient contentsClient =
                new TestAwContentsClient() {
                    @Override
                    public void onPermissionRequest(AwPermissionRequest awPermissionRequest) {
                        awPermissionRequest.deny();
                        helper.notifyCalled();
                    }
                };
        final AwTestContainerView testContainerView =
                mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        final AwContents awContents = testContainerView.getAwContents();
        AwActivityTestRule.enableJavaScriptOnUiThread(awContents);
        int callCount = helper.getCallCount();
        mActivityTestRule.loadUrlAsync(awContents, mWebRtcPage, null);
        helper.waitForCallback(callCount);
        pollTitleAs("deny", awContents);
    }

    private void pollTitleAs(final String title, final AwContents awContents) {
        AwActivityTestRule.pollInstrumentationThread(
                () -> title.equals(mActivityTestRule.getTitleOnUiThread(awContents)));
    }

    @Test
    @Feature({"AndroidWebView"})
    @SmallTest
    @CommandLineFlags.Add(ContentSwitches.USE_FAKE_DEVICE_FOR_MEDIA_STREAM)
    public void testDenyAccessByDefault() throws Throwable {
        final OnPermissionRequestHelper helper = new OnPermissionRequestHelper();
        TestAwContentsClient contentsClient =
                new TestAwContentsClient() {
                    @Override
                    public void onPermissionRequest(AwPermissionRequest awPermissionRequest) {
                        // Intentionally do nothing with awPermissionRequest.
                        helper.notifyCalled();
                    }
                };
        final AwTestContainerView testContainerView =
                mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        final AwContents awContents = testContainerView.getAwContents();
        AwActivityTestRule.enableJavaScriptOnUiThread(awContents);
        int callCount = helper.getCallCount();
        mActivityTestRule.loadUrlAsync(awContents, mWebRtcPage, null);
        helper.waitForCallback(callCount);

        // Cause AwPermissionRequest to be garbage collected, which should deny
        // the request.
        Runtime.getRuntime().gc();

        // Poll with gc in each iteration to reduce flake.
        AwActivityTestRule.pollInstrumentationThread(
                () -> {
                    Runtime.getRuntime().gc();
                    return "deny".equals(mActivityTestRule.getTitleOnUiThread(awContents));
                });
    }

    @Test
    @Feature({"AndroidWebView"})
    @SmallTest
    @CommandLineFlags.Add(ContentSwitches.USE_FAKE_DEVICE_FOR_MEDIA_STREAM)
    public void testCancelPermission() throws Throwable {
        final OnPermissionRequestHelper helper = new OnPermissionRequestHelper();
        TestAwContentsClient contentsClient =
                new TestAwContentsClient() {
                    private AwPermissionRequest mRequest;

                    @Override
                    public void onPermissionRequest(AwPermissionRequest awPermissionRequest) {
                        Assert.assertNull(mRequest);
                        mRequest = awPermissionRequest;
                        // Don't respond and wait for the request canceled.
                        helper.notifyCalled();
                    }

                    @Override
                    public void onPermissionRequestCanceled(
                            AwPermissionRequest awPermissionRequest) {
                        Assert.assertNotNull(mRequest);
                        if (mRequest == awPermissionRequest) helper.notifyCanceled();
                        mRequest = null;
                    }
                };
        final AwTestContainerView testContainerView =
                mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        final AwContents awContents = testContainerView.getAwContents();
        AwActivityTestRule.enableJavaScriptOnUiThread(awContents);
        int callCount = helper.getCallCount();
        mActivityTestRule.loadUrlAsync(awContents, mWebRtcPage, null);
        helper.waitForCallback(callCount);
        callCount = helper.getCallCount();
        // Load the same page again, the previous request should be canceled.
        mActivityTestRule.loadUrlAsync(awContents, mWebRtcPage, null);
        helper.waitForCallback(callCount);
        Assert.assertTrue(helper.canceled());
    }

    @Test
    @Feature({"AndroidWebView"})
    @SmallTest
    @CommandLineFlags.Add(ContentSwitches.HOST_RESOLVER_RULES + "=MAP * 127.0.0.1")
    public void testDenyInsecureHttpOrigin() throws Throwable {
        String speechUrl =
                mTestWebServer.setResponse(
                        "/Speech", SPEECH_DATA, CommonResources.getTextHtmlHeaders(true));
        Uri parsed = Uri.parse(speechUrl);
        String insecureUrl =
                parsed.buildUpon()
                        .encodedAuthority("a.test:" + parsed.getPort())
                        .build()
                        .toString();

        final OnPermissionRequestHelper helper = new OnPermissionRequestHelper();
        TestAwContentsClient contentsClient =
                new TestAwContentsClient() {
                    @Override
                    public void onPermissionRequest(AwPermissionRequest awPermissionRequest) {
                        awPermissionRequest.grant();
                        helper.notifyCalled();
                    }
                };
        final AwTestContainerView testContainerView =
                mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        final AwContents awContents = testContainerView.getAwContents();
        AwActivityTestRule.enableJavaScriptOnUiThread(awContents);

        mActivityTestRule.loadUrlAsync(awContents, insecureUrl, null);
        pollTitleAs("error:not-allowed", awContents);
        Assert.assertEquals(0, helper.getCallCount());
    }

    @Test
    @Feature({"AndroidWebView"})
    @SmallTest
    @CommandLineFlags.Add(ContentSwitches.HOST_RESOLVER_RULES + "=MAP * 127.0.0.1")
    public void testDenyTrustworthyIframeInInsecureHttpOrigin() throws Throwable {
        var headers = CommonResources.getTextHtmlHeaders(true);
        String iframeUrl = mTestWebServer.setResponse("/SpeechIframe", SPEECH_DATA, headers);
        String parentHtml =
                "<script>onmessage = e => document.title = e.data;</script>"
                        + "<iframe src='"
                        + iframeUrl
                        + "' allow='microphone'></iframe>";
        String parentUrl =
                mTestWebServer
                        .setResponse("/InsecureParent", parentHtml, headers)
                        .replaceFirst("://localhost:", "://a.test:");

        var helper = new OnPermissionRequestHelper();
        var client =
                new TestAwContentsClient() {
                    @Override
                    public void onPermissionRequest(AwPermissionRequest request) {
                        request.grant();
                        helper.notifyCalled();
                    }
                };
        AwContents awContents =
                mActivityTestRule.createAwTestContainerViewOnMainSync(client).getAwContents();
        AwActivityTestRule.enableJavaScriptOnUiThread(awContents);
        mActivityTestRule.loadUrlAsync(awContents, parentUrl, null);
        pollTitleAs("error:not-allowed", awContents);
        Assert.assertEquals(0, helper.getCallCount());
    }

    @Test
    @Feature({"AndroidWebView"})
    @SmallTest
    @CommandLineFlags.Add(ContentSwitches.HOST_RESOLVER_RULES + "=MAP * 127.0.0.1")
    @DisableFeatures(AwFeatures.WEBVIEW_MEDIA_ACCESS_REQUIRES_SECURE_ORIGIN)
    public void testInsecureHttpOriginAllowedWhenKillSwitchDisabled() throws Throwable {
        String speechUrl =
                mTestWebServer.setResponse(
                        "/SpeechKillSwitch", SPEECH_DATA, CommonResources.getTextHtmlHeaders(true));
        Uri parsed = Uri.parse(speechUrl);
        String insecureUrl =
                parsed.buildUpon()
                        .encodedAuthority("a.test:" + parsed.getPort())
                        .build()
                        .toString();

        final OnPermissionRequestHelper helper = new OnPermissionRequestHelper();
        final AtomicReference<Uri> requestedOrigin = new AtomicReference<>();
        final AtomicLong requestedResources = new AtomicLong();
        TestAwContentsClient contentsClient =
                new TestAwContentsClient() {
                    @Override
                    public void onPermissionRequest(AwPermissionRequest awPermissionRequest) {
                        requestedOrigin.set(awPermissionRequest.getOrigin());
                        requestedResources.set(awPermissionRequest.getResources());
                        awPermissionRequest.deny();
                        helper.notifyCalled();
                    }
                };
        final AwTestContainerView testContainerView =
                mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        final AwContents awContents = testContainerView.getAwContents();
        AwActivityTestRule.enableJavaScriptOnUiThread(awContents);

        int callCount = helper.getCallCount();
        mActivityTestRule.loadUrlAsync(awContents, insecureUrl, null);
        helper.waitForCallback(callCount);
        Assert.assertEquals("http", requestedOrigin.get().getScheme());
        Assert.assertEquals("a.test", requestedOrigin.get().getHost());
        Assert.assertTrue((requestedResources.get() & Resource.AUDIO_CAPTURE) != 0);
    }

    @Test
    @Feature({"AndroidWebView"})
    @SmallTest
    @CommandLineFlags.Add(ContentSwitches.USE_FAKE_DEVICE_FOR_MEDIA_STREAM)
    public void testGrantAccessFromContentOrigin() throws Throwable {
        String target = "media_access_content_test.html";
        TestContentProvider.register(target, "text/html", DATA.getBytes(StandardCharsets.UTF_8));
        String contentUrl = TestContentProvider.createContentUrl(target);

        final OnPermissionRequestHelper helper = new OnPermissionRequestHelper();
        TestAwContentsClient contentsClient =
                new TestAwContentsClient() {
                    @Override
                    public void onPermissionRequest(AwPermissionRequest awPermissionRequest) {
                        awPermissionRequest.grant();
                        helper.notifyCalled();
                    }
                };
        final AwTestContainerView testContainerView =
                mActivityTestRule.createAwTestContainerViewOnMainSync(contentsClient);
        final AwContents awContents = testContainerView.getAwContents();
        AwActivityTestRule.enableJavaScriptOnUiThread(awContents);
        awContents.getSettings().setAllowContentAccess(true);

        int callCount = helper.getCallCount();
        mActivityTestRule.loadUrlAsync(awContents, contentUrl, null);
        helper.waitForCallback(callCount);
        pollTitleAs("grant", awContents);
    }

    private static final String POLICY_RESULT_HISTOGRAM =
            "Android.WebView.MediaAccess.PermissionsPolicyResult";

    private int loadWithPermissionsPolicy(
            AwContents awContents,
            OnPermissionRequestHelper helper,
            String path,
            String policy,
            String constraints,
            String expectedTitle) {
        List<Pair<String, String>> headers =
                new ArrayList<>(CommonResources.getTextHtmlHeaders(true));
        headers.add(Pair.create("Permissions-Policy", policy));
        String html =
                DATA.replace("{audio: true, video: true}", constraints)
                        .replace("'grant'", "'" + path + ":grant'")
                        .replace("'deny'", "'" + path + ":deny'");
        String url = mTestWebServer.setResponse(path, html, headers);
        int before = helper.getCallCount();
        mActivityTestRule.loadUrlAsync(awContents, url, null);
        pollTitleAs(path + ":" + expectedTitle, awContents);
        return helper.getCallCount() - before;
    }

    @Test
    @Feature({"AndroidWebView"})
    @SmallTest
    @CommandLineFlags.Add(ContentSwitches.USE_FAKE_DEVICE_FOR_MEDIA_STREAM)
    @EnableFeatures(AwFeatures.WEBVIEW_MEDIA_ACCESS_ENFORCE_PERMISSIONS_POLICY)
    public void testPermissionsPolicyEnforcedWhenEnabled() throws Throwable {
        OnPermissionRequestHelper helper = new OnPermissionRequestHelper();
        TestAwContentsClient client =
                new TestAwContentsClient() {
                    @Override
                    public void onPermissionRequest(AwPermissionRequest request) {
                        request.grant();
                        helper.notifyCalled();
                    }
                };
        AwContents awContents =
                mActivityTestRule.createAwTestContainerViewOnMainSync(client).getAwContents();
        AwActivityTestRule.enableJavaScriptOnUiThread(awContents);

        // Enum values from WebViewMediaAccessPermissionsPolicyResult:
        // 0 = kAllowed, 2 = kBlockedPartial.
        try (HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(POLICY_RESULT_HISTOGRAM, 2, 2, 0)
                        .build()) {
            // Single-feature blocks reject a combined request without prompting.
            Assert.assertEquals(
                    0,
                    loadWithPermissionsPolicy(
                            awContents,
                            helper,
                            "/BlockCam",
                            "camera=()",
                            "{audio: true, video: true}",
                            "deny"));
            Assert.assertEquals(
                    0,
                    loadWithPermissionsPolicy(
                            awContents,
                            helper,
                            "/BlockMic",
                            "microphone=()",
                            "{audio: true, video: true}",
                            "deny"));
            // Blocking only camera still allows an audio-only request to prompt and succeed.
            Assert.assertEquals(
                    1,
                    loadWithPermissionsPolicy(
                            awContents,
                            helper,
                            "/AllowMic",
                            "camera=()",
                            "{audio: true}",
                            "grant"));
        }
    }

    @Test
    @Feature({"AndroidWebView"})
    @SmallTest
    @CommandLineFlags.Add(ContentSwitches.USE_FAKE_DEVICE_FOR_MEDIA_STREAM)
    @DisableFeatures(AwFeatures.WEBVIEW_MEDIA_ACCESS_ENFORCE_PERMISSIONS_POLICY)
    public void testBlockedByPermissionsPolicyStillPromptsWhenDisabled() throws Throwable {
        OnPermissionRequestHelper helper = new OnPermissionRequestHelper();
        TestAwContentsClient client =
                new TestAwContentsClient() {
                    @Override
                    public void onPermissionRequest(AwPermissionRequest request) {
                        request.deny();
                        helper.notifyCalled();
                    }
                };
        AwContents awContents =
                mActivityTestRule.createAwTestContainerViewOnMainSync(client).getAwContents();
        AwActivityTestRule.enableJavaScriptOnUiThread(awContents);

        // 1 = kBlockedAll; recorded even when the enforcement feature is disabled.
        try (HistogramWatcher watcher =
                HistogramWatcher.newBuilder().expectIntRecord(POLICY_RESULT_HISTOGRAM, 1).build()) {
            Assert.assertEquals(
                    1,
                    loadWithPermissionsPolicy(
                            awContents,
                            helper,
                            "/BlockedByPolicyDisabled",
                            "camera=(), microphone=()",
                            "{audio: true, video: true}",
                            "deny"));
        }
    }
}
