// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.metrics;

import android.content.Context;

import org.chromium.android_webview.DualTraceEvent;
import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.embedder_support.application.ClassLoaderContextWrapperFactory;

import java.lang.reflect.Method;
import java.util.function.Consumer;

/**
 * Connects to the app's {@code androidx.webkit.internal.VariationsIdBuffer} (when present in the
 * app's {@link ClassLoader}) to drain pre-startup externally controlled Variations IDs during
 * Chromium startup.
 *
 * <p>A live {@link Consumer} is installed rather than pulling a one-shot snapshot so buffered IDs
 * drain synchronously at connect time while any post-startup calls continue forwarding to WebView
 * to record {@code Android.WebView.ConsumedVariationsId = false} telemetry.
 */
@NullMarked
public final class AndroidXSyntheticTrials {
    private static final String TAG = "AndroidXSynthTrials";
    private static final String BUFFER_CLASS_NAME = "androidx.webkit.internal.VariationsIdBuffer";
    private static final String SET_CONSUMER_METHOD_NAME = "setConsumer";

    private static @Nullable String sTargetClassNameForTesting;

    private AndroidXSyntheticTrials() {}

    /** Overrides the reflective target class name for testing. */
    public static void overrideTargetForTesting(String className) {
        String oldValue = sTargetClassNameForTesting;
        sTargetClassNameForTesting = className;
        ResettersForTesting.register(() -> sTargetClassNameForTesting = oldValue);
    }

    /**
     * Reflectively connects {@code consumer} to the app's {@code VariationsIdBuffer}, draining
     * buffered pre-startup IDs synchronously while keeping the live {@link Consumer} installed to
     * record post-startup {@code Android.WebView.ConsumedVariationsId = false} telemetry. Invoked
     * at the start of {@link AwMetricsServiceClient#flushPendingSyntheticTrials()} during Chromium
     * startup immediately before pre-startup IDs are frozen and flushed. Gracefully no-ops if
     * absent or incompatible.
     *
     * @param consumer the {@link Consumer} to receive buffered and subsequent Variations IDs.
     * @return {@code true} if the target class was found and {@code setConsumer} succeeded, {@code
     *     false} otherwise.
     */
    public static boolean connectToApp(Consumer<Integer> consumer) {
        try (DualTraceEvent ignored =
                DualTraceEvent.scoped("AndroidXSyntheticTrials.connectToApp")) {
            String targetClassName =
                    sTargetClassNameForTesting != null
                            ? sTargetClassNameForTesting
                            : BUFFER_CLASS_NAME;
            try {
                // Unwrap ClassLoaderContextWrapper to get the host app's ClassLoader directly
                // without searching Chromium's ClassLoader via WrappedClassLoader.
                Context appContext = ContextUtils.getApplicationContext();
                ClassLoader appClassLoader =
                        appContext != null
                                ? ClassLoaderContextWrapperFactory.getOriginalApplicationContext(
                                                appContext)
                                        .getClassLoader()
                                : null;
                if (appClassLoader == null) {
                    return false;
                }
                Class<?> holder = Class.forName(targetClassName, true, appClassLoader);
                Method setConsumer = holder.getMethod(SET_CONSUMER_METHOD_NAME, Consumer.class);
                // VariationsIdBuffer.setConsumer synchronously drains any buffered pre-startup IDs
                // into `consumer` before returning.
                setConsumer.invoke(null, consumer);
                return true;
            } catch (ClassNotFoundException e) {
                // The class doesn't exist - the app may not be using the AndroidX library, or not
                // a recent enough version.
                return false;
            } catch (Exception | LinkageError e) {
                Log.w(TAG, "Failed to connect to VariationsIdBuffer", e);
                return false;
            }
        }
    }
}
