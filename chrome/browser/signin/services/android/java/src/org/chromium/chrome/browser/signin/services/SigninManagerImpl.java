// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin.services;

import static org.chromium.build.NullUtil.assumeNonNull;

import androidx.annotation.MainThread;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.Callback;
import org.chromium.base.CallbackUtils;
import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.ObserverList;
import org.chromium.base.ThreadUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.prefs.LocalStatePrefs;
import org.chromium.chrome.browser.profiles.ProfileAttributesStorage;
import org.chromium.components.externalauth.ExternalAuthUtils;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.AccountManagerFacade;
import org.chromium.components.signin.AccountManagerFacadeProvider;
import org.chromium.components.signin.AccountUtils;
import org.chromium.components.signin.AccountsChangeObserver;
import org.chromium.components.signin.SigninFeatureMap;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.base.CoreAccountInfo;
import org.chromium.components.signin.identitymanager.AccountManagedStatusFinder;
import org.chromium.components.signin.identitymanager.AccountManagedStatusFinderOutcome;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.identitymanager.IdentityManager.RefreshTokensLoadingState;
import org.chromium.components.signin.identitymanager.IdentityMutator;
import org.chromium.components.signin.identitymanager.PrimaryAccountEligibility;
import org.chromium.components.signin.identitymanager.PrimaryAccountError;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.metrics.SignoutReason;
import org.chromium.google_apis.gaia.CoreAccountId;

import java.time.Duration;
import java.util.ArrayList;
import java.util.List;
import java.util.Objects;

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
class SigninManagerImpl implements SigninManager, AccountsChangeObserver {
    private static final String TAG = "SigninManager";

    private static final Duration MANAGED_STATUS_TIMEOUT = Duration.ofSeconds(10);

    /**
     * Address of the native Signin Manager android. This is not final, as destroy() updates this.
     */
    private long mNativeSigninManagerAndroid;

    private final AccountManagerFacade mAccountManagerFacade;
    private final IdentityManager mIdentityManager;
    private final IdentityMutator mIdentityMutator;
    private final ObserverList<SignInStateObserver> mSignInStateObservers = new ObserverList<>();
    private final List<Runnable> mCallbacksWaitingForPendingOperation = new ArrayList<>();
    private final PrefChangeRegistrar mPrefChangeRegistrar;
    private final PrefService mPrefService;
    private final SigninChecker mSigninChecker;

    /**
     * Will be set during the sign in process, and nulled out when there is not a pending sign in.
     * Needs to be null checked after ever async entry point because it can be nulled out at any
     * time by system accounts changing.
     */
    private @Nullable SignInState mSignInState;

    /** Set during sign-out process and nulled out once complete. */
    private @Nullable Runnable mSignOutCallback;

    /** Tracks whether deletion of browsing data is in progress. */
    private boolean mWipeUserDataInProgress;

    /**
     * Called by native to create an instance of SigninManager.
     *
     * @param nativeSigninManagerAndroid A pointer to native's SigninManagerAndroid.
     */
    @CalledByNative
    @VisibleForTesting
    static SigninManagerImpl create(
            long nativeSigninManagerAndroid,
            @JniType("PrefService*") PrefService prefService,
            @JniType("signin::IdentityManager*") IdentityManager identityManager,
            IdentityMutator identityMutator) {
        assert nativeSigninManagerAndroid != 0;
        assert prefService != null;
        assert identityManager != null;
        assert identityMutator != null;
        final SigninManagerImpl signinManager =
                new SigninManagerImpl(
                        nativeSigninManagerAndroid, prefService, identityManager, identityMutator);

        return signinManager;
    }

