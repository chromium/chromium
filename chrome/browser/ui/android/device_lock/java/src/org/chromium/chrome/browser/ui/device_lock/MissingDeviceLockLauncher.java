// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.ui.device_lock;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.KeyguardManager;
import android.content.Context;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.build.annotations.EnsuresNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.autofill.PersonalDataManagerFactory;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.browsing_data.BrowsingDataBridge;
import org.chromium.chrome.browser.browsing_data.BrowsingDataType;
import org.chromium.chrome.browser.browsing_data.TimePeriod;
import org.chromium.chrome.browser.password_manager.PasswordStoreBridge;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.metrics.SignoutReason;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.util.concurrent.atomic.AtomicInteger;

@NullMarked
public class MissingDeviceLockLauncher {
    // Excludes `BrowsingDataType.TABS` to match the previous `ALL_DATA_TYPES` wipe behavior.
    private static final int[] BROWSING_DATA_TYPES_TO_CLEAR = {
        BrowsingDataType.HISTORY,
        BrowsingDataType.CACHE,
        BrowsingDataType.SITE_DATA,
        BrowsingDataType.PASSWORDS,
        BrowsingDataType.FORM_DATA,
        BrowsingDataType.SITE_SETTINGS,
    };

    private final Context mContext;
    private final Profile mProfile;
    private final ModalDialogManager mModalDialogManager;
    private @Nullable MissingDeviceLockCoordinator mMissingDeviceLockCoordinator;
    private @Nullable PasswordStoreBridge mPasswordStoreBridge;
    private boolean mWipeInProgress;

    /**
     * Launcher to show and handle the Missing Device Lock dialog to the user to prompt them to
     * recreate a device lock.
     *
     * @param context The context hosting the current activity.
     * @param profile The profile to clear data from.
     * @param modalDialogManager The {@link ModalDialogManager} to host the Missing Device Lock
     *     dialog.
     */
    public MissingDeviceLockLauncher(
            Context context, Profile profile, ModalDialogManager modalDialogManager) {
        mContext = context;
        mProfile = profile;
        mModalDialogManager = modalDialogManager;
    }

    /**
     * Prompts the user to recreate a device lock if one is expected but has been removed. If the
     * user chooses to proceed without a device lock, highly sensitive data will be deleted, with
     * the option to delete all personal data.
     *
     * @return The {@link MissingDeviceLockCoordinator} for the Missing Device Lock UI being shown.
     */
    public @Nullable MissingDeviceLockCoordinator checkPrivateDataIsProtectedByDeviceLock() {
        KeyguardManager keyguardManager =
                (KeyguardManager) mContext.getSystemService(Context.KEYGUARD_SERVICE);

        // If device lock is present, record that to show an alert if it is later removed.
        if (keyguardManager.isDeviceSecure()) {
            // Hide the Missing Device Lock dialog if a device lock has been set (as prompted).
            if (mMissingDeviceLockCoordinator != null) {
                mMissingDeviceLockCoordinator.hideDialog(
                        DialogDismissalCause.ACTION_ON_DIALOG_COMPLETED);
                mMissingDeviceLockCoordinator = null;
            }
            ChromeSharedPreferences.getInstance()
                    .writeBoolean(ChromePreferenceKeys.DEVICE_LOCK_SHOW_ALERT_IF_REMOVED, true);
            return null;
        }

        // If the device lock has been removed, prompt the user with the missing device lock UI.
        if (mMissingDeviceLockCoordinator == null
                && ChromeSharedPreferences.getInstance()
                        .readBoolean(
                                ChromePreferenceKeys.DEVICE_LOCK_SHOW_ALERT_IF_REMOVED, false)) {
            Runnable hideDeviceLockDialogRunnable =
                    () -> {
                        if (mMissingDeviceLockCoordinator != null) {
                            mMissingDeviceLockCoordinator.hideDialog(
                                    DialogDismissalCause.POSITIVE_BUTTON_CLICKED);
                        }
                    };
            Callback<Boolean> onContinueWithoutDeviceLock =
                    (wipeAllData) ->
                            ensureSignOutAndDeleteSensitiveData(
                                    hideDeviceLockDialogRunnable, wipeAllData);
            mMissingDeviceLockCoordinator =
                    new MissingDeviceLockCoordinator(
                            onContinueWithoutDeviceLock, mContext, mModalDialogManager);
            mMissingDeviceLockCoordinator.showDialog();
            return mMissingDeviceLockCoordinator;
        }

        return null;
    }

