// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.test;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import static org.chromium.android_webview.test.OnlyRunIn.ProcessMode.MULTI_PROCESS;

import androidx.test.filters.MediumTest;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.junit.runners.Parameterized;
import org.junit.runners.Parameterized.UseParametersRunnerFactory;

import org.chromium.android_webview.AwBrowserContext;
import org.chromium.android_webview.AwContents;
import org.chromium.android_webview.test.util.MemoryMetricsLoggerUtilsJni;
import org.chromium.base.ChildBindingState;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.content_public.browser.test.util.ChildProcessUtils;
import org.chromium.content_public.browser.test.util.RenderProcessHostUtils;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.net.test.util.TestWebServer;

import java.util.ArrayList;
import java.util.List;
import java.util.Set;

@RunWith(Parameterized.class)
@UseParametersRunnerFactory(AwJUnit4ClassRunnerWithParameters.Factory.class)
@DoNotBatch(reason = "Tests focus on manipulation of global profile state")
public class SpareRendererTest extends AwParameterizedTest {
    @Rule public MultiProfileTestRule mRule;

    private final TestAwContentsClient mContentsClient;

    public SpareRendererTest(AwSettingsMutation param) {
        this.mRule = new MultiProfileTestRule(param.getMutation());
        this.mContentsClient = mRule.getContentsClient();
    }

    @Test
    @MediumTest
    @OnlyRunIn(MULTI_PROCESS)
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add({"enable-features=CreateSpareRendererForDefaultProfile"})
    public void testSpareProcessUsed() throws Throwable {
        mRule.startBrowserProcess();
        assertEquals(0, RenderProcessHostUtils.getCurrentRenderProcessCount());
        assertEquals(1, RenderProcessHostUtils.getSpareRenderProcessHostCount());

        final AwContents firstAwContents = mRule.createAwContents();
        try (TestWebServer webServer = TestWebServer.start()) {
            String path = "/test.html";
            String responseStr =
                    "<html><head><title>TEST!</title></head><body>HELLO!</body></html>";
            String url = webServer.setResponse(path, responseStr, new ArrayList<>());
            mRule.loadUrlSync(firstAwContents, mContentsClient.getOnPageFinishedHelper(), url);
            assertEquals(1, RenderProcessHostUtils.getCurrentRenderProcessCount());
            assertEquals(0, RenderProcessHostUtils.getSpareRenderProcessHostCount());
        }
    }

    @Test
    @MediumTest
    @OnlyRunIn(MULTI_PROCESS)
    @Feature({"AndroidWebView"})
    public void testProcessCountLimit() throws Throwable {
        mRule.startBrowserProcess();
        final AwContents firstAwContents = mRule.createAwContents();
        try (TestWebServer webServer = TestWebServer.start()) {
            String path = "/test.html";
            String responseStr =
                    "<html><head><title>TEST!</title></head><body>HELLO!</body></html>";
            String url = webServer.setResponse(path, responseStr, new ArrayList<>());
            mRule.loadUrlSync(firstAwContents, mContentsClient.getOnPageFinishedHelper(), url);
            assertEquals(1, RenderProcessHostUtils.getCurrentRenderProcessCount());
            assertEquals(0, RenderProcessHostUtils.getSpareRenderProcessHostCount());

            // The call should not start a new process as we are limited to one renderer per browser
            // context unless opted into more site isolation.
            ThreadUtils.runOnUiThreadBlocking(
                    () -> AwBrowserContext.getDefault().warmUpSpareRenderer());
            assertEquals(1, RenderProcessHostUtils.getCurrentRenderProcessCount());
            assertEquals(0, RenderProcessHostUtils.getSpareRenderProcessHostCount());
        }
    }

    private static void warmUpSpareRenderer(AwBrowserContext profile) {
        ThreadUtils.runOnUiThreadBlocking(profile::warmUpSpareRenderer);
    }

    private void loadInNewWebView(AwBrowserContext profile, String url) throws Throwable {
        mRule.loadUrlSync(
                mRule.createAwContents(profile), mContentsClient.getOnPageFinishedHelper(), url);
    }

