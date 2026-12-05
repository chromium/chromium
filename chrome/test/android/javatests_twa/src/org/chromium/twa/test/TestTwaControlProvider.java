// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.twa.test;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;

import androidx.browser.trusted.LaunchHandlerClientMode;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/**
 * Exported control provider in the TWA client app ({@code org.chromium.twa.test}) for coordinating
 * test configuration and observing state across UID boundaries without performing Background
 * Activity Launches.
 */
@NullMarked
public class TestTwaControlProvider extends ContentProvider {
    private static final Object sLock = new Object();

    // Fallback launch URL for Chrome NAVIGATE_NEW bounces and ACTION_SEND intents from the
    // third-party app lacking test-harness URL extras.
    private static @Nullable String sConfiguredBootstrapUrl;
    // Fallback ShareTarget for ACTION_SEND intents from the third-party app without test-harness
    // ShareTarget extras.
    private static @Nullable Bundle sConfiguredShareTargetBundle;
    // Fallback LaunchHandler client mode for Chrome NAVIGATE_NEW bounces lacking test-harness
    // extras.
    private static int sDefaultClientMode = LaunchHandlerClientMode.AUTO;

    private static boolean sLastDirectCctSecurityException;
    private static int sLaunchCount;
    private static int sLastSessionId;
    private static boolean sLastWasMultipleTask;
    private static int sDelegationExtraCommandCount;
    private static @Nullable String sLastDelegationExtraCommand;

    @Override
    public boolean onCreate() {
        return true;
    }

    @Override
    public @Nullable Bundle call(String method, @Nullable String arg, @Nullable Bundle extras) {
        if (TwaTestContracts.METHOD_CONFIGURE.equals(method)) {
            configure(extras);
            return new Bundle();
        }
        if (TwaTestContracts.METHOD_RESET.equals(method)) {
            reset();
            return new Bundle();
        }
        if (TwaTestContracts.METHOD_GET_STATE.equals(method)) {
            return getState();
        }
        throw new IllegalArgumentException("Unknown TestTwaControlProvider method: " + method);
    }

    @Override
    public @Nullable Cursor query(
            Uri uri,
            String @Nullable [] projection,
            @Nullable String selection,
            String @Nullable [] selectionArgs,
            @Nullable String sortOrder) {
        return null;
    }

    @Override
    public @Nullable String getType(Uri uri) {
        return null;
    }

    @Override
    public @Nullable Uri insert(Uri uri, @Nullable ContentValues values) {
        return null;
    }

    @Override
    public int delete(Uri uri, @Nullable String selection, String @Nullable [] selectionArgs) {
        return 0;
    }

    @Override
    public int update(
            Uri uri,
            @Nullable ContentValues values,
            @Nullable String selection,
            String @Nullable [] selectionArgs) {
        return 0;
    }

    static @Nullable String getConfiguredBootstrapUrl() {
        synchronized (sLock) {
            return sConfiguredBootstrapUrl;
        }
    }

    static @Nullable Bundle getConfiguredShareTargetBundle() {
        synchronized (sLock) {
            return sConfiguredShareTargetBundle == null
                    ? null
                    : new Bundle(sConfiguredShareTargetBundle);
        }
    }

    static int getDefaultClientMode() {
        synchronized (sLock) {
            return sDefaultClientMode;
        }
    }

    static void recordDirectCctSecurityException(boolean blocked) {
        synchronized (sLock) {
            sLastDirectCctSecurityException = blocked;
        }
    }

    static void recordLaunch(int sessionId, boolean wasMultipleTask) {
        synchronized (sLock) {
            sLaunchCount++;
            sLastSessionId = sessionId;
            sLastWasMultipleTask = wasMultipleTask;
        }
    }

    static void recordDelegationExtraCommand(String commandName) {
        synchronized (sLock) {
            sDelegationExtraCommandCount++;
            sLastDelegationExtraCommand = commandName;
        }
    }

    private static void configure(@Nullable Bundle extras) {
        if (extras == null) {
            throw new IllegalArgumentException("configure requires non-null extras");
        }
        for (String key : extras.keySet()) {
            if (!TwaTestContracts.KEY_BOOTSTRAP_URL.equals(key)
                    && !TwaTestContracts.KEY_SHARE_TARGET.equals(key)
                    && !TwaTestContracts.KEY_CLIENT_MODE.equals(key)) {
                throw new IllegalArgumentException("Unknown configure key: " + key);
            }
        }
        synchronized (sLock) {
            for (String key : extras.keySet()) {
                if (TwaTestContracts.KEY_BOOTSTRAP_URL.equals(key)) {
                    sConfiguredBootstrapUrl = extras.getString(key);
                } else if (TwaTestContracts.KEY_SHARE_TARGET.equals(key)) {
                    Bundle shareBundle = extras.getBundle(key);
                    sConfiguredShareTargetBundle =
                            shareBundle == null ? null : new Bundle(shareBundle);
                } else if (TwaTestContracts.KEY_CLIENT_MODE.equals(key)) {
                    sDefaultClientMode = extras.getInt(key, LaunchHandlerClientMode.AUTO);
                }
            }
        }
    }

    private void reset() {
        synchronized (sLock) {
            sConfiguredBootstrapUrl = null;
            sConfiguredShareTargetBundle = null;
            sDefaultClientMode = LaunchHandlerClientMode.AUTO;
            sLastDirectCctSecurityException = false;
            sLaunchCount = 0;
            sLastSessionId = 0;
            sLastWasMultipleTask = false;
            sDelegationExtraCommandCount = 0;
            sLastDelegationExtraCommand = null;
        }
        TwaSessionClient.reset(getContext());
    }

    private static Bundle getState() {
        Bundle state = new Bundle();
        synchronized (sLock) {
            state.putInt(TwaTestContracts.KEY_CLIENT_MODE, sDefaultClientMode);
            state.putBoolean(
                    TwaTestContracts.KEY_LAST_DIRECT_CCT_SECURITY_EXCEPTION,
                    sLastDirectCctSecurityException);
            state.putInt(TwaTestContracts.KEY_LAUNCH_COUNT, sLaunchCount);
            state.putInt(TwaTestContracts.KEY_LAST_SESSION_ID, sLastSessionId);
            state.putBoolean(TwaTestContracts.KEY_LAST_WAS_MULTIPLE_TASK, sLastWasMultipleTask);
            state.putInt(
                    TwaTestContracts.KEY_DELEGATION_EXTRA_COMMAND_COUNT,
                    sDelegationExtraCommandCount);
            state.putString(
                    TwaTestContracts.KEY_LAST_DELEGATION_EXTRA_COMMAND,
                    sLastDelegationExtraCommand);
        }
        return state;
    }
}