    /**
     * Signs out the user if applicable and deletes sensitive personal data.
     *
     * @param wipeDataCallback Callback to run after the data has been wiped.
     * @param wipeAllData Whether or not to wipe all personal data. If false, only passwords and
     *     credit cards will be deleted.
     */
    void ensureSignOutAndDeleteSensitiveData(Runnable wipeDataCallback, boolean wipeAllData) {
        if (mWipeInProgress || mProfile.shutdownStarted()) return;
        mWipeInProgress = true;
        SigninManager signinManager = IdentityServicesProvider.get().getSigninManager(mProfile);
        IdentityManager identityManager =
                IdentityServicesProvider.get().getIdentityManager(mProfile);
        assumeNonNull(signinManager);
        assumeNonNull(identityManager);

        signinManager.runAfterOperationInProgress(
                () -> {
                    if (mProfile.shutdownStarted()) {
                        mWipeInProgress = false;
                        return;
                    }
                    if (identityManager.getPrimaryAccountInfo() != null) {
                        signinManager.signOut(
                                SignoutReason.DEVICE_LOCK_REMOVED_ON_AUTOMOTIVE,
                                () -> wipeData(identityManager, wipeAllData, wipeDataCallback));
                    } else {
                        wipeData(identityManager, wipeAllData, wipeDataCallback);
                    }
                    ChromeSharedPreferences.getInstance()
                            .writeBoolean(
                                    ChromePreferenceKeys.DEVICE_LOCK_SHOW_ALERT_IF_REMOVED, false);
                });
    }

    private void wipeData(
            IdentityManager identityManager, boolean wipeAllData, Runnable wipeDataCallback) {
        if (mProfile.shutdownStarted()) {
            mWipeInProgress = false;
            return;
        }
        if (!wipeAllData) {
            deletePasswordsAndCreditCards();
            mWipeInProgress = false;
            wipeDataCallback.run();
            return;
        }
        // `BrowsingDataBridge` does not support deleting bookmarks or reading list entries on
        // Android, so clear both via `BookmarkModel` in parallel and invoke `wipeDataCallback` once
        // both operations complete.
        AtomicInteger remainingTasks = new AtomicInteger(2);
        Runnable onTaskComplete =
                () -> {
                    if (remainingTasks.decrementAndGet() == 0) {
                        mWipeInProgress = false;
                        wipeDataCallback.run();
                    }
                };
        BrowsingDataBridge.getForProfile(mProfile)
                .clearBrowsingData(
                        onTaskComplete::run, BROWSING_DATA_TYPES_TO_CLEAR, TimePeriod.ALL_TIME);
        BookmarkModel bookmarkModel = BookmarkModel.getForProfile(mProfile);
        bookmarkModel.finishLoadingBookmarkModel(
                () -> {
                    // Re-check sign-in state because `removeAllUserBookmarks()` also deletes
                    // account-scoped bookmarks and reading list entries if another flow signed in
                    // while waiting for the model to load.
                    if (!mProfile.shutdownStarted()
                            && identityManager.getPrimaryAccountInfo() == null) {
                        bookmarkModel.removeAllUserBookmarks();
                    }
                    onTaskComplete.run();
                });
    }

    void setPasswordStoreBridgeForTesting(PasswordStoreBridge passwordStoreBridge) {
        mPasswordStoreBridge = passwordStoreBridge;
    }

    @VisibleForTesting
    @EnsuresNonNull("mPasswordStoreBridge")
    PasswordStoreBridge getPasswordStoreBridge() {
        if (mPasswordStoreBridge == null) {
            mPasswordStoreBridge = new PasswordStoreBridge(mProfile);
        }
        return mPasswordStoreBridge;
    }

    private void deletePasswordsAndCreditCards() {
        getPasswordStoreBridge().clearAllPasswords();
        PersonalDataManagerFactory.getForProfile(mProfile).deleteAllLocalCreditCards();
    }

    /**
     * Set the Missing Device Lock coordinator for testing.
     *
     * @param missingDeviceLockCoordinator The coordinator to use for testing.
     */
    void setMissingDeviceLockCoordinatorForTesting(
            MissingDeviceLockCoordinator missingDeviceLockCoordinator) {
        mMissingDeviceLockCoordinator = missingDeviceLockCoordinator;
    }
}