    private SigninManagerImpl(
            long nativeSigninManagerAndroid,
            PrefService prefService,
            IdentityManager identityManager,
            IdentityMutator identityMutator) {
        ThreadUtils.assertOnUiThread();
        mNativeSigninManagerAndroid = nativeSigninManagerAndroid;
        mPrefService = prefService;
        mIdentityManager = identityManager;
        mIdentityMutator = identityMutator;

        mAccountManagerFacade = AccountManagerFacadeProvider.getInstance();
        mAccountManagerFacade.addObserver(this);
        var accountsPromise = mAccountManagerFacade.getAccounts();
        if (accountsPromise.isFulfilled()) {
            onAccountsChanged();
        }
        mPrefChangeRegistrar = mPrefService.createPrefChangeRegistrar();
        mPrefChangeRegistrar.addObserver(Pref.SIGNIN_ALLOWED, this::notifySignInAllowedChanged);
        mSigninChecker = new SigninChecker(this, mPrefService);
    }

    /**
     * Triggered during SigninManagerAndroidWrapper's KeyedService::Shutdown. Drop references with
     * external services and native.
     */
    @VisibleForTesting
    @CalledByNative
    void destroy() {
        mSigninChecker.destroy();
        mAccountManagerFacade.removeObserver(this);
        mPrefChangeRegistrar.destroy();
        mNativeSigninManagerAndroid = 0;
    }

    SigninChecker getSigninCheckerForTesting() {
        return mSigninChecker;
    }

    /** Implements {@link AccountsChangeObserver}. */
    @Override
    public void onAccountsChanged() {
        var accountsPromise = mAccountManagerFacade.getAccounts();
        assert accountsPromise.isFulfilled();
        List<AccountInfo> accounts = accountsPromise.getResult();
        if (!didAccountsFetchSucceed() && accounts.isEmpty()) {
            // If the account fetch did not succeed, the AccountManagerFacade falls back to an empty
            // list.
            if (SigninFeatureMap.isEnabled(SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS)
                    && mIdentityManager.getRefreshTokensLoadingState()
                            == RefreshTokensLoadingState.IN_PROGRESS) {
                // TODO(crbug.com/572579970): This is a temporary solution to unblock the
                // launch of the feature. Currently, the failed state is handled by the Java layer.
                // That logic has to be moved to the native layer. That can affect on how the API
                // works here.
                mIdentityMutator.setRefreshTokensLoadingFailed();
            }
            return;
        }

        @Nullable AccountInfo primaryAccountInfo = mIdentityManager.getPrimaryAccountInfo();
        if (primaryAccountInfo == null) {
            seedThenReloadAllAccountsFromSystem(accounts, null);
            return;
        }
        if (AccountUtils.findAccountByGaiaId(accounts, primaryAccountInfo.getGaiaId()) != null) {
            // The primary account is still on the device, reseed accounts.
            seedThenReloadAllAccountsFromSystem(accounts, primaryAccountInfo.getId());
            return;
        }
        if (isOperationInProgress()) {
            // Re-check whether there's still a primary account after the current operation.
            runAfterOperationInProgress(this::onAccountsChanged);
        } else {
            // When the account is removed from the device, we should also uninstall its extensions.
            setUninstallAccountExtensionsOnSignout(true);

            // Sign out if the current primary account is no longer on the device.
            // {@link #signOut} will trigger the re-seeding in this case.
            signOut(SignoutReason.ACCOUNT_REMOVED_FROM_DEVICE);
        }
    }

    /**
     * Updates the email of the primary account stored in shared preferences to match the one used
     * by the native component. Sets the email of the primary account stored in shared preferences
     * to null in case the user is signed out.
     */
    private void maybeUpdateLegacyPrimaryAccountEmail() {
        AccountInfo accountInfo = mIdentityManager.getPrimaryAccountInfo();
        if (Objects.equals(
                AccountInfo.getEmailFrom(accountInfo),
                SigninPreferencesManager.getInstance().getLegacyPrimaryAccountEmail())) {
            return;
        }
        SigninPreferencesManager.getInstance()
                .setLegacyPrimaryAccountEmail(AccountInfo.getEmailFrom(accountInfo));
    }

    @Override
    public String extractDomainName(String accountEmail) {
        return SigninManagerImplJni.get().extractDomainName(accountEmail);
    }

    @Override
    public IdentityManager getIdentityManager() {
        return mIdentityManager;
    }

