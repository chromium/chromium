// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.safe_browsing;

import androidx.annotation.GuardedBy;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TraceEvent;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.safe_browsing.SafeBrowsingApiHandler.LookupResult;

/**
 * Helper for calling GMSCore APIs from native code to perform Safe Browsing checks.
 *
 * <p>{@link #setSafetyNetApiHandler(SafetyNetApiHandler)} and {@link
 * #setSafeBrowsingApiHandler(SafeBrowsingApiHandler)} must be invoked first. After that {@link
 * #startUriLookupBySafeBrowsingApi(long, String, int[], int)}, {@link #startAllowlistLookup(String,
 * int)} and {@link #isVerifyAppsEnabled(long)} can be used to check the URLs.
 *
 * <p>Optionally calling {@link #ensureSafetyNetApiInitialized()} allows initializing the
 * SafetyNetApiHandler eagerly. Calling {@link #initSafeBrowsingApi()} allows initializing the
 * SafeBrowsingApiHandler eagerly.
 *
 * <p>All of these methods can be called on any thread, except the testing setters, which must be
 * called on the UI thread.
 */
@JNINamespace("safe_browsing")
@NullMarked
public final class SafeBrowsingApiBridge {
    private static final String TAG = "SBApiBridge";
    private static final boolean DEBUG = false;
    // A fake callback id used to init the Safe Browsing API.
    private static final long CALLBACK_ID_FOR_STARTUP = -1;

    private static final Object sSafetyNetApiHandlerLock = new Object();

    private static final Object sSafeBrowsingApiHandlerLock = new Object();

    @GuardedBy("sSafetyNetApiHandlerLock")
    private static boolean sSafetyNetApiHandlerInitCalled;

    @GuardedBy("sSafetyNetApiHandlerLock")
    private static @SafetyNetApiHandler.SafetyNetApiState int sSafetyNetApiState =
            SafetyNetApiHandler.SafetyNetApiState.NOT_AVAILABLE;

    @GuardedBy("sSafetyNetApiHandlerLock")
    private static @Nullable SafetyNetApiHandler sSafetyNetApiHandler;

    @GuardedBy("sSafeBrowsingApiHandlerLock")
    private static @Nullable SafeBrowsingApiHandler sSafeBrowsingApiHandler;

    @GuardedBy("sSafeBrowsingApiHandlerLock")
    private static @Nullable UrlCheckTimeObserver sSafeBrowsingApiUrlCheckTimeObserver;

    private SafeBrowsingApiBridge() {
        // Util class, do not instantiate.
    }

    /**
     * Sets the {@link SafetyNetApiHandler} object once and for the lifetime of this process.
     *
     * @param handler An instance that has not been initialized.
     */
    public static void setSafetyNetApiHandler(SafetyNetApiHandler handler) {
        synchronized (sSafetyNetApiHandlerLock) {
            assert sSafetyNetApiHandler == null;
            sSafetyNetApiHandler = handler;
        }
    }

    /** Installs a fresh SafetyNet handler for a native test fixture. Call on the UI thread. */
    static void setSafetyNetApiHandlerForTesting(SafetyNetApiHandler handler) {
        ThreadUtils.assertOnUiThread();
        synchronized (sSafetyNetApiHandlerLock) {
            // Allow tests to replace an installed handler using the production setter.
            sSafetyNetApiHandler = null;
            sSafetyNetApiHandlerInitCalled = false;
            sSafetyNetApiState = SafetyNetApiHandler.SafetyNetApiState.NOT_AVAILABLE;
            setSafetyNetApiHandler(handler);
        }
        ResettersForTesting.register(
                () -> {
                    synchronized (sSafetyNetApiHandlerLock) {
                        sSafetyNetApiHandler = null;
                        sSafetyNetApiHandlerInitCalled = false;
                        sSafetyNetApiState = SafetyNetApiHandler.SafetyNetApiState.NOT_AVAILABLE;
                    }
                });
    }

    /**
     * Sets the {@link SafeBrowsingApiHandler} object once and for the lifetime of this process.
     *
     * @param handler The handler that is injected when the process starts.
     */
    public static void setSafeBrowsingApiHandler(SafeBrowsingApiHandler handler) {
        synchronized (sSafeBrowsingApiHandlerLock) {
            assert sSafeBrowsingApiHandler == null;
            sSafeBrowsingApiHandler = handler;
            sSafeBrowsingApiHandler.setObserver(new SafeBrowsingApiLookupDoneObserver());
        }
    }

