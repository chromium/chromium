// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.net.impl;

import static com.google.common.truth.Truth.assertThat;

import static org.chromium.net.CronetTestUtil.assertIsQuic;
import static org.chromium.net.truth.UrlResponseInfoSubject.assertThat;

import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.filters.SmallTest;

import org.json.JSONObject;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.util.DoNotBatch;
import org.chromium.net.CronetEngine;
import org.chromium.net.CronetTestFramework.CronetImplementation;
import org.chromium.net.CronetTestRule;
import org.chromium.net.CronetTestRule.IgnoreFor;
import org.chromium.net.CronetTestUtil;
import org.chromium.net.ExperimentalCronetEngine;
import org.chromium.net.NetworkException;
import org.chromium.net.QuicTestServer;
import org.chromium.net.TestUrlRequestCallback;
import org.chromium.net.UrlRequest;

import java.util.Map;

/**
 * Tests allowing QUIC connections for certificates chained to local trust anchors (standard
 * certificate verification still runs; only the extra known-root requirement is skipped).
 */
@DoNotBatch(reason = "crbug.com/1459563")
@RunWith(AndroidJUnit4.class)
@IgnoreFor(
        implementations = {CronetImplementation.FALLBACK, CronetImplementation.AOSP_PLATFORM},
        reason =
                "FALLBACK: doesn't support QUIC. "
                        + "AOSP_PLATFORM: in-process test overrides don't apply to the"
                        + " bootclasspath HttpEngine implementation, and the emulator image"
                        + " doesn't have this code yet.")
public class QuicLocalTrustAnchorsTest {
    @Rule public final CronetTestRule mTestRule = CronetTestRule.withManualEngineStartup();

    @Before
    public void setUp() throws Exception {
        CronetLibraryLoader.switchToTestLibrary();
        CronetLibraryLoader.loadLibrary();
        QuicTestServer.startQuicTestServer(mTestRule.getTestFramework().getContext());
    }

    @After
    public void tearDown() throws Exception {
        QuicTestServer.shutdownQuicTestServer();
        DebugFlags.resetForTesting();
    }

    @Test
    @SmallTest
    public void testAllowQuicForLocalTrustAnchors() throws Exception {
        String quicURL = QuicTestServer.getServerURL() + "/simple.txt";

        // 1. Verify it fails without the debug flag.
        {
            try (var buildOverride =
                            new AndroidOsBuild.WithOverrideForTesting(
                                    new AndroidOsBuild("userdebug"));
                    var systemProperties =
                            new AndroidOsSystemProperties.WithOverridesForTesting(Map.of())) {
                ExperimentalCronetEngine.Builder builder =
                        (ExperimentalCronetEngine.Builder)
                                new NativeCronetProvider(mTestRule.getTestFramework().getContext())
                                        .createBuilder();
                builder.enableQuic(true);
                builder.addQuicHint(
                        QuicTestServer.getServerHost(),
                        QuicTestServer.getServerPort(),
                        QuicTestServer.getServerPort());
                // Do NOT set mock cert verifier.

                JSONObject hostResolverParams = CronetTestUtil.generateHostResolverRules();
                JSONObject experimentalOptions =
                        new JSONObject().put("HostResolverRules", hostResolverParams);
                builder.setExperimentalOptions(experimentalOptions.toString());

                CronetEngine cronetEngine = builder.build();
                TestUrlRequestCallback callback = new TestUrlRequestCallback();
                UrlRequest.Builder requestBuilder =
                        cronetEngine.newUrlRequestBuilder(
                                quicURL, callback, callback.getExecutor());
                requestBuilder.build().start();
                callback.blockForDone();

                // It should fail.
                assertThat(callback.mOnErrorCalled).isTrue();
                assertThat(callback.mError).isInstanceOf(NetworkException.class);
                cronetEngine.shutdown();
            }
        }

        DebugFlags.resetForTesting();

        // 2. Verify it succeeds with the debug flag on a debuggable build/app.
        try (var buildOverride =
                        new AndroidOsBuild.WithOverrideForTesting(new AndroidOsBuild("userdebug"));
                var systemProperties =
                        new AndroidOsSystemProperties.WithOverridesForTesting(
                                Map.of(
                                        DebugFlags
                                                .ALLOW_QUIC_FOR_LOCAL_TRUST_ANCHORS_SYSTEM_PROPERTY_KEY,
                                        "1"))) {
            ExperimentalCronetEngine.Builder builder =
                    (ExperimentalCronetEngine.Builder)
                            new NativeCronetProvider(mTestRule.getTestFramework().getContext())
                                    .createBuilder();
            builder.enableQuic(true);
            builder.addQuicHint(
                    QuicTestServer.getServerHost(),
                    QuicTestServer.getServerPort(),
                    QuicTestServer.getServerPort());
            // Do NOT set mock cert verifier.

            JSONObject hostResolverParams = CronetTestUtil.generateHostResolverRules();
            JSONObject experimentalOptions =
                    new JSONObject().put("HostResolverRules", hostResolverParams);
            builder.setExperimentalOptions(experimentalOptions.toString());

            CronetEngine cronetEngine = builder.build();
            TestUrlRequestCallback callback = new TestUrlRequestCallback();
            UrlRequest.Builder requestBuilder =
                    cronetEngine.newUrlRequestBuilder(quicURL, callback, callback.getExecutor());
            requestBuilder.build().start();
            callback.blockForDone();

            // It should succeed.
            assertThat(callback.mOnErrorCalled).isFalse();
            assertThat(callback.getResponseInfoWithChecks()).hasHttpStatusCodeThat().isEqualTo(200);
            assertIsQuic(callback.getResponseInfoWithChecks());
            cronetEngine.shutdown();
        }
    }
}
