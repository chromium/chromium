// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.net.impl;

import static com.google.common.truth.Truth.assertThat;

import android.content.Context;
import android.content.ContextWrapper;
import android.content.pm.ApplicationInfo;

import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.filters.SmallTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.util.Batch;
import org.chromium.net.ContextInterceptor;
import org.chromium.net.CronetTestFramework;
import org.chromium.net.CronetTestRule;
import org.chromium.net.NetLogCaptureMode;

import java.util.Map;

/** Tests {@link DebugFlags} */
@Batch(Batch.UNIT_TESTS)
@RunWith(AndroidJUnit4.class)
public class DebugFlagsTest {
    @Rule public final CronetTestRule mTestRule = CronetTestRule.withManualEngineStartup();

    private CronetTestFramework mCronetTestFramework;

    @Before
    public void setUp() {
        DebugFlags.resetForTesting();
        mCronetTestFramework = mTestRule.getTestFramework();
    }

    @After
    public void tearDown() {
        DebugFlags.resetForTesting();
    }

    private void setAppDebuggable(boolean debuggable) {
        mCronetTestFramework.interceptContext(
                new ContextInterceptor() {
                    @Override
                    public Context interceptContext(Context context) {
                        return new ContextWrapper(context) {
                            @Override
                            public ApplicationInfo getApplicationInfo() {
                                ApplicationInfo info =
                                        new ApplicationInfo(super.getApplicationInfo());
                                if (debuggable) {
                                    info.flags |= ApplicationInfo.FLAG_DEBUGGABLE;
                                } else {
                                    info.flags &= ~ApplicationInfo.FLAG_DEBUGGABLE;
                                }
                                return info;
                            }
                        };
                    }
                });
    }

    @Test
    @SmallTest
    public void testIsDebuggable_userBuild_notDebuggableApp() {
        setAppDebuggable(false);
        try (var buildOverride =
                new AndroidOsBuild.WithOverrideForTesting(new AndroidOsBuild("user"))) {
            assertThat(DebugFlags.isDebuggable()).isFalse();
        }
    }

    @Test
    @SmallTest
    public void testIsDebuggable_userdebugBuild() {
        setAppDebuggable(false);
        try (var buildOverride =
                new AndroidOsBuild.WithOverrideForTesting(new AndroidOsBuild("userdebug"))) {
            assertThat(DebugFlags.isDebuggable()).isTrue();
        }
    }

    @Test
    @SmallTest
    public void testIsDebuggable_engBuild() {
        setAppDebuggable(false);
        try (var buildOverride =
                new AndroidOsBuild.WithOverrideForTesting(new AndroidOsBuild("eng"))) {
            assertThat(DebugFlags.isDebuggable()).isTrue();
        }
    }

    @Test
    @SmallTest
    public void testIsDebuggable_debuggableApp() {
        setAppDebuggable(true);
        try (var buildOverride =
                new AndroidOsBuild.WithOverrideForTesting(new AndroidOsBuild("user"))) {
            assertThat(DebugFlags.isDebuggable()).isTrue();
        }
    }

    @Test
    @SmallTest
    public void testGetAllowQuicForLocalTrustAnchors_defaultFalse() {
        try (var systemProperties =
                new AndroidOsSystemProperties.WithOverridesForTesting(Map.of())) {
            assertThat(DebugFlags.getAllowQuicForLocalTrustAnchors()).isFalse();
        }
    }

    private boolean getAllowQuicForLocalTrustAnchors(boolean appDebuggable, String propertyValue) {
        DebugFlags.resetForTesting();
        setAppDebuggable(appDebuggable);
        var overrides =
                Map.of(
                        DebugFlags.ALLOW_QUIC_FOR_LOCAL_TRUST_ANCHORS_SYSTEM_PROPERTY_KEY,
                        propertyValue);
        try (var buildOverride =
                        new AndroidOsBuild.WithOverrideForTesting(new AndroidOsBuild("user"));
                var systemProperties =
                        new AndroidOsSystemProperties.WithOverridesForTesting(overrides)) {
            return DebugFlags.getAllowQuicForLocalTrustAnchors();
        }
    }

    @Test
    @SmallTest
    public void testGetAllowQuicForLocalTrustAnchors_enabledOnDebuggableBuild() {
        assertThat(getAllowQuicForLocalTrustAnchors(/* appDebuggable= */ true, "true")).isTrue();
    }

    @Test
    @SmallTest
    public void testGetAllowQuicForLocalTrustAnchors_enabledWithOneOnDebuggableBuild() {
        assertThat(getAllowQuicForLocalTrustAnchors(/* appDebuggable= */ true, "1")).isTrue();
    }

    @Test
    @SmallTest
    public void testGetAllowQuicForLocalTrustAnchors_falseOrInvalidValueReturnsFalse() {
        for (String value : new String[] {"false", "0", "yes", ""}) {
            assertThat(getAllowQuicForLocalTrustAnchors(/* appDebuggable= */ true, value))
                    .isFalse();
        }
    }

    @Test
    @SmallTest
    public void testGetAllowQuicForLocalTrustAnchors_disabledOnNonDebuggableBuild() {
        assertThat(getAllowQuicForLocalTrustAnchors(/* appDebuggable= */ false, "true")).isFalse();
    }

    @Test
    @SmallTest
    public void testGetTraceNetLogCaptureMode_defaultHeavilyRedacted() {
        try (var systemProperties =
                new AndroidOsSystemProperties.WithOverridesForTesting(Map.of())) {
            assertThat(DebugFlags.getTraceNetLogCaptureMode())
                    .isEqualTo(NetLogCaptureMode.HEAVILY_REDACTED);
        }
    }

    @Test
    @SmallTest
    public void testGetTraceNetLogCaptureMode_enabledOnDebuggableBuild() {
        setAppDebuggable(true);
        try (var buildOverride =
                        new AndroidOsBuild.WithOverrideForTesting(new AndroidOsBuild("user"));
                var systemProperties =
                        new AndroidOsSystemProperties.WithOverridesForTesting(
                                Map.of(
                                        DebugFlags.TRACE_NET_LOG_SYSTEM_PROPERTY_KEY,
                                        "everything"))) {
            assertThat(DebugFlags.getTraceNetLogCaptureMode())
                    .isEqualTo(NetLogCaptureMode.EVERYTHING);
        }
    }

    @Test
    @SmallTest
    public void testGetTraceNetLogCaptureMode_disabledOnNonDebuggableBuild() {
        setAppDebuggable(false);
        try (var buildOverride =
                        new AndroidOsBuild.WithOverrideForTesting(new AndroidOsBuild("user"));
                var systemProperties =
                        new AndroidOsSystemProperties.WithOverridesForTesting(
                                Map.of(
                                        DebugFlags.TRACE_NET_LOG_SYSTEM_PROPERTY_KEY,
                                        "everything"))) {
            assertThat(DebugFlags.getTraceNetLogCaptureMode())
                    .isEqualTo(NetLogCaptureMode.HEAVILY_REDACTED);
        }
    }
}
