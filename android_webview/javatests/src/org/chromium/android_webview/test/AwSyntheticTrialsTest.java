// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.test;

import static org.chromium.android_webview.test.OnlyRunIn.ProcessMode.EITHER_PROCESS;

import android.os.Bundle;
import android.os.Handler;
import android.os.HandlerThread;
import android.util.Base64;

import androidx.test.filters.MediumTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.After;
import org.junit.Assert;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.android_webview.AwBrowserContextStore;
import org.chromium.android_webview.AwContents;
import org.chromium.android_webview.AwContentsStatics;
import org.chromium.android_webview.AwPrefetchCallback;
import org.chromium.android_webview.AwPrefetchManager;
import org.chromium.android_webview.AwPrefetchParameters;
import org.chromium.android_webview.common.PlatformServiceBridge;
import org.chromium.android_webview.metrics.AndroidXSyntheticTrials;
import org.chromium.android_webview.metrics.AwMetricsServiceClient;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.components.metrics.ChromeUserMetricsExtensionProtos.ChromeUserMetricsExtension;
import org.chromium.components.metrics.SystemProfileProtos.SystemProfileProto;
import org.chromium.components.variations.ClientVariationsOuterClass.ClientVariations;
import org.chromium.components.variations.VariationsSwitches;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.net.test.ServerCertificate;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.HashSet;
import java.util.Objects;
import java.util.Set;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;
import java.util.function.Consumer;

/**
 * Integration tests for WebView synthetic trials registration via {@link AwMetricsServiceClient}.
 */
@RunWith(AwJUnit4ClassRunner.class)
@OnlyRunIn(EITHER_PROCESS)
@DoNotBatch(reason = "Tests depend on fresh pre-startup and MetricsService initialization state.")
public class AwSyntheticTrialsTest {
    public static final class FakeVariationsIdBuffer {
        private static final Object sLock = new Object();

        // Exactly one of sBufferedIds and sConsumer will be null at a time.
        // (Besides for the simple switchover which happens under lock.)
        private static Set<Integer> sBufferedIds = new HashSet<>();
        private static Consumer<Integer> sConsumer;

        public static void add(int id) {
            Consumer<Integer> consumer;
            synchronized (sLock) {
                if (sBufferedIds != null) {
                    sBufferedIds.add(id);
                }
                consumer = sConsumer;
            }
            if (consumer != null) {
                consumer.accept(id);
            }
        }

        @SuppressWarnings("unused") // Invoked reflectively by AndroidXSyntheticTrials.
        public static void setConsumer(Consumer<Integer> consumer) {
            Objects.requireNonNull(consumer);
            Set<Integer> bufferedIds;
            synchronized (sLock) {
                sConsumer = consumer;
                bufferedIds = sBufferedIds;
                sBufferedIds = null;
            }
            if (bufferedIds != null) {
                for (Integer id : bufferedIds) {
                    consumer.accept(id);
                }
            }
        }

        static boolean hasConsumer() {
            synchronized (sLock) {
                return sConsumer != null;
            }
        }

        static void reset() {
            synchronized (sLock) {
                sConsumer = null;
                sBufferedIds = new HashSet<>();
            }
        }
    }

    // Long enough for synchronous about:blank loads to finish before the upload timer closes the
    // currently open metrics log, avoiding an extra intermediate log from onPageFinished.
    private static final long UPLOAD_INTERVAL_MS = 100;

    @Rule
    public AwActivityTestRule mRule =
            new AwActivityTestRule() {
                @Override
                public boolean needsBrowserProcessStarted() {
                    return false;
                }
            };

    private MetricsTestPlatformServiceBridge mPlatformServiceBridge;
    private TestAwContentsClient mContentsClient;
    private AwContents mAwContents;
    private AwEmbeddedTestServer mHttpsTestServer;

    @After
    public void tearDown() {
        FakeVariationsIdBuffer.reset();
        if (mHttpsTestServer != null) {
            mHttpsTestServer.stopAndDestroyServer();
            mHttpsTestServer = null;
        }
    }

    private void prepareDeferredMetricsBridge() {
        mPlatformServiceBridge = new MetricsTestPlatformServiceBridge();
        mPlatformServiceBridge.deferMetricsConsent();
        PlatformServiceBridge.injectInstance(mPlatformServiceBridge);
    }