    @Override
    public boolean isSigninAllowed() {
        return mSignInState == null && isSigninAllowedIgnoringSigninInProgress();
    }

    /** Whether sign-in is allowed, not counting a sign-in that is already in progress. */
    private boolean isSigninAllowedIgnoringSigninInProgress() {
        return mPrefService.getBoolean(Pref.SIGNIN_ALLOWED)
                && mIdentityManager.getPrimaryAccountInfo() == null
                && isSigninSupported(/* requireUpdatedPlayServices= */ false);
    }

    @Override
    public boolean isSignOutAllowed() {
        return mSignOutCallback == null
                && mSignInState == null
                && mIdentityManager.getPrimaryAccountInfo() != null
                && mIdentityManager.isClearPrimaryAccountAllowed();
    }

    @Override
    public boolean isSigninSupported(boolean requireUpdatedPlayServices) {
        return isGooglePlayServicesAvailable(requireUpdatedPlayServices)
                && !isSigninBlockedByAddAccountRestriction();
    }

    private static boolean isGooglePlayServicesAvailable(boolean requireUpdatedPlayServices) {
        if (requireUpdatedPlayServices) {
            return ExternalAuthUtils.getInstance().canUseGooglePlayServices();
        }
        return !ExternalAuthUtils.getInstance()
                .isGooglePlayServicesMissing(ContextUtils.getApplicationContext());
    }

    /**
     * Returns whether sign-in can't work because the device has no accounts and doesn't allow
     * adding one. Returns false while the account list is loading, after a failed fetch, and when
     * sign-in is forced by policy, because the user must not use Chrome signed out then.
     */
    private boolean isSigninBlockedByAddAccountRestriction() {
        final var accountsPromise = mAccountManagerFacade.getAccounts();
        if (!accountsPromise.isFulfilled()
                || !didAccountsFetchSucceed()
                || !accountsPromise.getResult().isEmpty()) {
            return false;
        }
        if (LocalStatePrefs.get().getBoolean(Pref.FORCE_BROWSER_SIGNIN)) {
            return false;
        }
        return !canAddAccount();
    }

    @Override
    public boolean isSwitchAccountAllowed() {
        return mSignInState == null
                && mPrefService.getBoolean(Pref.SIGNIN_ALLOWED)
                && isSigninSupported(/* requireUpdatedPlayServices= */ false)
                && isSignOutAllowed();
    }

    @Override
    public @PrimaryAccountEligibility int getPrimaryAccountEligibility(CoreAccountId accountId) {
        ThreadUtils.assertOnUiThread();
        assert mNativeSigninManagerAndroid != 0;
        return SigninManagerImplJni.get()
                .getPrimaryAccountEligibility(mNativeSigninManagerAndroid, accountId);
    }

    @Override
    public boolean isPrimaryAccountEligibilityRestrictedByPolicy() {
        ThreadUtils.assertOnUiThread();
        assert mNativeSigninManagerAndroid != 0;
        return SigninManagerImplJni.get()
                .isPrimaryAccountEligibilityRestrictedByPolicy(mNativeSigninManagerAndroid);
    }

    @Override
    public void addSignInStateObserver(SignInStateObserver observer) {
        mSignInStateObservers.addObserver(observer);
    }

    @Override
    public void removeSignInStateObserver(SignInStateObserver observer) {
        mSignInStateObservers.removeObserver(observer);
    }

    private void notifySignInAllowedChanged() {
        PostTask.postTask(
                TaskTraits.UI_DEFAULT,
                () -> {
                    for (SignInStateObserver observer : mSignInStateObservers) {
                        observer.onSignInAllowedChanged();
                    }
                });
    }

    private void notifySignOutAllowedChanged() {
        PostTask.postTask(
                TaskTraits.UI_DEFAULT,
                () -> {
                    for (SignInStateObserver observer : mSignInStateObservers) {
                        observer.onSignOutAllowedChanged();
                    }
                });
    }

