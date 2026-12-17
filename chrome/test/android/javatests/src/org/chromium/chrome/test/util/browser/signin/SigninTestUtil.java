// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.util.browser.signin;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withId;

import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.content.Context;

import androidx.annotation.WorkerThread;

import org.junit.Assert;

import org.chromium.base.DeviceInfo;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.signin.SigninFirstRunFragment;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.metrics.SignoutReason;
import org.chromium.components.sync.SyncService;
import org.chromium.components.sync.UserSelectableType;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.ui.base.WindowAndroid;

import java.util.Set;
import java.util.concurrent.TimeoutException;

/** Utility class for test signin functionality. */
public final class SigninTestUtil {
    public static class CustomDeviceLockActivityLauncher implements DeviceLockActivityLauncher {
        private WindowAndroid.IntentCallback mCallback;
        private boolean mLaunched;

        public CustomDeviceLockActivityLauncher() {}

        @Override
        public void launchDeviceLockActivity(
                Context context,
                @Nullable CoreAccountId selectedAccountId,
                boolean requireDeviceLockReauthentication,
                WindowAndroid windowAndroid,
                WindowAndroid.IntentCallback callback,
                @Source String source) {
            mCallback = callback;
            mLaunched = true;
        }

        public boolean isLaunched() {
            return mLaunched;
        }

        public void runCallback(int activityResult) {
            mCallback.onIntentCompleted(activityResult, null);
        }
    }

