// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.twa.test;

import android.app.Activity;
import android.content.ComponentName;
import android.content.Intent;
import android.os.Bundle;
import android.os.StrictMode;

import androidx.browser.customtabs.CustomTabsClient;
import androidx.browser.customtabs.CustomTabsSession;

import org.chromium.base.Log;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/**
 * Translucent foreground TWA launcher activity in the TWA client app ({@code
 * org.chromium.twa.test}) that binds deterministically to Chrome ({@code
 * org.chromium.chrome.tests}) and dispatches Trusted Web Activity intents.
 */
@NullMarked
public class TestTwaLauncherActivity extends Activity {
    private static final String TAG = "TestTwaLauncher";
    private static final String KEY_LAUNCHED = "org.chromium.twa.test.KEY_LAUNCHED";
    private @Nullable Runnable mPendingLaunchCallback;
    private boolean mLaunched;

    @Override
    protected void onCreate(@Nullable Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        // Guard against Activity recreation re-dispatching a duplicate TWA launch.
        if (savedInstanceState != null && savedInstanceState.getBoolean(KEY_LAUNCHED, false)) {
            mLaunched = true;
            finish();
            return;
        }

        Intent incoming = getIntent();
        if (incoming.getBooleanExtra(TwaTestContracts.EXTRA_TEST_DIRECT_UNEXPORTED_CCT, false)) {
            attemptDirectUnexportedCustomTabLaunch();
            finish();
            return;
        }

        CustomTabsClient existingClient = TwaSessionClient.getClient();
        if (existingClient != null && tryLaunchWithClient(existingClient, incoming)) {
            return;
        }

        Runnable launchTask =
                () -> {
                    mPendingLaunchCallback = null;
                    if (mLaunched || isFinishing() || isDestroyed()) {
                        return;
                    }
                    CustomTabsClient client = TwaSessionClient.getClient();
                    if (client == null) {
                        Log.w(TAG, "Cannot launch TWA: CustomTabsClient failed to connect");
                        finish();
                    } else if (!tryLaunchWithClient(client, incoming)) {
                        Log.w(TAG, "Cannot launch TWA: failed to create CustomTabsSession");
                        finish();
                    }
                };
        mPendingLaunchCallback = launchTask;
        TwaSessionClient.bindAndRun(getApplicationContext(), launchTask);
    }

    @Override
    protected void onSaveInstanceState(Bundle outState) {
        super.onSaveInstanceState(outState);
        outState.putBoolean(KEY_LAUNCHED, mLaunched);
    }

    @Override
    protected void onDestroy() {
        Runnable pending = mPendingLaunchCallback;
        if (pending != null) {
            TwaSessionClient.removePendingCallback(pending);
            mPendingLaunchCallback = null;
        }
        super.onDestroy();
    }

    @SuppressWarnings("checkstyle:InclusiveLanguageCheck")
    private void attemptDirectUnexportedCustomTabLaunch() {
        // Match CustomTabActivity's inherited supports_vr <intent-filter> action (no data, no
        // categories) so Android 13+ intent-filter matching passes and android:exported="false"
        // rejects the launch with SecurityException (also holds if supports_vr is later removed).
        Intent directIntent = new Intent("org.chromium.chrome.browser.dummy.action");
        directIntent.setComponent(
                new ComponentName(
                        TwaTestContracts.CHROME_TESTS_PACKAGE,
                        TwaTestContracts.CUSTOM_TAB_ACTIVITY));
        try {
            startActivity(directIntent);
            TestTwaControlProvider.recordDirectCctSecurityException(false);
        } catch (SecurityException e) {
            TestTwaControlProvider.recordDirectCctSecurityException(true);
        }
    }

    private boolean tryLaunchWithClient(CustomTabsClient client, Intent incoming) {
        if (mLaunched) {
            finish();
            return true;
        }
        boolean isBounceMultipleTask = TwaLaunchIntentBuilder.isBounceMultipleTask(incoming);
        int sessionId = TwaLaunchIntentBuilder.resolveSessionId(incoming, isBounceMultipleTask);
        CustomTabsSession session = TwaSessionClient.getOrCreateSession(client, sessionId);
        if (session == null) {
            TwaSessionClient.unbindServiceSafely(getApplicationContext());
            return false;
        }
        mLaunched = true;
        TwaLaunchIntentBuilder.BuiltLaunch launch =
                TwaLaunchIntentBuilder.buildLaunchIntent(session, incoming, isBounceMultipleTask);
        TestTwaControlProvider.recordLaunch(sessionId, isBounceMultipleTask);
        startLaunchActivity(launch.mIntent, launch.mAllowFileUri);
        finish();
        return true;
    }

    private void startLaunchActivity(Intent outIntent, boolean allowFileUri) {
        if (!allowFileUri) {
            startActivity(outIntent);
            return;
        }
        StrictMode.VmPolicy oldVmPolicy = StrictMode.getVmPolicy();
        StrictMode.setVmPolicy(StrictMode.VmPolicy.LAX);
        try {
            startActivity(outIntent);
        } finally {
            StrictMode.setVmPolicy(oldVmPolicy);
        }
    }
}