    // Notifies observers on the UI thread.
    @CalledByNative
    private void onPrimaryAccountEligibilityChanged() {
        PostTask.runOrPostTask(
                TaskTraits.UI_DEFAULT,
                () -> {
                    if (mNativeSigninManagerAndroid == 0) return;
                    for (final SignInStateObserver observer : mSignInStateObservers) {
                        observer.onPrimaryAccountEligibilityChanged();
                    }
                });
    }

    @Override
    public void signin(
            CoreAccountInfo coreAccountInfo,
            @SigninAccessPoint int accessPoint,
            SignInCallback callback) {
        signinInternal(SignInState.createForSignin(accessPoint, coreAccountInfo, callback));
    }

    @Override
    public void turnOnSyncForTesting(
            CoreAccountInfo coreAccountInfo, @SigninAccessPoint int accessPoint) {
        AccountInfo primaryAccountInfo = mIdentityManager.getPrimaryAccountInfo();
        assert primaryAccountInfo != null && primaryAccountInfo.equals(coreAccountInfo)
                : "Must be signed-in to turn on sync ";
        @PrimaryAccountError
        int primaryAccountError =
                mIdentityMutator.setPrimaryAccountWithSyncConsentForTesting(
                        coreAccountInfo.getId(), accessPoint, CallbackUtils.emptyRunnable());
        assert primaryAccountError == PrimaryAccountError.NO_ERROR
                : "Encountered error: " + primaryAccountError;
    }

    private void signinInternal(SignInState signInState) {
        if (signInState == null) {
            throw new IllegalArgumentException("SigninState shouldn't be null!");
        }
        if (mSignInState != null) {
            throw new IllegalStateException("Concurrent sign-ins are not allowed");
        }

        // The mSignInState must be updated prior to the async processing below, as this indicates
        // that a signin operation is in progress and prevents other sign in operations from being
        // started until this one completes (see {@link isOperationInProgress()}).
        mSignInState = signInState;

        // Sign-in can become disallowed after the caller checked isSigninAllowed(), for example
        // when policy disables it or another flow signs in first, so abort instead of throwing.
        if (!isSigninAllowedIgnoringSigninInProgress()) {
            Log.w(TAG, "Sign-in isn't allowed, aborting signin");
            abortSignIn();
            return;
        }

        // Retrieve the primary account and use it to seed and reload all accounts.
        if (!mAccountManagerFacade.getAccounts().isFulfilled()) {
            throw new IllegalStateException("Account information should be available on signin");
        }
        if (mSignInState == null || mSignInState.mCoreAccountInfo == null) {
            throw new IllegalStateException(
                    "The account should be on the device before it can be set as primary.");
        }
        notifySignInAllowedChanged();

        Log.d(TAG, "Checking if account has policy management enabled");
        mSignInState.mAppliedCloudPolicy = true;
        fetchAndApplyCloudPolicy(
                mSignInState.mCoreAccountInfo, this::finishSignInAfterPolicyEnforced);
    }

    /**
     * Finishes the sign-in flow. If the user is managed, the policy should be fetched and enforced
     * before calling this method.
     */
    private void finishSignInAfterPolicyEnforced() {
        assert mSignInState != null : "SigninState shouldn't be null!";
        assert !mIdentityManager.hasPrimaryAccount() : "The user should not be already signed in";

        // Retain the sign-in callback since pref commit callback will be called after sign-in is
        // considered completed and sign-in state is reset.
        final SignInCallback signInCallback = mSignInState.mCallback;
        // Checked right before setting the primary account, as another profile may have signed in
        // the account while this sign-in was in progress. This profile isn't signed in, so any
        // profile with this primary account is another profile.
        if (ChromeFeatureList.sAndroidMultiprofile.isEnabled()
                && ProfileAttributesStorage.get()
                        .isPrimaryAccountForAnyProfile(mSignInState.mCoreAccountInfo.getId())) {
            // TODO(crbug.com/565219205): Tell the user why the sign-in failed.
            abortSignIn();
            return;
        }
        @PrimaryAccountError
        int primaryAccountError =
                mIdentityMutator.setPrimaryAccount(
                        mSignInState.mCoreAccountInfo.getId(),
                        mSignInState.getAccessPoint(),
                        () -> {
                            Log.d(TAG, "Sign-in native prefs written.");
                            signInCallback.onPrefsCommitted();
                        });

        if (primaryAccountError != PrimaryAccountError.NO_ERROR) {
            Log.w(
                    TAG,
                    "SetPrimaryAccountError in IdentityManager: %d, aborting signin",
                    primaryAccountError);
            abortSignIn();
            return;
        }

        // Should be called after setting the primary account.
        maybeUpdateLegacyPrimaryAccountEmail();

        mSignInState.mCallback.onSignInComplete();

        Log.i(TAG, "Signin completed.");
        mSignInState = null;
        notifyCallbacksWaitingForOperation();
        notifySignInAllowedChanged();
        notifySignOutAllowedChanged();

        for (SignInStateObserver observer : mSignInStateObservers) {
            observer.onSignedIn();
        }
    }