    // Loads a page from each of the two hosts in turn, with isolated.test as the only isolated
    // site, and checks that a spare renderer can be warmed up before each of the two loads.
    private void doTestWarmUpSpareWithIsolatedSites(String firstHost, String secondHost)
            throws Throwable {
        mRule.startBrowserProcess();
        AwBrowserContext profile = AwBrowserContext.getDefault();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        profile.configureSiteIsolationPolicy(
                                /* enablePartialSiteIsolation= */ false,
                                Set.of("http://isolated.test")));
        try (TestWebServer webServer = TestWebServer.start()) {
            webServer.setServerHost("isolated.test");
            String url = webServer.setResponse("/test.html", "<html></html>", new ArrayList<>());
            for (String host : List.of(firstHost, secondHost)) {
                warmUpSpareRenderer(profile);
                assertEquals(1, RenderProcessHostUtils.getSpareRenderProcessHostCount());
                loadInNewWebView(profile, url.replace("isolated.test", host));
                assertEquals(0, RenderProcessHostUtils.getSpareRenderProcessHostCount());
            }
            assertEquals(2, RenderProcessHostUtils.getCurrentRenderProcessCount());

            // Each of the two shards has a renderer now.
            warmUpSpareRenderer(profile);
            assertEquals(0, RenderProcessHostUtils.getSpareRenderProcessHostCount());
        }
    }

    @Test
    @MediumTest
    @OnlyRunIn(MULTI_PROCESS)
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add({
        ContentSwitches.HOST_RESOLVER_RULES + "=MAP * 127.0.0.1",
        "enable-features=WebViewRendererProcessLimitPerShard",
        "disable-features=CreateSpareRendererForDefaultProfile"
    })
    public void testWarmUpSpareWithIsolatedSites() throws Throwable {
        doTestWarmUpSpareWithIsolatedSites("isolated.test", "unisolated.test");
    }

    @Test
    @MediumTest
    @OnlyRunIn(MULTI_PROCESS)
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add({
        ContentSwitches.HOST_RESOLVER_RULES + "=MAP * 127.0.0.1",
        "enable-features=WebViewRendererProcessLimitPerShard",
        "disable-features=CreateSpareRendererForDefaultProfile"
    })
    public void testWarmUpSpareWithIsolatedSites_unisolatedFirst() throws Throwable {
        doTestWarmUpSpareWithIsolatedSites("unisolated.test", "isolated.test");
    }

    // Tests that a new WebView, which gets a renderer when it is created, moves to the renderer of
    // the isolated sites when it loads one of them. This disables
    // WebViewInitRendererDuringWebContentsCreation, which would start a renderer for the second
    // WebView that it then doesn't use, and WebViewReuseIsolatedSiteRenderer so this exercises the
    // //content per-shard limit path.
    @Test
    @MediumTest
    @OnlyRunIn(MULTI_PROCESS)
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add({
        ContentSwitches.HOST_RESOLVER_RULES + "=MAP * 127.0.0.1",
        "enable-features=WebViewRendererProcessLimitPerShard",
        "disable-features=CreateSpareRendererForDefaultProfile,"
                + "WebViewInitRendererDuringWebContentsCreation,"
                + "WebViewReuseIsolatedSiteRenderer"
    })
    public void testNewWebViewReusesRendererOfIsolatedSites() throws Throwable {
        mRule.startBrowserProcess();
        AwBrowserContext profile = AwBrowserContext.getDefault();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        profile.configureSiteIsolationPolicy(
                                /* enablePartialSiteIsolation= */ false,
                                Set.of("http://isolated.test")));
        try (TestWebServer webServer = TestWebServer.start()) {
            webServer.setServerHost("isolated.test");
            String url = webServer.setResponse("/test.html", "<html></html>", new ArrayList<>());
            loadInNewWebView(profile, url);
            loadInNewWebView(profile, url);
            assertEquals(1, RenderProcessHostUtils.getCurrentRenderProcessCount());

            // The next WebView takes the spare when it is created, and leaves it when it loads an
            // isolated site. The WebView after that uses it for another site.
            warmUpSpareRenderer(profile);
            assertEquals(1, RenderProcessHostUtils.getSpareRenderProcessHostCount());
            loadInNewWebView(profile, url);
            assertEquals(2, RenderProcessHostUtils.getCurrentRenderProcessCount());
            loadInNewWebView(profile, url.replace("isolated.test", "unisolated.test"));
            assertEquals(2, RenderProcessHostUtils.getCurrentRenderProcessCount());
        }
    }

    @Test
    @MediumTest
    @OnlyRunIn(MULTI_PROCESS)
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add({
        "enable-features=WebViewRendererProcessLimitPerShard",
        "disable-features=CreateSpareRendererForDefaultProfile"
    })
    public void testProcessCountLimitIsPerProfile() throws Throwable {
        mRule.startBrowserProcess();
        AwBrowserContext defaultProfile = AwBrowserContext.getDefault();
        try (TestWebServer webServer = TestWebServer.start()) {
            String url = webServer.setResponse("/test.html", "<html></html>", new ArrayList<>());

            // A profile without isolated sites is limited to one renderer.
            loadInNewWebView(defaultProfile, url);
            warmUpSpareRenderer(defaultProfile);
            assertEquals(0, RenderProcessHostUtils.getSpareRenderProcessHostCount());
            loadInNewWebView(defaultProfile, url);
            assertEquals(1, RenderProcessHostUtils.getCurrentRenderProcessCount());

            // Another profile can still have a renderer of its own.
            AwBrowserContext otherProfile = mRule.getProfileSync("other", true);
            warmUpSpareRenderer(otherProfile);
            assertEquals(1, RenderProcessHostUtils.getSpareRenderProcessHostCount());
            loadInNewWebView(otherProfile, url);
            assertEquals(2, RenderProcessHostUtils.getCurrentRenderProcessCount());
        }
    }

    @Test
    @MediumTest
    @OnlyRunIn(MULTI_PROCESS)
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add({"enable-features=CreateSpareRendererForDefaultProfile"})
    public void testProcessBindingState() throws Throwable {
        mRule.startBrowserProcess();
        assertEquals(0, RenderProcessHostUtils.getCurrentRenderProcessCount());
        assertEquals(1, RenderProcessHostUtils.getSpareRenderProcessHostCount());

        // The renderer process is started asynchronously. We need to wait until the process is
        // ready to check the binding state.
        AwActivityTestRule.pollInstrumentationThread(
                () -> RenderProcessHostUtils.isSpareRenderReady());

        // The binding state is recalculated multiple times after the renderer is launched. Wait
        // for one second for the binding state to settle down.
        Thread.sleep(1100);
        assertEquals(ChildBindingState.WAIVED, RenderProcessHostUtils.getSpareRenderBindingState());

        // The spare renderer has never hosted a WebView, so its memory should be attributed to
        // the SpareNeverUsed state.
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectAnyRecord("Memory.Renderer.PrivateMemoryFootprint.SpareNeverUsed")
                        .expectNoRecords("Memory.Renderer.PrivateMemoryFootprint.Active")
                        .expectNoRecords("Memory.Renderer.PrivateMemoryFootprint.SpareKeptAlive")
                        .expectNoRecords("Memory.Renderer.PrivateMemoryFootprint.Unknown")
                        .build();
        assertTrue(MemoryMetricsLoggerUtilsJni.get().forceRecordHistograms());
        histogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    @OnlyRunIn(MULTI_PROCESS)
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add({"enable-features=CreateSpareRendererForDefaultProfile"})
    public void testChildConnectionUsedBySpareRenderer() throws Throwable {
        // startBrowserProcess() pre-warms a child connection early on and later initializes the
        // default profile. Default profile initialization now triggers a spare renderer, which is
        // expected to reuse that pre-warmed connection, resulting in a single connected child
        // service overall.
        mRule.startBrowserProcess();
        assertEquals(1, ChildProcessUtils.getConnectedSandboxedServicesCount());
    }
}