    /** Sets the handler for the current test method or class. Call on the UI thread. */
    public static void setSafeBrowsingApiHandlerForTesting(SafeBrowsingApiHandler handler) {
        ThreadUtils.assertOnUiThread();
        synchronized (sSafeBrowsingApiHandlerLock) {
            // Allow tests to replace an installed handler using the production setter.
            sSafeBrowsingApiHandler = null;
            setSafeBrowsingApiHandler(handler);
        }
        ResettersForTesting.register(
                () -> {
                    synchronized (sSafeBrowsingApiHandlerLock) {
                        sSafeBrowsingApiHandler = null;
                    }
                });
    }

    /**
     * Initializes the singleton SafetyNetApiHandler instance on the first call. On subsequent calls
     * it does nothing, returns the same value as returned on the first call.
     *
     * <p>The caller must call {@link #setSafetyNetApiHandler(SafetyNetApiHandler)} first.
     *
     * @return true iff the initialization succeeded.
     */
    @CalledByNative
    public static boolean ensureSafetyNetApiInitialized(boolean requireFirstParty) {
        synchronized (sSafetyNetApiHandlerLock) {
            return getSafetyNetApiHandler() != null
                    && (!requireFirstParty
                            || sSafetyNetApiState
                                    == SafetyNetApiHandler.SafetyNetApiState
                                            .INITIALIZED_FIRST_PARTY);
        }
    }

    @CalledByNative
    public static boolean ensureSafetyNetApiInitialized() {
        return ensureSafetyNetApiInitialized(/* requireFirstParty= */ false);
    }

    /**
     * Make a fake lookupUri request to the Safe Browsing API to accelerate subsequent calls. It is
     * optional to call this function before sending a real request.
     *
     * <p>The caller must call {@link #setSafeBrowsingApiHandler(SafeBrowsingApiHandler)} first.
     */
    public static void initSafeBrowsingApi() {
        // Use an empty URL so GMSCore won't send a real request to Safe Browsing.
        startUriLookupBySafeBrowsingApi(CALLBACK_ID_FOR_STARTUP, "", new int[0], 0);
    }

    /** Observer to record latency from requests to GmsCore. */
    public interface UrlCheckTimeObserver {
        /**
         * @param urlCheckTimeDeltaMicros Time it took for {@link SafetyNetApiHandler} to check the
         *     URL.
         */
        void onUrlCheckTime(long urlCheckTimeDeltaMicros);
    }

    /**
     * Set the observer to notify about the time it took to respond for SafeBrowsing response via
     * SafeBrowsing API. Notified for the first URL check, and only once.
     *
     * @param observer the observer to notify.
     */
    public static void setOneTimeSafeBrowsingApiUrlCheckObserver(UrlCheckTimeObserver observer) {
        synchronized (sSafeBrowsingApiHandlerLock) {
            sSafeBrowsingApiUrlCheckTimeObserver = observer;
        }
    }

    static void setOneTimeSafeBrowsingApiUrlCheckObserverForTesting(UrlCheckTimeObserver observer) {
        ThreadUtils.assertOnUiThread();
        setOneTimeSafeBrowsingApiUrlCheckObserver(observer);
        ResettersForTesting.register(
                () -> {
                    synchronized (sSafeBrowsingApiHandlerLock) {
                        sSafeBrowsingApiUrlCheckTimeObserver = null;
                    }
                });
    }

    @GuardedBy("sSafetyNetApiHandlerLock")
    private static @Nullable SafetyNetApiHandler getSafetyNetApiHandler() {
        if (!sSafetyNetApiHandlerInitCalled) {
            sSafetyNetApiHandler = initSafetyNetApiHandler();
            sSafetyNetApiHandlerInitCalled = true;
        }
        return sSafetyNetApiHandler;
    }