    @Override
    @MainThread
    public void runAfterOperationInProgress(Runnable runnable) {
        ThreadUtils.assertOnUiThread();
        if (isOperationInProgress()) {
            mCallbacksWaitingForPendingOperation.add(runnable);
            return;
        }
        PostTask.postTask(TaskTraits.UI_DEFAULT, runnable);
    }

    /**
     * Whether an operation is in progress for which we should wait before scheduling users of
     * {@link runAfterOperationInProgress}.
     */
    private boolean isOperationInProgress() {
        ThreadUtils.assertOnUiThread();
        return mSignInState != null || mSignOutCallback != null || mWipeUserDataInProgress;
    }

    /**
     * Maybe notifies any callbacks registered via runAfterOperationInProgress().
     *
     * <p>The callbacks are notified in FIFO order, and each callback is only notified if there is
     * no outstanding work (either work which was outstanding at the time the callback was added, or
     * which was scheduled by subsequently dequeued callbacks).
     */
    private void notifyCallbacksWaitingForOperation() {
        ThreadUtils.assertOnUiThread();
        while (!mCallbacksWaitingForPendingOperation.isEmpty()) {
            if (isOperationInProgress()) return;
            Runnable callback = mCallbacksWaitingForPendingOperation.remove(0);
            PostTask.postTask(TaskTraits.UI_DEFAULT, callback);
        }
    }

    @Override
    public void setUninstallAccountExtensionsOnSignout(boolean uninstall) {
        SigninManagerImplJni.get()
                .setUninstallAccountExtensionsOnSignout(mNativeSigninManagerAndroid, uninstall);
    }

    @Override
    public boolean hasSignedInAccountExtensions() {
        return SigninManagerImplJni.get().hasSignedInAccountExtensions(mNativeSigninManagerAndroid);
    }

    @Override
    public void signOut(@SignoutReason int signoutSource, Runnable signOutCallback) {
        // Only one signOut at a time!
        assert mSignOutCallback == null;

        mSignOutCallback = signOutCallback;
        Log.i(TAG, "Signing out");

        mIdentityMutator.removePrimaryAccountButKeepTokens(signoutSource);

        var accountsPromise = mAccountManagerFacade.getAccounts();
        if (accountsPromise.isFulfilled()) {
            // If accounts are already available - we might need to re-seed them. If the primary
            // account disappears - we trigger a sign-out instead of re-seeding immediately.
            seedThenReloadAllAccountsFromSystem(accountsPromise.getResult(), null);
        }

        notifySignOutAllowedChanged();
        assumeNonNull(mSignOutCallback);
        Log.i(TAG, "Native signout complete");

        maybeUpdateLegacyPrimaryAccountEmail();

        SigninManagerImplJni.get()
                .wipeGoogleServiceWorkerCaches(mNativeSigninManagerAndroid, this::finishSignOut);
    }

