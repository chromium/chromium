// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.twa.test;

import android.content.ComponentName;
import android.content.Context;
import android.os.Handler;
import android.os.Looper;

import androidx.browser.customtabs.CustomTabsClient;
import androidx.browser.customtabs.CustomTabsServiceConnection;
import androidx.browser.customtabs.CustomTabsSession;

import org.chromium.base.Log;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * Process-wide owner of the {@link CustomTabsClient} binding and per-session {@link
 * CustomTabsSession} cache for {@code org.chromium.twa.test}.
 */
@NullMarked
final class TwaSessionClient {
    private static final String TAG = "TwaSessionClient";
    private static final int DEFAULT_DYNAMIC_SESSION_ID_START = 1000;

    private static final Object sBindLock = new Object();
    private static @Nullable CustomTabsServiceConnection sActiveConnection;
    private static @Nullable CustomTabsClient sClient;
    private static final Map<Integer, CustomTabsSession> sSessions = new HashMap<>();
    private static final List<Runnable> sPendingConnectedCallbacks = new ArrayList<>();
    // Dynamic session IDs >= 1000 distinguish Chrome NAVIGATE_NEW bounces from harness IDs and
    // stay monotonically increasing across resets so PendingIntent request codes never collide.
    private static int sNextDynamicSessionId = DEFAULT_DYNAMIC_SESSION_ID_START;

    private TwaSessionClient() {}

    private static CustomTabsServiceConnection createServiceConnection(Context appContext) {
        return new CustomTabsServiceConnection() {
            @Override
            public void onCustomTabsServiceConnected(ComponentName name, CustomTabsClient client) {
                List<Runnable> callbacks;
                synchronized (sBindLock) {
                    if (sActiveConnection != this) {
                        return;
                    }
                    if (sClient != client) {
                        sSessions.clear();
                    }
                    sClient = client;
                    callbacks = drainPendingCallbacksLocked();
                }
                runCallbacks(callbacks);
            }

            @Override
            public void onServiceDisconnected(ComponentName name) {
                clearConnectionAndDrainCallbacks(this, appContext);
            }

            @Override
            public void onBindingDied(ComponentName name) {
                clearConnectionAndDrainCallbacks(this, appContext);
            }

            @Override
            public void onNullBinding(ComponentName name) {
                clearConnectionAndDrainCallbacks(this, appContext);
            }
        };
    }

    static @Nullable CustomTabsClient getClient() {
        synchronized (sBindLock) {
            return sClient;
        }
    }

    static int allocateDynamicSessionId() {
        synchronized (sBindLock) {
            return sNextDynamicSessionId++;
        }
    }

    static @Nullable CustomTabsSession getOrCreateSession(CustomTabsClient client, int sessionId) {
        synchronized (sBindLock) {
            if (sClient != client) {
                return null;
            }
            CustomTabsSession existing = sSessions.get(sessionId);
            if (existing != null) {
                return existing;
            }
        }
        // Run Binder IPC outside sBindLock to avoid holding the lock across IPC.
        CustomTabsSession created = client.newSession(null, sessionId);
        if (created == null) {
            return null;
        }
        synchronized (sBindLock) {
            if (sClient != client) {
                return null;
            }
            CustomTabsSession existing = sSessions.get(sessionId);
            if (existing != null) {
                return existing;
            }
            sSessions.put(sessionId, created);
            return created;
        }
    }

    static void bindAndRun(Context context, Runnable callback) {
        Context appContext = context.getApplicationContext();
        boolean invokeImmediately = false;
        @Nullable CustomTabsServiceConnection connectionToBind = null;
        synchronized (sBindLock) {
            if (sClient != null) {
                invokeImmediately = true;
            } else {
                sPendingConnectedCallbacks.add(callback);
                if (sActiveConnection == null) {
                    connectionToBind = createServiceConnection(appContext);
                    sActiveConnection = connectionToBind;
                }
            }
        }
        if (invokeImmediately) {
            callback.run();
            return;
        }
        if (connectionToBind != null) {
            boolean bound = false;
            try {
                bound =
                        CustomTabsClient.bindCustomTabsServicePreservePriority(
                                appContext,
                                TwaTestContracts.CHROME_TESTS_PACKAGE,
                                connectionToBind);
            } finally {
                if (!bound) {
                    clearConnectionAndDrainCallbacks(connectionToBind, null);
                } else {
                    boolean stale;
                    synchronized (sBindLock) {
                        stale = sActiveConnection != connectionToBind;
                    }
                    if (stale) {
                        unbindServiceOnly(appContext, connectionToBind);
                    }
                }
            }
        }
    }

