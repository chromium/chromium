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
 * Temporary reflection mirror of {@code android.net.ssl.TlsX509TrustManager} and {@code
 * android.net.ssl.TrustAnchorIdList#toBytes()}.
 *
 * <p>Both are upcoming public SDK APIs, so reflection works across bootclasspath and app
 * classloaders and degrades cleanly on older Conscrypt Mainline modules or prebuilt SDKs.
 *
 * <p>TODO(crbug.com/546388945): Delete this class and use {@code
 * android.net.ssl.TlsX509TrustManager} directly once the API is available in Chromium's prebuilt
 * Android SDK.
 */
@NullMarked
final class TrustManagersHelper {
    private static final String TAG = "TrustManagersHelper";

    private static final class ResolvedApi {
        final Class<?> mTlsX509TrustManagerClass;
        final Method mGetRequestedTrustAnchorIds;
        final Method mToBytes;

        ResolvedApi(
                Class<?> tlsX509TrustManagerClass,
                Method getRequestedTrustAnchorIds,
                Method toBytes) {
            mTlsX509TrustManagerClass = tlsX509TrustManagerClass;
            mGetRequestedTrustAnchorIds = getRequestedTrustAnchorIds;
            mToBytes = toBytes;
        }
    }

    private static final AtomicBoolean sLoggedUnexpectedError = new AtomicBoolean();
    private static final @Nullable ResolvedApi sApi;

    static {
        ResolvedApi resolved = null;
        try (TraceEvent ignored = TraceEvent.scoped("TrustManagersHelper#<clinit>")) {
            Class<?> tlsTrustManagerClass = null;
            try {
                tlsTrustManagerClass = Class.forName("android.net.ssl.TlsX509TrustManager");
                Class<?> idListClass = Class.forName("android.net.ssl.TrustAnchorIdList");
                Method getIds =
                        tlsTrustManagerClass.getMethod("getRequestedTrustAnchorIds", String.class);
                Method toBytes = idListClass.getMethod("toBytes");
                resolved = new ResolvedApi(tlsTrustManagerClass, getIds, toBytes);
            } catch (ClassNotFoundException e) {
                if (tlsTrustManagerClass != null) {
                    Log.w(TAG, "Failed to load android.net.ssl.TrustAnchorIdList", e);
                }
            } catch (NoSuchMethodException | LinkageError e) {
                Log.w(TAG, "Failed to resolve android.net.ssl.TlsX509TrustManager TAI API", e);
            }
        }
        sApi = resolved;
    }

    private TrustManagersHelper() {}

    static boolean isAvailable() {
        return sApi != null;
    }

    static boolean isSupportedTrustManager(X509TrustManager trustManager) {
        return sApi != null && sApi.mTlsX509TrustManagerClass.isInstance(trustManager);
    }

    /**
     * Calls {@code android.net.ssl.TlsX509TrustManager#getRequestedTrustAnchorIds} and returns the
     * raw bytes from {@code TrustAnchorIdList#toBytes()}, or {@code null} when the API is
     * unavailable, {@code trustManager} does not implement {@code TlsX509TrustManager}, or the call
     * returns {@code null}.
     */
    static byte @Nullable [] getRequestedTrustAnchorIds(
            X509TrustManager trustManager, String host) {
        if (sApi == null || !sApi.mTlsX509TrustManagerClass.isInstance(trustManager)) {
            return null;
        }
        try {
            Object idList = sApi.mGetRequestedTrustAnchorIds.invoke(trustManager, host);
            return idList != null ? (byte[]) sApi.mToBytes.invoke(idList) : null;
        } catch (IllegalAccessException | LinkageError e) {
            logUnexpectedErrorOnce(e);
            return null;
        } catch (InvocationTargetException e) {
            Throwable cause = e.getCause();
            if (cause instanceof IllegalArgumentException) {
                // ApplicationConfig#getConfigForHostname throws IllegalArgumentException for
                // invalid hostnames such as those starting with a dot.
                throw (IllegalArgumentException) cause;
            }
            if (cause instanceof Error && !(cause instanceof LinkageError)) {
                throw (Error) cause;
            }
            logUnexpectedErrorOnce(cause != null ? cause : e);
            return null;
        }
    }

    private static void logUnexpectedErrorOnce(Throwable error) {
        if (sLoggedUnexpectedError.compareAndSet(false, true)) {
            Log.w(TAG, "getRequestedTrustAnchorIds unexpectedly threw", error);
        }
    }
}