    /**
     * Initializes the SafetyNetApiHandler, if supported. Sets {@link sSafetyNetApiState} to
     * indicate which operations are available from the handler.
     *
     * <p>The caller must {@link #setSafetyNetApiHandler(SafetyNetApiHandler)} first.
     *
     * @return the handler if it is usable, or null if the API is not supported.
     */
    @GuardedBy("sSafetyNetApiHandlerLock")
    private static @Nullable SafetyNetApiHandler initSafetyNetApiHandler() {
        try (TraceEvent t = TraceEvent.scoped("SafeBrowsingApiBridge.initSafetyNetApiHandler")) {
            if (DEBUG) {
                Log.i(TAG, "initSafetyNetApiHandler");
            }
            if (sSafetyNetApiHandler == null) return null;
            sSafetyNetApiState =
                    sSafetyNetApiHandler.initialize(new SafetyNetApiLookupDoneObserver());
            if (sSafetyNetApiState == SafetyNetApiHandler.SafetyNetApiState.NOT_AVAILABLE) {
                return null;
            }
            return sSafetyNetApiHandler;
        }
    }

    private static class SafetyNetApiLookupDoneObserver implements SafetyNetApiHandler.Observer {
        @Override
        public void onVerifyAppsEnabledDone(long callbackId, int result) {
            synchronized (sSafetyNetApiHandlerLock) {
                SafeBrowsingApiBridgeJni.get().onVerifyAppsEnabledDone(callbackId, result);
            }
        }

        @Override
        public void onHasHarmfulAppsDone(long callbackId, int result, int numberOfApps) {
            onHasHarmfulAppsDone(callbackId, result, numberOfApps, 0);
        }

        @Override
        public void onHasHarmfulAppsDone(
                long callbackId, int result, int numberOfApps, int statusCode) {
            synchronized (sSafetyNetApiHandlerLock) {
                SafeBrowsingApiBridgeJni.get()
                        .onHasHarmfulAppsDone(callbackId, result, numberOfApps, statusCode);
            }
        }

        @Override
        public void onGetSafetyNetIdDone(String result) {
            synchronized (sSafetyNetApiHandlerLock) {
                SafeBrowsingApiBridgeJni.get().onGetSafetyNetIdDone(result);
            }
        }
    }

    private static class SafeBrowsingApiLookupDoneObserver
            implements SafeBrowsingApiHandler.Observer {
        @Override
        public void onUrlCheckDone(
                long callbackId,
                @LookupResult int lookupResult,
                int threatType,
                int[] threatAttributes,
                int responseStatus,
                long checkDeltaUs) {
            if (callbackId == CALLBACK_ID_FOR_STARTUP) {
                // Not delivering the callback result to native if this is the call for startup. The
                // native library may not be ready, and there is no one on the native side listening
                // to the call for startup anyway.
                return;
            }
            synchronized (sSafeBrowsingApiHandlerLock) {
                if (sSafeBrowsingApiUrlCheckTimeObserver != null) {
                    sSafeBrowsingApiUrlCheckTimeObserver.onUrlCheckTime(checkDeltaUs);
                    sSafeBrowsingApiUrlCheckTimeObserver = null;
                }
                SafeBrowsingApiBridgeJni.get()
                        .onUrlCheckDoneBySafeBrowsingApi(
                                callbackId,
                                lookupResult,
                                threatType,
                                threatAttributes,
                                responseStatus,
                                checkDeltaUs);
            }
        }
    }

    /**
     * Starts a Safe Browsing Allowlist check.
     *
     * <p>Must only be called if {@link #ensureSafetyNetApiInitialized()} returns true.
     *
     * @return true iff the uri is in the allowlist.
     */
    @CalledByNative
    private static boolean startAllowlistLookup(
            @JniType("std::string") String uri, int threatType) {
        synchronized (sSafetyNetApiHandlerLock) {
            assert sSafetyNetApiHandlerInitCalled;
            assert sSafetyNetApiHandler != null;
            assert sSafetyNetApiState != SafetyNetApiHandler.SafetyNetApiState.NOT_AVAILABLE;
            try (TraceEvent t = TraceEvent.scoped("SafeBrowsingApiBridge.startAllowlistLookup")) {
                return sSafetyNetApiHandler.startAllowlistLookup(uri, threatType);
            }
        }
    }