    /**
     * @return The primary account.
     */
    static AccountInfo getPrimaryAccount(Profile profile) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    return IdentityServicesProvider.get()
                            .getIdentityManager(profile)
                            .getPrimaryAccountInfo();
                });
    }

    /** Signs the user into the given account. */
    public static void signin(Profile profile, AccountInfo accountInfo) {
        signin(profile, accountInfo, /* waitForPrefsCommit= */ false);
    }

    /** Signs the user into the given account and wait for the sign-in prefs to be committed */
    public static void signinAndWaitForPrefsCommit(Profile profile, AccountInfo accountInfo) {
        signin(profile, accountInfo, /* waitForPrefsCommit= */ true);
    }

    private static void signin(
            Profile profile, AccountInfo accountInfo, boolean waitForPrefsCommit) {
        CallbackHelper completionCallbackHelper = new CallbackHelper();
        CallbackHelper prefsCommitCallbackHelper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SigninManager signinManager =
                            IdentityServicesProvider.get().getSigninManager(profile);
                    signinManager.signin(
                            accountInfo,
                            SigninAccessPoint.WEB_SIGNIN,
                            new SigninManager.SignInCallback() {
                                @Override
                                public void onSignInComplete() {
                                    completionCallbackHelper.notifyCalled();
                                }

                                @Override
                                public void onPrefsCommitted() {
                                    prefsCommitCallbackHelper.notifyCalled();
                                }

                                @Override
                                public void onSignInAborted() {
                                    Assert.fail("Sign-in was aborted");
                                }
                            });
                });
        try {
            completionCallbackHelper.waitForOnly();
            if (waitForPrefsCommit) {
                prefsCommitCallbackHelper.waitForOnly();
            }
        } catch (TimeoutException e) {
            throw new RuntimeException("Timed out waiting for callback", e);
        }
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertEquals(
                            accountInfo.getId(), AccountInfo.getIdFrom(getPrimaryAccount(profile)));
                });
    }

    /** Signs into an account with the legacy Sync consent level. */
    // TODO(crbug.com/40066949): Remove once Sync-the-feature is fully removed.
    @WorkerThread
    static void signinWithConsentLevelSync(Profile profile, AccountInfo accountInfo) {
        signinAndWaitForPrefsCommit(profile, accountInfo);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SigninManager signinManager =
                            IdentityServicesProvider.get().getSigninManager(profile);
                    signinManager.turnOnSyncForTesting(accountInfo, SigninAccessPoint.WEB_SIGNIN);
                    Assert.assertEquals(
                            accountInfo.getId(), AccountInfo.getIdFrom(getPrimaryAccount(profile)));
                });
    }

    /**
     * Signs into an account and enables history sync given a {@link SyncService} object.
     *
     * @param syncService Enable history sync with it.
     */
    @WorkerThread
    public static void signinAndEnableHistorySync(Profile profile, AccountInfo accountInfo) {
        CallbackHelper callbackHelper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SigninManager signinManager =
                            IdentityServicesProvider.get().getSigninManager(profile);
                    signinManager.signin(
                            accountInfo,
                            SigninAccessPoint.WEB_SIGNIN,
                            new SigninManager.SignInCallback() {
                                @Override
                                public void onSignInComplete() {
                                    SyncService syncService =
                                            SyncServiceFactory.getForProfile(profile);
                                    syncService.setSelectedType(
                                            UserSelectableType.HISTORY, /* isTypeOn= */ true);
                                    syncService.setSelectedType(
                                            UserSelectableType.TABS, /* isTypeOn= */ true);
                                    callbackHelper.notifyCalled();
                                }

                                @Override
                                public void onSignInAborted() {
                                    Assert.fail("Sign-in was aborted");
                                }
                            });
                });
        try {
            callbackHelper.waitForOnly();
        } catch (TimeoutException e) {
            throw new RuntimeException("Timed out waiting for callback", e);
        }
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertEquals(
                            accountInfo.getId(), AccountInfo.getIdFrom(getPrimaryAccount(profile)));
                });
        CriteriaHelper.pollUiThread(
                () ->
                        SyncServiceFactory.getForProfile(profile)
                                .getSelectedTypes()
                                .containsAll(
                                        Set.of(
                                                UserSelectableType.HISTORY,
                                                UserSelectableType.TABS)));
    }

    /** Signs out from the current account. */
    public static void signOut(Profile profile) {
        signOut(profile, SignoutReason.TEST);
    }

    static void forceSignOut(Profile profile) {
        signOut(profile, SignoutReason.FORCE_SIGNOUT_ALWAYS_ALLOWED_FOR_TEST);
    }

    private static void signOut(Profile profile, @SignoutReason int signoutReason) {
        ThreadUtils.assertOnBackgroundThread();
        CallbackHelper callbackHelper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    final SigninManager signinManager =
                            IdentityServicesProvider.get().getSigninManager(profile);
                    signinManager.runAfterOperationInProgress(
                            () ->
                                    signinManager.signOut(
                                            signoutReason, callbackHelper::notifyCalled));
                });
        try {
            callbackHelper.waitForOnly();
        } catch (TimeoutException e) {
            throw new RuntimeException("Timed out waiting for callback", e);
        }
    }

    /**
     * Simulates completing the device lock challenge for SigninFirstRunFragment.
     *
     * @param fragment The fragment under test.
     */
    // TODO(crbug.com/328117919): Delete this method after deleting sign-in tests for FRE on Auto.
    public static void completeAutoDeviceLockForFirstRunIfNeeded(SigninFirstRunFragment fragment) {
        if (!ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    return DeviceInfo.isAutomotive();
                })) {
            return;
        }

        onView(withId(R.id.device_lock_view)).check(matches(isDisplayed()));

        ThreadUtils.runOnUiThreadBlocking(() -> fragment.onDeviceLockReady());
    }

    /** Completes the device lock flow when on automotive devices. */
    public static void completeDeviceLockIfOnAutomotive(
            CustomDeviceLockActivityLauncher deviceLockActivityLauncher) {
        if (DeviceInfo.isAutomotive()) {
            completeDeviceLock(deviceLockActivityLauncher, true);
        }
    }

    /**
     * Completes or cancels the device lock flow, depending on whether the device lock was created.
     */
    public static void completeDeviceLock(
            CustomDeviceLockActivityLauncher deviceLockActivityLauncher,
            boolean deviceLockCreated) {
        assertTrue(DeviceInfo.isAutomotive());
        assertTrue(deviceLockActivityLauncher.isLaunched());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    deviceLockActivityLauncher.runCallback(
                            deviceLockCreated ? Activity.RESULT_OK : Activity.RESULT_CANCELED);
                });
    }

    private SigninTestUtil() {}
}