    static void removePendingCallback(Runnable callback) {
        synchronized (sBindLock) {
            sPendingConnectedCallbacks.remove(callback);
        }
    }

    static void reset(@Nullable Context context) {
        List<Runnable> callbacks;
        @Nullable CustomTabsServiceConnection connectionToUnbind = null;
        synchronized (sBindLock) {
            sSessions.clear();
            // Keep sClient bound and sNextDynamicSessionId monotonic across batched resets, while
            // unbinding any in-flight connection attempt and draining waiting callbacks if no
            // client is currently connected.
            if (sClient == null) {
                connectionToUnbind = sActiveConnection;
                sActiveConnection = null;
                callbacks = drainPendingCallbacksLocked();
            } else {
                callbacks = Collections.emptyList();
            }
        }
        if (connectionToUnbind != null && context != null) {
            unbindServiceOnly(context, connectionToUnbind);
        }
        runCallbacks(callbacks);
    }

    static void unbindServiceSafely(Context context) {
        List<Runnable> callbacks;
        @Nullable CustomTabsServiceConnection connectionToUnbind;
        synchronized (sBindLock) {
            connectionToUnbind = sActiveConnection;
            sActiveConnection = null;
            sClient = null;
            sSessions.clear();
            callbacks = drainPendingCallbacksLocked();
        }
        if (connectionToUnbind != null) {
            unbindServiceOnly(context, connectionToUnbind);
        }
        runCallbacks(callbacks);
    }

    private static void unbindServiceOnly(Context context, CustomTabsServiceConnection connection) {
        try {
            context.getApplicationContext().unbindService(connection);
        } catch (IllegalArgumentException e) {
            Log.w(TAG, "CustomTabsServiceConnection was not registered", e);
        }
    }

    private static void clearConnectionAndDrainCallbacks(
            CustomTabsServiceConnection connection, @Nullable Context unbindContext) {
        List<Runnable> callbacks;
        synchronized (sBindLock) {
            if (sActiveConnection != connection) {
                return;
            }
            sActiveConnection = null;
            sClient = null;
            sSessions.clear();
            callbacks = drainPendingCallbacksLocked();
        }
        if (unbindContext != null) {
            unbindServiceOnly(unbindContext, connection);
        }
        runCallbacks(callbacks);
    }

    private static List<Runnable> drainPendingCallbacksLocked() {
        if (sPendingConnectedCallbacks.isEmpty()) {
            return Collections.emptyList();
        }
        List<Runnable> callbacks = new ArrayList<>(sPendingConnectedCallbacks);
        sPendingConnectedCallbacks.clear();
        return callbacks;
    }

    private static void runCallbacks(List<Runnable> callbacks) {
        if (callbacks.isEmpty()) {
            return;
        }
        if (Looper.myLooper() == Looper.getMainLooper()) {
            @Nullable Throwable firstFailure = null;
            for (Runnable callback : callbacks) {
                try {
                    callback.run();
                } catch (RuntimeException | Error t) {
                    if (firstFailure == null) {
                        firstFailure = t;
                    } else {
                        firstFailure.addSuppressed(t);
                    }
                }
            }
            if (firstFailure instanceof RuntimeException) {
                throw (RuntimeException) firstFailure;
            }
            if (firstFailure instanceof Error) {
                throw (Error) firstFailure;
            }
        } else {
            Handler mainHandler = new Handler(Looper.getMainLooper());
            for (Runnable callback : callbacks) {
                mainHandler.post(callback);
            }
        }
    }
}
