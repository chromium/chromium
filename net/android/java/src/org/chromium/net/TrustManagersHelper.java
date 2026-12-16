// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.net;

import org.chromium.base.Log;
import org.chromium.base.TraceEvent;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.util.concurrent.atomic.AtomicBoolean;

import javax.net.ssl.X509TrustManager;

/**
 * Temporary reflection mirror of {@code android.net.ssl.TrustManagers} and {@code
 * android.net.ssl.TrustAnchorIdList#toBytes()}.
 *
 * <p>Both are upcoming public SDK APIs, so reflection works across bootclasspath and app
 * classloaders and degrades cleanly on older Conscrypt Mainline modules or prebuilt SDKs.
 *
 * <p>TODO(crbug.com/546388945): Delete this class and call {@code android.net.ssl.TrustManagers}
 * directly once the API is available in Chromium's prebuilt Android SDK.
 */
@NullMarked
final class TrustManagersHelper {
    private static final String TAG = "TrustManagersHelper";

    private static final class ResolvedMethods {
        final Method mIsSupportedTrustManager;
        final Method mGetRequestedTrustAnchorIds;
        final Method mToBytes;

        ResolvedMethods(
                Method isSupportedTrustManager, Method getRequestedTrustAnchorIds, Method toBytes) {
            mIsSupportedTrustManager = isSupportedTrustManager;
            mGetRequestedTrustAnchorIds = getRequestedTrustAnchorIds;
            mToBytes = toBytes;
        }
    }

    private static final AtomicBoolean sLoggedUnexpectedError = new AtomicBoolean();
    private static final @Nullable ResolvedMethods sMethods;

    static {
        ResolvedMethods resolved = null;
        try (TraceEvent ignored = TraceEvent.scoped("TrustManagersHelper#<clinit>")) {
            Class<?> trustManagersClass = null;
            try {
                trustManagersClass = Class.forName("android.net.ssl.TrustManagers");
                Class<?> idListClass = Class.forName("android.net.ssl.TrustAnchorIdList");
                Method isSupported =
                        trustManagersClass.getMethod(
                                "isSupportedTrustManager", X509TrustManager.class);
                Method getIds =
                        trustManagersClass.getMethod(
                                "getRequestedTrustAnchorIds", X509TrustManager.class, String.class);
                Method toBytes = idListClass.getMethod("toBytes");
                resolved = new ResolvedMethods(isSupported, getIds, toBytes);
            } catch (ClassNotFoundException e) {
                if (trustManagersClass != null) {
                    Log.w(TAG, "Failed to load android.net.ssl.TrustAnchorIdList", e);
                }
            } catch (NoSuchMethodException | LinkageError e) {
                Log.w(TAG, "Failed to resolve android.net.ssl.TrustManagers TAI API", e);
            }
        }
        sMethods = resolved;
    }

    private TrustManagersHelper() {}

    static boolean isAvailable() {
        return sMethods != null;
    }

    static boolean isSupportedTrustManager(X509TrustManager trustManager) {
        if (sMethods == null) {
            return false;
        }
        try {
            return Boolean.TRUE.equals(
                    sMethods.mIsSupportedTrustManager.invoke(null, trustManager));
        } catch (IllegalAccessException | LinkageError e) {
            logUnexpectedErrorOnce("isSupportedTrustManager", e);
            return false;
        } catch (InvocationTargetException e) {
            handleInvocationTargetException("isSupportedTrustManager", e);
            return false;
        }
    }

    /**
     * Calls {@code android.net.ssl.TrustManagers#getRequestedTrustAnchorIds} and returns the raw
     * bytes from {@code TrustAnchorIdList#toBytes()}, or {@code null} when the API is unavailable
     * or returns {@code null}.
     */
    static byte @Nullable [] getRequestedTrustAnchorIds(
            X509TrustManager trustManager, String host) {
        if (sMethods == null) {
            return null;
        }
        try {
            Object idList = sMethods.mGetRequestedTrustAnchorIds.invoke(null, trustManager, host);
            return idList != null ? (byte[]) sMethods.mToBytes.invoke(idList) : null;
        } catch (IllegalAccessException | LinkageError e) {
            logUnexpectedErrorOnce("getRequestedTrustAnchorIds", e);
            return null;
        } catch (InvocationTargetException e) {
            handleInvocationTargetException("getRequestedTrustAnchorIds", e);
            return null;
        }
    }

    private static void handleInvocationTargetException(
            String methodName, InvocationTargetException e) {
        Throwable cause = e.getCause();
        if (cause instanceof IllegalArgumentException) {
            // ApplicationConfig#getConfigForHostname throws IllegalArgumentException for invalid
            // hostnames such as those starting with a dot.
            throw (IllegalArgumentException) cause;
        }
        if (cause instanceof Error && !(cause instanceof LinkageError)) {
            throw (Error) cause;
        }
        logUnexpectedErrorOnce(methodName, cause != null ? cause : e);
    }

    private static void logUnexpectedErrorOnce(String methodName, Throwable error) {
        if (sLoggedUnexpectedError.compareAndSet(false, true)) {
            Log.w(TAG, methodName + " unexpectedly threw", error);
        }
    }
}