    private void startBrowserProcessAndMetrics() {
        mRule.startBrowserProcess();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AwMetricsServiceClient.setFastStartupForTesting(true);
                    AwMetricsServiceClient.setUploadIntervalForTesting(UPLOAD_INTERVAL_MS);
                    mPlatformServiceBridge.grantDeferredMetricsConsent();
                });

        mContentsClient = new TestAwContentsClient();
        AwTestContainerView containerView =
                mRule.createAwTestContainerViewOnMainSync(mContentsClient);
        mAwContents = containerView.getAwContents();
    }

    /**
     * Loads {@code about:blank} and waits for the next periodic metrics log.
     *
     * <p>Unlike {@link MetricsTestPlatformServiceBridge#waitForNextMetricsLog()} alone for the
     * first log, subsequent periodic logs are suppressed while {@code MetricsService} tracks {@code
     * idle_since_last_transmission_}. Loading {@code about:blank} triggers {@code
     * AwMetricsServiceClient::OnDidStartLoading()} -> {@code
     * MetricsService::OnApplicationNotIdle()}, marking the app active so the upload scheduler emits
     * the next log.
     */
    private ChromeUserMetricsExtension triggerAndWaitForNextMetricsLog() throws Throwable {
        mRule.loadUrlSync(mAwContents, mContentsClient.getOnPageFinishedHelper(), "about:blank");
        return mPlatformServiceBridge.waitForNextMetricsLog();
    }

    private static int hashFieldTrialName(String name) throws Exception {
        byte[] digest =
                MessageDigest.getInstance("SHA-1").digest(name.getBytes(StandardCharsets.UTF_8));
        return ByteBuffer.wrap(digest, 0, 4).order(ByteOrder.LITTLE_ENDIAN).getInt();
    }

    private static boolean hasFieldTrial(
            ChromeUserMetricsExtension log, String trialName, String groupName) throws Exception {
        int expectedNameId = hashFieldTrialName(trialName);
        int expectedGroupId = hashFieldTrialName(groupName);
        for (SystemProfileProto.FieldTrial trial : log.getSystemProfile().getFieldTrialList()) {
            if (trial.getNameId() == expectedNameId && trial.getGroupId() == expectedGroupId) {
                return true;
            }
        }
        return false;
    }

    private static void flushUiThread() {
        ThreadUtils.runOnUiThreadBlocking(() -> {});
    }

    private static void runPrefetchAndWaitForCompletion(
            AwPrefetchManager prefetchManager, String url, AwPrefetchParameters prefetchParameters)
            throws Exception {
        CallbackHelper done = new CallbackHelper();
        AtomicInteger statusCode = new AtomicInteger(-1);
        AtomicReference<Throwable> errorRef = new AtomicReference<>();

        AwPrefetchCallback callback =
                new AwPrefetchCallback() {
                    @Override
                    public void onStatusUpdated(int code, Bundle extras) {
                        statusCode.set(code);
                        done.notifyCalled();
                    }

                    @Override
                    public void onError(Throwable e) {
                        errorRef.set(e);
                        done.notifyCalled();
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        prefetchManager.startPrefetchRequest(
                                url, prefetchParameters, callback, Runnable::run));
        done.waitForOnly();
        if (errorRef.get() != null) {
            throw new AssertionError("Prefetch failed unexpectedly", errorRef.get());
        }
        Assert.assertEquals(
                AwPrefetchCallback.StatusCode.PREFETCH_RESPONSE_COMPLETED, statusCode.get());
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add({
        "enable-features=WebViewSyntheticTrialsApi:apply_at_startup/true,"
                + "ExternalExperimentAllowlist:100/StudyUi%2CGroupUi1"
                + "/101/StudyLooper%2CGroupLooper"
                + "/102/StudyPlain%2CGroupPlain"
                + "/103/StudyPlain2%2CGroupPlain2"
    })
    public void testPreStartupIncludedInFirstLog() throws Throwable {
        prepareDeferredMetricsBridge();

        HistogramWatcher consumedWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecordTimes("Android.WebView.ConsumedVariationsId", true, 6)
                        .build();

        // 1. UI thread before startup.
        ThreadUtils.runOnUiThreadBlocking(
                () -> AwMetricsServiceClient.addPreStartupVariationsId(100));

        // 2. Background thread with a Looper (plus repeated ID).
        HandlerThread handlerThread = new HandlerThread("AwSyntheticTrialsLooperThread");
        handlerThread.start();
        try {
            CallbackHelper looperDone = new CallbackHelper();
            new Handler(handlerThread.getLooper())
                    .post(
                            () -> {
                                AwMetricsServiceClient.addPreStartupVariationsId(101);
                                AwMetricsServiceClient.addPreStartupVariationsId(100);
                                looperDone.notifyCalled();
                            });
            looperDone.waitForOnly();
        } finally {
            handlerThread.quitSafely();
            handlerThread.join();
        }

        // 3. Background thread without a Looper (plus unknown and additional IDs).
        Thread plainThread =
                new Thread(
                        () -> {
                            AwMetricsServiceClient.addPreStartupVariationsId(102);
                            AwMetricsServiceClient.addPreStartupVariationsId(999);
                            AwMetricsServiceClient.addPreStartupVariationsId(103);
                        });
        plainThread.start();
        plainThread.join();

        startBrowserProcessAndMetrics();
        consumedWatcher.assertExpected();

        ChromeUserMetricsExtension firstLog = mPlatformServiceBridge.waitForNextMetricsLog();
        Assert.assertTrue(hasFieldTrial(firstLog, "StudyUi", "GroupUi1"));
        Assert.assertTrue(hasFieldTrial(firstLog, "StudyLooper", "GroupLooper"));
        Assert.assertTrue(hasFieldTrial(firstLog, "StudyPlain", "GroupPlain"));
        Assert.assertTrue(hasFieldTrial(firstLog, "StudyPlain2", "GroupPlain2"));
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add({
        "enable-features=WebViewSyntheticTrialsApi:apply_at_startup/true,"
                + "ExternalExperimentAllowlist:100/StudyPre%2CGroupPre"
                + "/200/StudyPost%2CGroupPost"
    })
    public void testPostStartupIgnored() throws Throwable {
        prepareDeferredMetricsBridge();

        HistogramWatcher preStartupWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.WebView.ConsumedVariationsId", true);
        AwMetricsServiceClient.addPreStartupVariationsId(100);
        startBrowserProcessAndMetrics();
        preStartupWatcher.assertExpected();

        ChromeUserMetricsExtension firstLog = mPlatformServiceBridge.waitForNextMetricsLog();
        Assert.assertTrue(hasFieldTrial(firstLog, "StudyPre", "GroupPre"));
        Assert.assertFalse(hasFieldTrial(firstLog, "StudyPost", "GroupPost"));

        // Post-startup registrations must be ignored across both open and subsequent logs and emit
        // false.
        HistogramWatcher postStartupWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.WebView.ConsumedVariationsId", false);
        AwMetricsServiceClient.addPreStartupVariationsId(200);
        postStartupWatcher.assertExpected();
        flushUiThread();

        ChromeUserMetricsExtension openLog = triggerAndWaitForNextMetricsLog();
        Assert.assertTrue(hasFieldTrial(openLog, "StudyPre", "GroupPre"));
        Assert.assertFalse(hasFieldTrial(openLog, "StudyPost", "GroupPost"));

        ChromeUserMetricsExtension nextLog = triggerAndWaitForNextMetricsLog();
        Assert.assertTrue(hasFieldTrial(nextLog, "StudyPre", "GroupPre"));
        Assert.assertFalse(hasFieldTrial(nextLog, "StudyPost", "GroupPost"));
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add({
        "disable-features=WebViewSyntheticTrialsApi",
        "enable-features=ExternalExperimentAllowlist:100/StudyPre%2CGroupPre"
    })
    public void testKillSwitchDisablesRegistration() throws Throwable {
        prepareDeferredMetricsBridge();
        AwMetricsServiceClient.addPreStartupVariationsId(100);
        startBrowserProcessAndMetrics();

        ChromeUserMetricsExtension firstLog = mPlatformServiceBridge.waitForNextMetricsLog();
        Assert.assertFalse(hasFieldTrial(firstLog, "StudyPre", "GroupPre"));

        ChromeUserMetricsExtension secondLog = triggerAndWaitForNextMetricsLog();
        Assert.assertFalse(hasFieldTrial(secondLog, "StudyPre", "GroupPre"));
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add({
        "enable-features=ExternalExperimentAllowlist:100/StudyBlocked%2CGroupBlocked"
    })
    public void testApplyAtStartupDisabledByDefaultConsumesButDoesNotApply() throws Throwable {
        prepareDeferredMetricsBridge();

        HistogramWatcher consumedWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.WebView.ConsumedVariationsId", true);
        AwMetricsServiceClient.addPreStartupVariationsId(100);
        startBrowserProcessAndMetrics();
        consumedWatcher.assertExpected();

        ChromeUserMetricsExtension firstLog = mPlatformServiceBridge.waitForNextMetricsLog();
        Assert.assertFalse(hasFieldTrial(firstLog, "StudyBlocked", "GroupBlocked"));

        ChromeUserMetricsExtension secondLog = triggerAndWaitForNextMetricsLog();
        Assert.assertFalse(hasFieldTrial(secondLog, "StudyBlocked", "GroupBlocked"));
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add({
        ContentSwitches.HOST_RESOLVER_RULES + "=MAP * 127.0.0.1",
        "enable-features=WebViewSyntheticTrialsApi:apply_at_startup/true,"
                + "ExternalExperimentAllowlist:100/StudyApi%2CGroupApi"
                + "/300/StudyPrefetch%2CGroupPrefetch"
    })
    public void testCoexistsWithPrefetch() throws Throwable {
        prepareDeferredMetricsBridge();
        AwMetricsServiceClient.addPreStartupVariationsId(100);
        startBrowserProcessAndMetrics();

        ChromeUserMetricsExtension firstLog = mPlatformServiceBridge.waitForNextMetricsLog();
        Assert.assertTrue(hasFieldTrial(firstLog, "StudyApi", "GroupApi"));

        mHttpsTestServer =
                AwEmbeddedTestServer.createAndStartHTTPSServer(
                        InstrumentationRegistry.getInstrumentation().getContext(),
                        ServerCertificate.CERT_TEST_NAMES);
        String urlWithId =
                mHttpsTestServer.getURLWithHostName(
                        "a.test", "/android_webview/test/data/hello_world.html");
        String urlWithoutId =
                mHttpsTestServer.getURLWithHostName(
                        "a.test", "/android_webview/test/data/hello_world.html?no_id=1");

        AwPrefetchManager prefetchManager =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                AwBrowserContextStore.getNamedContext("TestContext", true)
                                        .getPrefetchManager());

        // Prefetch with variations ID 300 uses kNextLog, so rotate past the log that was already
        // open during prefetch and inspect the subsequent log.
        runPrefetchAndWaitForCompletion(
                prefetchManager, urlWithId, new AwPrefetchParameters(null, null, true, 300));
        ChromeUserMetricsExtension prePrefetchLog = triggerAndWaitForNextMetricsLog();
        Assert.assertTrue(hasFieldTrial(prePrefetchLog, "StudyApi", "GroupApi"));
        ChromeUserMetricsExtension logWithPrefetch = triggerAndWaitForNextMetricsLog();
        Assert.assertTrue(hasFieldTrial(logWithPrefetch, "StudyApi", "GroupApi"));
        Assert.assertTrue(hasFieldTrial(logWithPrefetch, "StudyPrefetch", "GroupPrefetch"));

        // Prefetch without variations ID clears Prefetch 300, but API ID 100 must persist.
        runPrefetchAndWaitForCompletion(
                prefetchManager, urlWithoutId, new AwPrefetchParameters(null, null, true, null));
        ChromeUserMetricsExtension logAfterPrefetchCleared = triggerAndWaitForNextMetricsLog();
        Assert.assertTrue(hasFieldTrial(logAfterPrefetchCleared, "StudyApi", "GroupApi"));
        Assert.assertFalse(
                hasFieldTrial(logAfterPrefetchCleared, "StudyPrefetch", "GroupPrefetch"));
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add({
        // Keep X-Client-Data (getVariationsHeader()) hermetic by preventing unrelated test
        // variation IDs from fieldtrial_testing_config.json from populating or colliding with
        // test assertions.
        VariationsSwitches.DISABLE_FIELD_TRIAL_TESTING_CONFIG,
        "enable-features=WebViewSyntheticTrialsApi:apply_at_startup/true,"
                + "ExternalExperimentAllowlist:100/StudyPre%2CGroupPre"
    })
    public void testDoesNotLeakToVariationsHeader() throws Throwable {
        prepareDeferredMetricsBridge();
        AwMetricsServiceClient.addPreStartupVariationsId(100);
        startBrowserProcessAndMetrics();

        ChromeUserMetricsExtension firstLog = mPlatformServiceBridge.waitForNextMetricsLog();
        Assert.assertTrue(hasFieldTrial(firstLog, "StudyPre", "GroupPre"));

        String header = ThreadUtils.runOnUiThreadBlocking(AwContentsStatics::getVariationsHeader);
        Assert.assertFalse(header.isEmpty());
        byte[] decoded = Base64.decode(header, Base64.DEFAULT);
        ClientVariations clientVariations = ClientVariations.parseFrom(decoded);
        // 3393823 is the forced WebView variation ID added by
        // AwBrowserMainParts::RegisterSyntheticTrials().
        Assert.assertTrue(clientVariations.getVariationIdList().contains(3393823));
        Assert.assertFalse(clientVariations.getVariationIdList().contains(100));
        Assert.assertFalse(clientVariations.getTriggerVariationIdList().contains(100));
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add({
        "enable-features=WebViewSyntheticTrialsApi:apply_at_startup/true,"
                + "ExternalExperimentAllowlist:100/StudyBridgePre%2CGroupBridgePre"
                + "/200/StudyBridgePost%2CGroupBridgePost"
    })
    public void testAndroidXBridgeDrainsPreStartupAndRecordsPostStartup() throws Throwable {
        prepareDeferredMetricsBridge();
        FakeVariationsIdBuffer.reset();
        AndroidXSyntheticTrials.overrideTargetForTesting(FakeVariationsIdBuffer.class.getName());
        FakeVariationsIdBuffer.add(100);

        HistogramWatcher preStartupWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.WebView.ConsumedVariationsId", true);
        startBrowserProcessAndMetrics();
        Assert.assertTrue(FakeVariationsIdBuffer.hasConsumer());
        preStartupWatcher.assertExpected();

        ChromeUserMetricsExtension firstLog = mPlatformServiceBridge.waitForNextMetricsLog();
        Assert.assertTrue(hasFieldTrial(firstLog, "StudyBridgePre", "GroupBridgePre"));
        Assert.assertFalse(hasFieldTrial(firstLog, "StudyBridgePost", "GroupBridgePost"));

        HistogramWatcher postStartupWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.WebView.ConsumedVariationsId", false);
        FakeVariationsIdBuffer.add(200);
        postStartupWatcher.assertExpected();
        flushUiThread();

        ChromeUserMetricsExtension secondLog = triggerAndWaitForNextMetricsLog();
        Assert.assertTrue(hasFieldTrial(secondLog, "StudyBridgePre", "GroupBridgePre"));
        Assert.assertFalse(hasFieldTrial(secondLog, "StudyBridgePost", "GroupBridgePost"));
    }

    @Test
    @MediumTest
    @Feature({"AndroidWebView"})
    @CommandLineFlags.Add({
        "disable-features=WebViewSyntheticTrialsApi",
        "enable-features=ExternalExperimentAllowlist:100/StudyBridgePre%2CGroupBridgePre"
    })
    public void testKillSwitchSkipsAndroidXBridge() throws Throwable {
        prepareDeferredMetricsBridge();
        FakeVariationsIdBuffer.reset();
        AndroidXSyntheticTrials.overrideTargetForTesting(FakeVariationsIdBuffer.class.getName());

        HistogramWatcher noConsumedWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.WebView.ConsumedVariationsId")
                        .build();
        FakeVariationsIdBuffer.add(100);
        startBrowserProcessAndMetrics();
        Assert.assertFalse(FakeVariationsIdBuffer.hasConsumer());

        FakeVariationsIdBuffer.add(200);
        noConsumedWatcher.assertExpected();

        ChromeUserMetricsExtension firstLog = mPlatformServiceBridge.waitForNextMetricsLog();
        Assert.assertFalse(hasFieldTrial(firstLog, "StudyBridgePre", "GroupBridgePre"));

        ChromeUserMetricsExtension secondLog = triggerAndWaitForNextMetricsLog();
        Assert.assertFalse(hasFieldTrial(secondLog, "StudyBridgePre", "GroupBridgePre"));
    }
}
