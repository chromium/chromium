// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin.services;

import androidx.annotation.MainThread;

import org.chromium.base.Callback;
import org.chromium.base.CallbackUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.components.signin.base.CoreAccountInfo;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.identitymanager.PrimaryAccountEligibility;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.metrics.SignoutReason;
import org.chromium.google_apis.gaia.CoreAccountId;

/**
 * Android wrapper of the SigninManager which provides access from the Java layer.
 *
 * <p>This class handles common paths during the sign-in and sign-out flows.
 *
 * <p>Only usable from the UI thread as the native SigninManager requires its access to be in the UI
 * thread.
 *
 * <p>See chrome/browser/android/signin/signin_manager_android.h for more details.
 */
@NullMarked
public interface SigninManager {
    /** A SignInStateObserver is notified when the user signs in to or out of Chrome. */
    interface SignInStateObserver {
        /** Invoked when the user has signed in to Chrome. */
        default void onSignedIn() {}

        /** Invoked when the user has signed out of Chrome. */
        default void onSignedOut() {}

        /**
         * Invoked once all startup checks are done and signing-in becomes allowed, or disallowed.
         */
        default void onSignInAllowedChanged() {}

        /** Notifies observers when {@link #isSignOutAllowed()} value changes. */
        default void onSignOutAllowedChanged() {}

        /**
         * Notifies observers when the results of {@link
         * #getPrimaryAccountEligibility(CoreAccountId)} and {@link
         * #isPrimaryAccountEligibilityRestrictedByPolicy()} may have changed.
         */
        default void onPrimaryAccountEligibilityChanged() {}
    }

    /** Callbacks for the sign-in flow. */
    interface SignInCallback {
        /**
         * Invoked after sign-in is completed successfully. Sign-in preferences may not be committed
         * yet.
         */
        default void onSignInComplete() {}

        /** Invoked after sign-in preferences are committed. */
        default void onPrefsCommitted() {}

        /** Invoked if the sign-in processes does not complete for any reason. */
        default void onSignInAborted() {}
    }

    /** Extracts the domain name of a given account's email. */
    String extractDomainName(String accountEmail);

    /**
     * @return IdentityManager used by SigninManager.
     */
    IdentityManager getIdentityManager();

    /**
     * Returns true if sign in flow can be started right away, meaning that:
     *
     * <p>1. No sign-in is in progress; 2. No account is already signed-in; 3. Sign-in is not
     * disabled manually via the settings toggle; 4. Sign-in is not disabled by policy; 5. Sign-in
     * is supported, see {@link #isSigninSupported(boolean)}.
     */
    @MainThread
    boolean isSigninAllowed();

    /**
     * Returns whether the user can sign-in (maybe after an update to Google Play services).
     *
     * <p>Returns false also when the device has no accounts and {@link #canAddAccount()} is false,
     * if sign-in isn't forced by policy. While the account list is loading, and after a failed
     * fetch, this case counts as supported.
     *
     * @param requireUpdatedPlayServices Indicates whether an updated version of play services is
     *     required or not.
     */
    @MainThread
    boolean isSigninSupported(boolean requireUpdatedPlayServices);

    /**
     * Returns true if switching to the given account is allowed, meaning that:
     *
     * <p>1. No sign-in is in progress; 2. Sign-in is not disabled manually via the settings toggle;
     * 3. Sign-in is not disabled by policy; 4. Sign-in is supported, see {@link
     * #isSigninSupported(boolean)}; 5. Sign out is allowed.
     */
    @MainThread
    boolean isSwitchAccountAllowed();

    /**
     * Returns whether the account with {@code accountId} can become Chrome's primary account.
     *
     * <p>This checks only the {@code RestrictSigninToPattern} policy, which restricts individual
     * accounts. It doesn't check whether sign-in is allowed at all, see {@link #isSigninAllowed()}.
     *
     * <p>If the account isn't known to {@link IdentityManager} (or has an empty email) and a policy
     * restricts primary accounts, returns {@link PrimaryAccountEligibility#NOT_ALLOWED_BY_POLICY}.
     */
    @MainThread
    @PrimaryAccountEligibility
    int getPrimaryAccountEligibility(CoreAccountId accountId);

    /**
     * Returns whether the {@code RestrictSigninToPattern} policy restricts which accounts can
     * become Chrome's primary account. When this returns false, {@link
     * #getPrimaryAccountEligibility(CoreAccountId)} doesn't return {@link
     * PrimaryAccountEligibility#NOT_ALLOWED_BY_POLICY} for any account.
     */
    @MainThread
    boolean isPrimaryAccountEligibilityRestrictedByPolicy();