    /** Starts a Safe Browsing check through SafeBrowsing API. */
    @CalledByNative
    private static void startUriLookupBySafeBrowsingApi(
            long callbackId,
            @JniType("std::string") String uri,
            @JniType("std::vector<int32_t>") int[] threatTypes,
            int protocol) {
        synchronized (sSafeBrowsingApiHandlerLock) {
            if (sSafeBrowsingApiHandler == null) {
                // sSafeBrowsingApiHandler can only be null in tests.
                // Not delivering the callback result to native if this is the call for startup. The
                // native library may not be ready, and there is no one on the native side listening
                // to the call for startup anyway.
                // This is handled the same way as in onUrlCheckDone.
                if (callbackId != CALLBACK_ID_FOR_STARTUP) {
                    SafeBrowsingApiBridgeJni.get()
                            .onUrlCheckDoneBySafeBrowsingApi(
                                    callbackId,
                                    LookupResult.FAILURE_HANDLER_NULL,
                                    0,
                                    new int[0],
                                    0,
                                    0);
                }
                return;
            }
            sSafeBrowsingApiHandler.startUriLookup(callbackId, uri, threatTypes, protocol);
        }
    }

    /**
     * Check if app verification is enabled through the SafetyNet API.
     *
     * <p>Must only be called if {@link #ensureSafetyNetApiInitialized()} returns true.
     */
    @CalledByNative
    public static void isVerifyAppsEnabled(long callbackId) {
        synchronized (sSafetyNetApiHandlerLock) {
            assert sSafetyNetApiHandlerInitCalled;
            assert sSafetyNetApiHandler != null;
            assert sSafetyNetApiState != SafetyNetApiHandler.SafetyNetApiState.NOT_AVAILABLE;
            sSafetyNetApiHandler.isVerifyAppsEnabled(callbackId);
        }
    }

    /**
     * Prompt the user to enable app verification through the SafetyNet API.
     *
     * <p>Must only be called if {@link #ensureSafetyNetApiInitialized()} returns true.
     */
    @CalledByNative
    public static void enableVerifyApps(long callbackId) {
        synchronized (sSafetyNetApiHandlerLock) {
            assert sSafetyNetApiHandlerInitCalled;
            assert sSafetyNetApiHandler != null;
            assert sSafetyNetApiState != SafetyNetApiHandler.SafetyNetApiState.NOT_AVAILABLE;
            sSafetyNetApiHandler.enableVerifyApps(callbackId);
        }
    }

    /**
     * Check if any potentially harmful app is present through the SafetyNet API.
     *
     * <p>Must only be called if {@link #ensureSafetyNetApiInitialized()} returns true.
     */
    @CalledByNative
    public static void hasPotentiallyHarmfulApps(long callbackId) {
        synchronized (sSafetyNetApiHandlerLock) {
            assert sSafetyNetApiHandlerInitCalled;
            assert sSafetyNetApiHandler != null;
            assert sSafetyNetApiState != SafetyNetApiHandler.SafetyNetApiState.NOT_AVAILABLE;
            sSafetyNetApiHandler.hasPotentiallyHarmfulApps(callbackId);
        }
    }

    /**
     * Gets the device's shared UUID from the SafetyNet API.
     *
     * <p>Must only be called if {@code #ensureSafetyNetApiInitialized(true)} returns true.
     */
    @CalledByNative
    public static void getSafetyNetId() {
        synchronized (sSafetyNetApiHandlerLock) {
            assert sSafetyNetApiHandlerInitCalled;
            assert sSafetyNetApiHandler != null;
            assert sSafetyNetApiState
                    == SafetyNetApiHandler.SafetyNetApiState.INITIALIZED_FIRST_PARTY;
            sSafetyNetApiHandler.getSafetyNetId();
        }
    }

    @NativeMethods
    interface Natives {
        void onUrlCheckDoneBySafeBrowsingApi(
                long callbackId,
                int lookupResult,
                int threatType,
                @JniType("std::vector<int32_t>") int[] threatAttributes,
                int responseStatus,
                long checkDeltaUs);

        void onVerifyAppsEnabledDone(long callbackId, int result);

        void onHasHarmfulAppsDone(long callbackId, int result, int numberOfApps, int statusCode);

        void onGetSafetyNetIdDone(@JniType("std::string") String result);
    }
}