    /**
     * Aborts the current sign in.
     *
     * <p>Package protected to allow dialog fragments to abort the signin flow.
     */
    private void abortSignIn() {
        // Ensure this function can only run once per signin flow.
        SignInState signInState = mSignInState;
        assert signInState != null;
        mSignInState = null;
        notifyCallbacksWaitingForOperation();

        RecordHistogram.recordEnumeratedHistogram(
                "Signin.SigninAbortedAccessPoint",
                signInState.getAccessPoint(),
                SigninAccessPoint.MAX_VALUE + 1);

        signInState.mCallback.onSignInAborted();

        if (signInState.mAppliedCloudPolicy) {
            stopApplyingCloudPolicy();
        }

        Log.d(TAG, "Signin flow aborted.");
        notifySignInAllowedChanged();
    }

    @VisibleForTesting
    void finishSignOut() {
        // Should be set at start of sign-out flow.
        assert mSignOutCallback != null;

        // After sign-out, reset the Sync promo show count, so the user will see Sync promos
        // again.
        ChromeSharedPreferences.getInstance()
                .writeInt(
                        ChromePreferenceKeys.SYNC_PROMO_SHOW_COUNT.createKey(
                                SigninPreferencesManager.SigninPromoAccessPointId.NTP),
                        0);
        Runnable signOutCallback = mSignOutCallback;
        mSignOutCallback = null;

        signOutCallback.run();
        notifyCallbacksWaitingForOperation();

        for (SignInStateObserver observer : mSignInStateObservers) {
            observer.onSignedOut();
        }
    }

    @Override
    public void isAccountManaged(
            @Nullable CoreAccountInfo account, final Callback<Boolean> callback) {
        if (account == null) throw new IllegalArgumentException("Account shouldn't be null!");

        Callback<Integer> finderCallback =
                (outcome) -> {
                    boolean isManaged =
                            outcome == AccountManagedStatusFinderOutcome.ENTERPRISE
                                    || outcome
                                            == AccountManagedStatusFinderOutcome
                                                    .ENTERPRISE_GOOGLE_DOT_COM;
                    callback.onResult(isManaged);
                };
        AccountManagedStatusFinder finder =
                new AccountManagedStatusFinder(
                        getIdentityManager(), account, finderCallback, MANAGED_STATUS_TIMEOUT);
        if (finder.getOutcome() != AccountManagedStatusFinderOutcome.PENDING) {
            finderCallback.onResult(finder.getOutcome());
        }
        // `destroy` for `finder` will be called automatically when the outcome is decided (or
        // when the timeout is reached).
    }

    private void seedThenReloadAllAccountsFromSystem(
            List<AccountInfo> accounts, @Nullable CoreAccountId primaryAccountId) {
        if (primaryAccountId != null
                && AccountUtils.findAccountByAccountId(accounts, primaryAccountId) == null) {
            throw new IllegalStateException(
                    "Primary account should exist in the list of accounts when seeding");
        }
        mIdentityMutator.seedAccountsThenReloadAllAccountsWithPrimaryAccount(
                accounts, primaryAccountId);
        // Should be called after re-seeding accounts to make sure that we get the new email.
        maybeUpdateLegacyPrimaryAccountEmail();
    }

    @Override
    public void wipeSyncUserData(Runnable wipeDataCallback) {
        assert !mWipeUserDataInProgress;
        mWipeUserDataInProgress = true;

        SigninManagerImplJni.get()
                .wipeProfileData(
                        mNativeSigninManagerAndroid,
                        () -> {
                            mWipeUserDataInProgress = false;
                            wipeDataCallback.run();
                            notifyCallbacksWaitingForOperation();
                        });
    }

    @Override
    public void setUserAcceptedAccountManagement(boolean acceptedAccountManagement) {
        SigninManagerImplJni.get()
                .setUserAcceptedAccountManagement(
                        mNativeSigninManagerAndroid, acceptedAccountManagement);
    }

    @Override
    public boolean getUserAcceptedAccountManagement() {
        return SigninManagerImplJni.get()
                .getUserAcceptedAccountManagement(mNativeSigninManagerAndroid);
    }