    /**
     * Adds a {@link SignInStateObserver} to be notified when the user signs in or out of Chrome.
     */
    void addSignInStateObserver(SignInStateObserver observer);

    /**
     * Removes a {@link SignInStateObserver} to be notified when the user signs in or out of Chrome.
     */
    void removeSignInStateObserver(SignInStateObserver observer);

    /**
     * Starts the sign-in flow, and executes the callback when finished.
     *
     * <p>The sign-in flow goes through the following steps:
     *
     * <p>- Wait for accounts to be seeded. - Complete sign-in with the native IdentityManager. -
     * Call the callback if provided.
     *
     * <p>Throws if another sign-in is in progress. If sign-in isn't allowed for another reason (see
     * {@link #isSigninAllowed()}), the sign-in is aborted, and {@link
     * SignInCallback#onSignInAborted()} may be called before this method returns.
     *
     * @param coreAccountInfo The {@link CoreAccountInfo} to sign in to.
     * @param accessPoint {@link SigninAccessPoint} that initiated the sign-in flow.
     * @param callback Optional callback for when the sign-in process is finished.
     */
    void signin(
            CoreAccountInfo coreAccountInfo,
            @SigninAccessPoint int accessPoint,
            SignInCallback callback);

    /**
     * This method is used in existing native tests to test the old sync consent flow. New tests
     * should not use this method.
     *
     * @param coreAccountInfo The {@link CoreAccountInfo} to sign in to.
     * @param accessPoint {@link SigninAccessPoint} that initiated the sign-in flow.
     */
    @Deprecated
    void turnOnSyncForTesting(CoreAccountInfo coreAccountInfo, @SigninAccessPoint int accessPoint);

    /**
     * Schedules the runnable to be invoked after all sign-in, sign-out, or sync data wipe operation
     * is finished. If there's no operation is progress, posts the callback to the UI thread right
     * away.
     */
    @MainThread
    void runAfterOperationInProgress(Runnable runnable);

    /**
     * Returns true if sign out can be started now. Sign out can start if there is no sign in/out in
     * progress and there is a signed-in account.
     */
    boolean isSignOutAllowed();

    /**
     * Sets whether extensions associated with the account will be uninstalled during the next
     * sign-out event.
     */
    void setUninstallAccountExtensionsOnSignout(boolean uninstall);

    /** Returns true if there are extensions associated with the signed-in account. */
    boolean hasSignedInAccountExtensions();

    /** Invokes signOut with no callback. */
    default void signOut(@SignoutReason int signoutSource) {
        signOut(signoutSource, CallbackUtils.emptyRunnable());
    }

    /**
     * Signs out of Chrome. This method clears the signed-in username, stops sync and sends out a
     * sign-out notification on the native side.
     *
     * @param signoutSource describes the event driving the signout (e.g. {@link
     *     SignoutReason#USER_CLICKED_SIGNOUT_SETTINGS}).
     * @param signOutCallback Callback to notify when the sign-out is complete.
     */
    void signOut(@SignoutReason int signoutSource, Runnable signOutCallback);

    /**
     * Verifies if the account is managed. Callback may be called either synchronously or
     * asynchronously depending on the availability of the result.
     *
     * @param accountInfo A CoreAccountInfo representing the account.
     * @param callback The callback that will receive true if the account is managed, false
     *     otherwise.
     */
    void isAccountManaged(CoreAccountInfo accountInfo, Callback<Boolean> callback);

    /**
     * Wipes the user's bookmarks and sync data.
     *
     * <p>TODO(crbug.com/506130502): This API doesn't belong here and has weird behavior, replace
     * with direct calls to BrowsingDataBridge.
     *
     * <p>Callers should make this call within a runAfterOperationInProgress() call in order to
     * ensure serialization of wipe operations.
     *
     * @param wipeDataCallback A callback which will be called once the data is wiped.
     */
    @Deprecated
    void wipeSyncUserData(Runnable wipeDataCallback);

    /** Records that the user has accepted signing into a Managed Account. */
    void setUserAcceptedAccountManagement(boolean acceptedAccountManagement);

    /**
     * @return Whether the user has accepted signing into a Managed Account.
     */
    boolean getUserAcceptedAccountManagement();

    /** Returns whether fetching the list of accounts from the device eventually succeeded. */
    boolean didAccountsFetchSucceed();

    /**
     * Returns whether an account can be added to the device. Returns false when the device doesn't
     * allow adding accounts and the DisableAddAccountWhenRestricted feature is enabled. While that
     * feature is disabled, returns true also on such a device.
     */
    boolean canAddAccount();
}