    @Override
    public boolean didAccountsFetchSucceed() {
        return mAccountManagerFacade.didAccountFetchSucceed();
    }

    @Override
    public boolean canAddAccount() {
        // The restriction is checked first on purpose, so that the feature is only queried, and
        // the device only enters the field trial, when adding accounts is blocked.
        return mAccountManagerFacade.isAddingAccountsAllowed()
                || !SigninFeatureMap.isEnabled(SigninFeatures.DISABLE_ADD_ACCOUNT_WHEN_RESTRICTED);
    }

    private void fetchAndApplyCloudPolicy(CoreAccountInfo account, final Runnable callback) {
        SigninManagerImplJni.get()
                .fetchAndApplyCloudPolicy(mNativeSigninManagerAndroid, account, callback);
    }

    private void stopApplyingCloudPolicy() {
        SigninManagerImplJni.get().stopApplyingCloudPolicy(mNativeSigninManagerAndroid);
    }

    /**
     * Contains all the state needed for signin. This forces signin flow state to be cleared
     * atomically, and all final fields to be set upon initialization.
     */
    private static class SignInState {
        private final @SigninAccessPoint Integer mAccessPoint;
        private final CoreAccountInfo mCoreAccountInfo;
        final SignInCallback mCallback;

        /** Whether this sign-in fetched and applied the account's cloud policy. */
        private boolean mAppliedCloudPolicy;

        /**
         * State for the sign-in flow that doesn't enable sync.
         *
         * @param accessPoint {@link SigninAccessPoint} that has initiated the sign-in.
         * @param coreAccountInfo The {@link CoreAccountInfo} to sign in with.
         * @param callback Called when the sign-in process finishes or is cancelled. Can be null.
         */
        static SignInState createForSignin(
                @SigninAccessPoint int accessPoint,
                CoreAccountInfo coreAccountInfo,
                SignInCallback callback) {
            return new SignInState(accessPoint, coreAccountInfo, callback);
        }

        private SignInState(
                @SigninAccessPoint Integer accessPoint,
                CoreAccountInfo coreAccountInfo,
                SignInCallback callback) {
            assert coreAccountInfo != null : "CoreAccountInfo must be set and valid to progress.";
            mAccessPoint = accessPoint;
            mCoreAccountInfo = coreAccountInfo;
            mCallback = callback;
        }

        /** Getter for the access point that initiated sign-in flow. */
        @SigninAccessPoint
        int getAccessPoint() {
            assert mAccessPoint != null : "Not going to enable sync - no access point!";
            return mAccessPoint;
        }
    }

    @NativeMethods
    interface Natives {
        @JniType("std::string")
        String extractDomainName(@JniType("std::string") String email);

        void fetchAndApplyCloudPolicy(
                long nativeSigninManagerAndroid,
                @JniType("CoreAccountInfo") CoreAccountInfo account,
                @JniType("base::RepeatingClosure") Runnable callback);

        void stopApplyingCloudPolicy(long nativeSigninManagerAndroid);

        void wipeProfileData(
                long nativeSigninManagerAndroid,
                @JniType("base::RepeatingClosure") Runnable callback);

        void wipeGoogleServiceWorkerCaches(
                long nativeSigninManagerAndroid,
                @JniType("base::RepeatingClosure") Runnable callback);

        void setUninstallAccountExtensionsOnSignout(
                long nativeSigninManagerAndroid, boolean uninstall);

        boolean hasSignedInAccountExtensions(long nativeSigninManagerAndroid);

        void setUserAcceptedAccountManagement(
                long nativeSigninManagerAndroid, boolean acceptedAccountManagement);

        boolean getUserAcceptedAccountManagement(long nativeSigninManagerAndroid);

        @JniType("signin::PrimaryAccountEligibility")
        @PrimaryAccountEligibility
        int getPrimaryAccountEligibility(
                long nativeSigninManagerAndroid, @JniType("CoreAccountId") CoreAccountId accountId);

        boolean isPrimaryAccountEligibilityRestrictedByPolicy(long nativeSigninManagerAndroid);
    }
}
