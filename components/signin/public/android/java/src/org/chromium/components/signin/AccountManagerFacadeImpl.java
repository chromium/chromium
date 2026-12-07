// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.signin;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.components.signin.AccountCapabilitiesConstants.IS_SUBJECT_TO_PARENTAL_CONTROLS_CAPABILITY_NAME;

import android.accounts.Account;
import android.accounts.AccountManager;
import android.app.Activity;
import android.app.admin.DevicePolicyManager;
import android.content.Intent;
import android.os.Bundle;
import android.os.SystemClock;
import android.os.UserManager;
import android.text.TextUtils;

import androidx.annotation.IntDef;
import androidx.annotation.MainThread;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.ObserverList;
import org.chromium.base.Promise;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TimeUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.task.AsyncTask;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.signin.AccountManagerDelegate.CapabilityResponse;
import org.chromium.components.signin.ConnectionRetry.AuthTask;
import org.chromium.components.signin.base.AccountCapabilities;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.base.CoreAccountInfo;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.google_apis.gaia.GaiaId;
import org.chromium.google_apis.gaia.GoogleServiceAuthError;
import org.chromium.google_apis.gaia.GoogleServiceAuthErrorState;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.concurrent.atomic.AtomicReference;

/** AccountManagerFacade wraps our access of AccountManager in Android. */
@NullMarked
public class AccountManagerFacadeImpl implements AccountManagerFacade {
    /**
     * Whether Android returned an add-account intent, and if not, which known blocker was active.
     * Recorded in Signin.Android.CreateAddAccountIntentResult. The blocker is inferred from the
     * device state when Android returns no intent, so it shows which known blocker was active, not
     * what Android reported as the cause.
     *
     * <p>These values are persisted to logs. Entries should not be renumbered and numeric values
     * should never be reused.
     */
    // LINT.IfChange(CreateAddAccountIntentResult)
    @VisibleForTesting
    @IntDef({
        CreateAddAccountIntentResult.NO_INTENT_OTHER,
        CreateAddAccountIntentResult.INTENT_CREATED,
        CreateAddAccountIntentResult.NO_INTENT_RESTRICTED,
        CreateAddAccountIntentResult.NO_INTENT_MANAGEMENT_DISABLED,
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface CreateAddAccountIntentResult {
        // Android returned no intent, and none of the known blockers below is active.
        int NO_INTENT_OTHER = 0;
        // Android returned an add-account intent.
        int INTENT_CREATED = 1;
        // Android returned no intent, and the user that Chrome runs as has the
        // DISALLOW_MODIFY_ACCOUNTS restriction.
        int NO_INTENT_RESTRICTED = 2;
        // Android returned no intent, and a device or profile owner disabled account management
        // for Google accounts with DevicePolicyManager#setAccountManagementDisabled.
        int NO_INTENT_MANAGEMENT_DISABLED = 3;
        int NUM_ENTRIES = 4;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:SigninAndroidCreateAddAccountIntentResult)

    /**
     * Whether adding accounts is blocked by the DISALLOW_MODIFY_ACCOUNTS user restriction, and
     * whether the device has any accounts. Recorded in Signin.Android.AddAccountRestrictionState.
     *
     * <p>These values are persisted to logs. Entries should not be renumbered and numeric values
     * should never be reused.
     */
    // LINT.IfChange(AddAccountRestrictionState)
    @VisibleForTesting
    @IntDef({
        AddAccountRestrictionState.ALLOWED_NO_ACCOUNTS,
        AddAccountRestrictionState.ALLOWED_WITH_ACCOUNTS,
        AddAccountRestrictionState.BLOCKED_NO_ACCOUNTS,
        AddAccountRestrictionState.BLOCKED_WITH_ACCOUNTS,
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface AddAccountRestrictionState {
        int ALLOWED_NO_ACCOUNTS = 0;
        int ALLOWED_WITH_ACCOUNTS = 1;
        int BLOCKED_NO_ACCOUNTS = 2;
        int BLOCKED_WITH_ACCOUNTS = 3;
        int NUM_ENTRIES = 4;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:SigninAndroidAddAccountRestrictionState)

    /**
     * The maximum amount of acceptable retries (for a total of MAXIMUM_RETRIES+1 attempts). *
     *
     * <p>WARNING: This is tied to the number of buckets of a UMA histogram and should therefore not
     * exceed 100.
     */
    @VisibleForTesting public static final int MAXIMUM_RETRIES = 5;

    // Prefix used to define the capability name for querying Identity services. This
    // prefix is not required for Android queries to GmsCore.
    private static final String ACCOUNT_CAPABILITY_NAME_PREFIX = "accountcapabilities/";

    // Time, in milliseconds, between two attempts to fetch the accounts.
    private static final long GET_ACCOUNTS_BACKOFF_DELAY = 1000L;

    private static final String OAUTH2_SCOPE_PREFIX = "oauth2:";

    private static final String TAG = "AccountManager";

    private final AccountManagerDelegate mDelegate;

    private final ObserverList<AccountsChangeObserver> mObservers = new ObserverList<>();

    private final AtomicReference<@Nullable List<Account>> mAllAccounts = new AtomicReference<>();
    private final AtomicReference<@Nullable List<PlatformAccount>> mAllPlatformAccounts =
            new AtomicReference<>();
    private final AtomicReference<@Nullable List<PatternMatcher>> mAccountRestrictionPatterns =
            new AtomicReference<>();
    private Promise<List<AccountInfo>> mAccountsPromise = new Promise<>();

    private int mNumberOfRetries;
    private boolean mDidAccountFetchSucceed;
    private boolean mDidAccountListFetchSucceed;

    private int mPendingTokenRequests;
    private @Nullable Runnable mTokenRequestsCompletedCallback;

    private boolean mDisallowTokenRequestsForTesting;

    /**
     * @param delegate the AccountManagerDelegate to use as a backend
     */
    public AccountManagerFacadeImpl(AccountManagerDelegate delegate) {
        ThreadUtils.assertOnUiThread();
        mDelegate = delegate;

        if (AccountManagerDelegate.isAccountManagerDelegateMigrationEnabled()) {
            mDelegate.attachAccountsChangeObserver(() -> onPlatformAccountsUpdated(null));
            onPlatformAccountsUpdated(null);
        } else {
            mDelegate.attachAccountsChangeObserver(() -> onAccountsUpdated(null));
            onAccountsUpdated(null);
        }
        new AccountRestrictionPatternReceiver(this::onAccountRestrictionPatternsUpdated);

        getAccounts()
                .then(
                        accounts -> {
                            RecordHistogram.recordExactLinearHistogram(
                                    "Signin.AndroidNumberOfDeviceAccounts", accounts.size(), 50);
                            recordAddAccountRestrictionState(!accounts.isEmpty());
                        });
    }

    /**
     * Adds an observer to receive accounts change notifications.
     *
     * @param observer the observer to add.
     */
    @Override
    public void addObserver(AccountsChangeObserver observer) {
        ThreadUtils.assertOnUiThread();
        boolean success = mObservers.addObserver(observer);
        assert success : "Observer already added!";
    }

    /**
     * Removes an observer that was previously added using {@link #addObserver}.
     * @param observer the observer to remove.
     */
    @Override
    public void removeObserver(AccountsChangeObserver observer) {
        ThreadUtils.assertOnUiThread();
        boolean success = mObservers.removeObserver(observer);
        assert success : "Can't find observer";
    }

    @MainThread
    @Override
    public Promise<List<AccountInfo>> getAccounts() {
        ThreadUtils.assertOnUiThread();
        return mAccountsPromise;
    }

    @MainThread
    @Override
    public void getAccessToken(
            CoreAccountInfo coreAccountInfo, String scope, GetAccessTokenCallback callback) {
        ThreadUtils.assertOnUiThread();
        assert coreAccountInfo != null;
        assert scope != null;

        if (mDisallowTokenRequestsForTesting) {
            callback.onGetTokenFailure(
                    new GoogleServiceAuthError(GoogleServiceAuthErrorState.REQUEST_CANCELED));
            return;
        }

        pendingRequestStarted();

        if (!AccountManagerDelegate.isAccountManagerDelegateMigrationEnabled()) {
            String oauth2Scope = OAUTH2_SCOPE_PREFIX + scope;
            ConnectionRetry.runAuthTask(
                    new AuthTask() {
                        @Override
                        public AccessTokenData run() throws AuthException {
                            return getAccessTokenAndRecordLatency(
                                    () ->
                                            mDelegate.getAccessToken(
                                                    CoreAccountInfo.getAndroidAccountFrom(
                                                            coreAccountInfo),
                                                    oauth2Scope));
                        }

                        @Override
                        public void onSuccess(@Nullable AccessTokenData token) {
                            assert token != null : "AccessTokenData must not be null on success.";
                            callback.onGetTokenSuccess(token);
                            pendingRequestFinished();
                        }

                        @Override
                        public void onFailure(GoogleServiceAuthError authError) {
                            callback.onGetTokenFailure(authError);
                            pendingRequestFinished();
                        }
                    });
            return;
        }

        getAccounts()
                .then(
                        _ -> {
                            getAccessTokenHelper(coreAccountInfo, scope, callback);
                        });
    }

    private void getAccessTokenHelper(
            CoreAccountInfo coreAccountInfo, String scope, GetAccessTokenCallback callback) {
        PlatformAccount platformAccount = getPlatformAccount(coreAccountInfo.getGaiaId());
        if (platformAccount == null) {
            callback.onGetTokenFailure(
                    new GoogleServiceAuthError(GoogleServiceAuthErrorState.ACCOUNT_NOT_FOUND));
            pendingRequestFinished();
            return;
        }

        ConnectionRetry.runAuthTask(
                new AuthTask() {
                    @Override
                    public AccessTokenData run() throws AuthException {
                        return getAccessTokenAndRecordLatency(
                                () ->
                                        mDelegate.getAccessTokenForPlatformAccount(
                                                platformAccount, scope));
                    }

                    @Override
                    public void onSuccess(@Nullable AccessTokenData token) {
                        assert token != null : "AccessTokenData must not be null on success.";
                        callback.onGetTokenSuccess(token);
                        pendingRequestFinished();
                    }

                    @Override
                    public void onFailure(GoogleServiceAuthError authError) {
                        callback.onGetTokenFailure(authError);
                        pendingRequestFinished();
                    }
                });
    }

    /** A call to the system account manager that returns an access token. */
    private interface AccessTokenCall {
        AccessTokenData run() throws AuthException;
    }

    /**
     * Runs {@code call} and records its duration in
     * Signin.Android.SystemAccountManagerAccessTokenLatency.{Success,Failure}. Each call is
     * recorded separately, so retries done by {@link ConnectionRetry} are recorded as separate
     * samples.
     */
    private static AccessTokenData getAccessTokenAndRecordLatency(AccessTokenCall call)
            throws AuthException {
        // uptimeMillis() to match base::TimeTicks (CLOCK_MONOTONIC, which excludes deep sleep)
        // used by the native Signin.AccessTokenFetch.Latency histograms.
        final long startTimeMs = TimeUtils.uptimeMillis();
        try {
            AccessTokenData token = call.run();
            recordSystemAccountManagerLatency(/* success= */ true, startTimeMs);
            return token;
        } catch (AuthException e) {
            recordSystemAccountManagerLatency(/* success= */ false, startTimeMs);
            throw e;
        }
    }

    private static void recordSystemAccountManagerLatency(boolean success, long startTimeMs) {
        RecordHistogram.recordMediumTimesHistogram(
                "Signin.Android.SystemAccountManagerAccessTokenLatency."
                        + (success ? "Success" : "Failure"),
                TimeUtils.uptimeMillis() - startTimeMs);
    }

    private void pendingRequestStarted() {
        ThreadUtils.assertOnUiThread();
        mPendingTokenRequests++;
    }

    private void pendingRequestFinished() {
        ThreadUtils.assertOnUiThread();
        mPendingTokenRequests--;
        assert mPendingTokenRequests >= 0;
        if (mPendingTokenRequests == 0 && mTokenRequestsCompletedCallback != null) {
            Runnable callback = mTokenRequestsCompletedCallback;
            mTokenRequestsCompletedCallback = null;
            callback.run();
        }
    }

    @Override
    public void invalidateAccessToken(String accessToken, @Nullable Runnable completedRunnable) {
        ThreadUtils.assertOnUiThread();
        if (TextUtils.isEmpty(accessToken) || mDisallowTokenRequestsForTesting) {
            // TODO(https://crbug.com/366403142): Replace isEmpty check with an exception.
            if (completedRunnable != null) {
                completedRunnable.run();
            }
            return;
        }
        ConnectionRetry.runAuthTask(
                new AuthTask() {
                    @Override
                    public @Nullable AccessTokenData run() throws AuthException {
                        if (AccountManagerDelegate.isAccountManagerDelegateMigrationEnabled()) {
                            mDelegate.invalidateAccessTokenForPlatformAccount(accessToken);
                            return null;
                        }

                        mDelegate.invalidateAccessToken(accessToken);
                        return null;
                    }

                    @Override
                    public void onSuccess(@Nullable AccessTokenData ignored) {
                        if (completedRunnable != null) {
                            completedRunnable.run();
                        }
                    }

                    @Override
                    public void onFailure(GoogleServiceAuthError ignored) {
                        if (completedRunnable != null) {
                            completedRunnable.run();
                        }
                    }
                });
    }

    @Override
    public void waitForPendingTokenRequestsToComplete(Runnable requestsCompletedCallback) {
        ThreadUtils.assertOnUiThread();
        assert mTokenRequestsCompletedCallback == null;
        if (mPendingTokenRequests == 0) {
            requestsCompletedCallback.run();
            return;
        }
        // The callback will be invoked when the all pending token requests are finished.
        mTokenRequestsCompletedCallback = requestsCompletedCallback;
    }

    @Override
    public void checkIsSubjectToParentalControls(
            CoreAccountInfo coreAccountInfo, ChildAccountStatusListener listener) {
        ThreadUtils.assertOnUiThread();
        if (!AccountManagerDelegate.isAccountManagerDelegateMigrationEnabled()) {
            new AsyncTask<Boolean>() {
                @Override
                public Boolean doInBackground() {
                    Account account = CoreAccountInfo.getAndroidAccountFrom(coreAccountInfo);
                    @CapabilityResponse
                    int capability =
                            mDelegate.hasCapability(
                                    account,
                                    getAndroidCapabilityName(
                                            IS_SUBJECT_TO_PARENTAL_CONTROLS_CAPABILITY_NAME));
                    return capability == CapabilityResponse.YES;
                }

                @Override
                protected void onPostExecute(Boolean isSubjectToParentalControls) {
                    // TODO(crbug.com/40201126): rework this interface to avoid passing a null
                    // account.
                    listener.onStatusReady(
                            isSubjectToParentalControls,
                            isSubjectToParentalControls ? coreAccountInfo : null);
                }
            }.executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);
            return;
        }

        // Wait for list of accounts to be available before checking capabilities.
        getAccounts()
                .then(
                        _ -> {
                            checkIsSubjectToParentalControlsHelper(coreAccountInfo, listener);
                        });
    }

    private void checkIsSubjectToParentalControlsHelper(
            CoreAccountInfo coreAccountInfo, ChildAccountStatusListener listener) {
        assert AccountManagerDelegate.isAccountManagerDelegateMigrationEnabled();
        @Nullable PlatformAccount account = getPlatformAccount(coreAccountInfo.getGaiaId());
        if (account == null) {
            listener.onStatusReady(false, null);
            return;
        }

        new AsyncTask<Boolean>() {
            @Override
            public Boolean doInBackground() {
                @CapabilityResponse
                int capability =
                        mDelegate.fetchCapability(
                                account,
                                getAndroidCapabilityName(
                                        IS_SUBJECT_TO_PARENTAL_CONTROLS_CAPABILITY_NAME));
                return capability == CapabilityResponse.YES;
            }

            @Override
            protected void onPostExecute(Boolean isSubjectToParentalControls) {
                listener.onStatusReady(
                        isSubjectToParentalControls,
                        isSubjectToParentalControls ? coreAccountInfo : null);
            }
        }.executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);
    }

    /**
     * @param coreAccountInfo The account used to look up capabilities.
     * @return A {@link Promise} for the {@link AccountCapabilities} of the given account.
     */
    @Override
    public Promise<AccountCapabilities> getAccountCapabilities(CoreAccountInfo coreAccountInfo) {
        // TODO(crbug.com/436520680): Remove non signin uses of getAccountCapabilities.
        ThreadUtils.assertOnUiThread();

        Promise<AccountCapabilities> accountCapabilitiesPromise = new Promise<>();
        if (!AccountManagerDelegate.isAccountManagerDelegateMigrationEnabled()) {
            new AsyncTask<AccountCapabilities>() {
                @Override
                public AccountCapabilities doInBackground() {
                    Map<String, Integer> capabilitiesResponse = new HashMap<>();
                    for (String capabilityName :
                            AccountCapabilitiesConstants.SUPPORTED_ACCOUNT_CAPABILITY_NAMES) {
                        @CapabilityResponse
                        int capability =
                                mDelegate.hasCapability(
                                        CoreAccountInfo.getAndroidAccountFrom(coreAccountInfo),
                                        getAndroidCapabilityName(capabilityName));
                        capabilitiesResponse.put(capabilityName, capability);
                    }
                    return AccountCapabilities.parseFromCapabilitiesResponse(capabilitiesResponse);
                }

                @Override
                protected void onPostExecute(AccountCapabilities result) {
                    accountCapabilitiesPromise.fulfill(result);
                }
            }.executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);

            return accountCapabilitiesPromise;
        }

        getAccounts()
                .then(
                        _ -> {
                            fetchCapabilitiesHelper(coreAccountInfo, accountCapabilitiesPromise);
                        });
        return accountCapabilitiesPromise;
    }

    private void fetchCapabilitiesHelper(
            CoreAccountInfo coreAccountInfo,
            Promise<AccountCapabilities> accountCapabilitiesPromise) {
        assert AccountManagerDelegate.isAccountManagerDelegateMigrationEnabled();

        @Nullable PlatformAccount account = getPlatformAccount(coreAccountInfo.getGaiaId());
        if (account == null) {
            // if there is no account, the capabilities will be empty.
            return;
        }

        new AsyncTask<AccountCapabilities>() {
            @Override
            public AccountCapabilities doInBackground() {
                Map<String, Integer> capabilitiesResponse = new HashMap<>();
                for (String capabilityName :
                        AccountCapabilitiesConstants.SUPPORTED_ACCOUNT_CAPABILITY_NAMES) {
                    @CapabilityResponse
                    int capability =
                            mDelegate.fetchCapability(
                                    assumeNonNull(account),
                                    getAndroidCapabilityName(capabilityName));
                    capabilitiesResponse.put(capabilityName, capability);
                }
                return AccountCapabilities.parseFromCapabilitiesResponse(capabilitiesResponse);
            }

            @Override
            protected void onPostExecute(AccountCapabilities result) {
                accountCapabilitiesPromise.fulfill(result);
            }
        }.executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);
    }

    @Nullable
    private PlatformAccount getPlatformAccount(GaiaId gaiaId) {
        assert getAccounts().isFulfilled();
        if (mAllPlatformAccounts.get() == null) {
            return null;
        }

        for (PlatformAccount account : assumeNonNull(mAllPlatformAccounts.get())) {
            if (Objects.equals(account.getId(), gaiaId)) {
                return account;
            }
        }

        return null;
    }

    /**
     * Creates an intent that will ask the user to add a new account to the device. See {@link
     * AccountManager#addAccount} for details.
     *
     * @param prefilledEmail The email address to prefill in the add account flow, or null if no
     *     email should be prefilled.
     * @param callback The callback to get the created intent. Will be invoked on the main thread.
     *     If there is an issue while creating the intent, callback will receive null.
     */
    @Override
    public void createAddAccountIntent(
            @Nullable String prefilledEmail, Callback<@Nullable Intent> callback) {
        RecordUserAction.record("Signin_AddAccountToDevice");
        mDelegate.createAddAccountIntent(
                prefilledEmail,
                intent -> {
                    recordCreateAddAccountIntentResult(intent != null);
                    callback.onResult(intent);
                });
    }

    @Override
    public boolean isAddingAccountsAllowed() {
        final @Nullable UserManager userManager =
                ContextUtils.getApplicationContext().getSystemService(UserManager.class);
        return userManager == null
                || !userManager.hasUserRestriction(UserManager.DISALLOW_MODIFY_ACCOUNTS);
    }

    @Override
    public void updateCredentials(
            CoreAccountId accountId, Activity activity, @Nullable Callback<Boolean> callback) {
        ThreadUtils.assertOnUiThread();
        assert accountId != null;
        getAccounts()
                .then(
                        accounts -> {
                            updateCredentialsInternal(accounts, accountId, activity, callback);
                        });
    }

    private void updateCredentialsInternal(
            List<AccountInfo> accounts,
            CoreAccountId accountId,
            Activity activity,
            @Nullable Callback<Boolean> callback) {
        var accountInfo = AccountUtils.findAccountByAccountId(accounts, accountId);
        if (accountInfo == null) {
            if (callback != null) {
                callback.onResult(false);
            }
            return;
        }
        mDelegate.updateCredentials(
                AccountUtils.createAccountFromEmail(accountInfo.getEmail()),
                activity,
                (success) -> {
                    if (AccountManagerDelegate.isAccountManagerDelegateMigrationEnabled()) {
                        onPlatformAccountsUpdated(
                                () -> {
                                    if (callback != null) {
                                        callback.onResult(success);
                                    }
                                });
                    } else {
                        onAccountsUpdated(
                                () -> {
                                    if (callback != null) {
                                        callback.onResult(success);
                                    }
                                });
                    }
                });
    }

    @Override
    public void confirmCredentials(
            CoreAccountId accountId,
            @Nullable Activity activity,
            Callback<@Nullable Bundle> callback) {
        ThreadUtils.assertOnUiThread();
        assert accountId != null;

        getAccounts()
                .then(
                        accounts -> {
                            var accountInfo =
                                    AccountUtils.findAccountByAccountId(accounts, accountId);
                            if (accountInfo == null) {
                                callback.onResult(null);
                                return;
                            }
                            mDelegate.confirmCredentials(
                                    AccountInfo.getAndroidAccountFrom(accountInfo),
                                    activity,
                                    callback);
                        });
    }

    @Override
    public boolean didAccountFetchSucceed() {
        return mDidAccountFetchSucceed;
    }

    /** Fetches gaia ids, creates account objects and updates {@link #mAccountsPromise}. */
    @MainThread
    private void fetchGaiaIdsAndUpdateCoreAccountInfos(@Nullable Runnable callback) {
        assert !AccountManagerDelegate.isAccountManagerDelegateMigrationEnabled();
        ThreadUtils.assertOnUiThread();
        new GetAccountAsyncTask(getFilteredAccountEmails(), callback)
                .executeOnExecutor(AsyncTask.SERIAL_EXECUTOR);
    }

    @VisibleForTesting
    void onAccountsUpdated(@Nullable Runnable callback) {
        assert !AccountManagerDelegate.isAccountManagerDelegateMigrationEnabled();
        ThreadUtils.assertOnUiThread();
        new AsyncTask<@Nullable List<Account>>() {
            private volatile boolean mHasSecurityException;

            @Override
            protected @Nullable List<Account> doInBackground() {
                try {
                    return Collections.unmodifiableList(
                            Arrays.asList(mDelegate.getAccountsSynchronous()));
                } catch (AccountManagerDelegateException delegateException) {
                    Log.e(TAG, "Error fetching accounts from the delegate.", delegateException);
                    return null;
                } catch (SecurityException e) {
                    // Fail fast without retrying: GMSCore SecurityExceptions (e.g.
                    // MasqueradeException on Xiaomi/Redmi/POCO MIUI/HyperOS Dual Apps
                    // user 999) are terminal for the user profile, so retrying only delays
                    // startup. https://crbug.com/591092693
                    Log.w(TAG, "SecurityException fetching accounts from the delegate.", e);
                    mHasSecurityException = true;
                    return null;
                }
            }

            @Override
            protected void onPostExecute(@Nullable List<Account> allAccounts) {
                mDidAccountListFetchSucceed = true;
                if (allAccounts == null) {
                    mDidAccountListFetchSucceed = false;
                    if (!mHasSecurityException && shouldRetry()) {
                        // Wait for a fixed amount of time then try to fetch the accounts again.
                        PostTask.postDelayedTask(
                                TaskTraits.UI_USER_VISIBLE,
                                () -> {
                                    onAccountsUpdated(callback);
                                },
                                GET_ACCOUNTS_BACKOFF_DELAY);
                        return;
                    } else {
                        // We shouldn't wait indefinitely for the account fetching to succeed, at it
                        // might block certain features. Fall back to an empty list to allow the
                        // user to proceed.
                        allAccounts = mAllAccounts.get() == null ? List.of() : mAllAccounts.get();
                    }
                }
                if (mNumberOfRetries != 0) {
                    RecordHistogram.recordBooleanHistogram(
                            "Signin.GetAccountsBackoffSuccess", mDidAccountListFetchSucceed);
                    if (mDidAccountListFetchSucceed) {
                        RecordHistogram.recordExactLinearHistogram(
                                "Signin.GetAccountsBackoffRetries",
                                mNumberOfRetries,
                                MAXIMUM_RETRIES + 1);
                    }
                }
                mNumberOfRetries = 0;
                mAllAccounts.set(allAccounts);
                updateAccounts(callback);
            }
        }.executeOnExecutor(AsyncTask.SERIAL_EXECUTOR);
    }

    @VisibleForTesting
    void onPlatformAccountsUpdated(@Nullable Runnable callback) {
        assert AccountManagerDelegate.isAccountManagerDelegateMigrationEnabled();
        ThreadUtils.assertOnUiThread();
        new AsyncTask<@Nullable List<PlatformAccount>>() {
            private volatile boolean mHasSecurityException;

            @Override
            protected @Nullable List<PlatformAccount> doInBackground() {
                try {
                    return mDelegate.getPlatformAccountsSynchronous();
                } catch (AccountManagerDelegateException delegateException) {
                    Log.e(TAG, "Error fetching accounts from the delegate.", delegateException);
                    return null;
                } catch (SecurityException e) {
                    // Fail fast without retrying if a delegate throws SecurityException
                    // directly (matching onAccountsUpdated). GMS-backed delegates using
                    // Tasks.await currently wrap Task failures in
                    // AccountManagerDelegateException unless unwrapped in the delegate.
                    // https://crbug.com/591092693
                    Log.w(TAG, "SecurityException fetching accounts from the delegate.", e);
                    mHasSecurityException = true;
                    return null;
                }
            }

            @Override
            protected void onPostExecute(@Nullable List<PlatformAccount> allAccounts) {
                mDidAccountFetchSucceed = true;
                if (allAccounts == null) {
                    mDidAccountFetchSucceed = false;
                    if (!mHasSecurityException && shouldRetry()) {
                        // Wait for a fixed amount of time then try to fetch the accounts again.
                        PostTask.postDelayedTask(
                                TaskTraits.UI_USER_VISIBLE,
                                () -> {
                                    onPlatformAccountsUpdated(callback);
                                },
                                GET_ACCOUNTS_BACKOFF_DELAY);
                        return;
                    } else {
                        // We shouldn't wait indefinitely for the account fetching to succeed, at it
                        // might block certain features. Fall back to an empty list to allow the
                        // user to proceed.
                        allAccounts =
                                mAllPlatformAccounts.get() == null
                                        ? List.of()
                                        : mAllPlatformAccounts.get();
                    }
                }
                if (mNumberOfRetries != 0) {
                    RecordHistogram.recordBooleanHistogram(
                            "Signin.GetAccountsBackoffSuccess", mDidAccountFetchSucceed);
                    if (mDidAccountFetchSucceed) {
                        RecordHistogram.recordExactLinearHistogram(
                                "Signin.GetAccountsBackoffRetries",
                                mNumberOfRetries,
                                MAXIMUM_RETRIES + 1);
                    }
                }
                mNumberOfRetries = 0;
                mAllPlatformAccounts.set(allAccounts);
                updateAccountInfos(callback);
            }
        }.executeOnExecutor(AsyncTask.SERIAL_EXECUTOR);
    }

    private boolean shouldRetry() {
        if (mNumberOfRetries < MAXIMUM_RETRIES) {
            mNumberOfRetries += 1;
            return true;
        }
        return false;
    }

    private void onAccountRestrictionPatternsUpdated(List<PatternMatcher> patternMatchers) {
        mAccountRestrictionPatterns.set(patternMatchers);
        if (AccountManagerDelegate.isAccountManagerDelegateMigrationEnabled()) {
            updateAccountInfos(null);
            return;
        }
        updateAccounts(null);
    }

    @MainThread
    private void updateAccounts(@Nullable Runnable callback) {
        assert !AccountManagerDelegate.isAccountManagerDelegateMigrationEnabled();
        if (mAllAccounts.get() == null || mAccountRestrictionPatterns.get() == null) {
            return;
        }
        fetchGaiaIdsAndUpdateCoreAccountInfos(callback);
    }

    @MainThread
    private void updateAccountInfos(@Nullable Runnable callback) {
        assert AccountManagerDelegate.isAccountManagerDelegateMigrationEnabled();

        if (mAllPlatformAccounts.get() == null || mAccountRestrictionPatterns.get() == null) {
            return;
        }

        List<AccountInfo> accounts = new ArrayList<>();
        for (PlatformAccount account : getFilteredPlatformAccounts()) {
            accounts.add(new AccountInfo.Builder(account.getEmail(), account.getId()).build());
        }

        if (mAccountsPromise.isFulfilled()) {
            mAccountsPromise = Promise.fulfilled(accounts);
        } else {
            mAccountsPromise.fulfill(accounts);
        }

        for (AccountsChangeObserver observer : mObservers) {
            observer.onAccountsChanged();
        }

        if (callback != null) {
            callback.run();
        }
    }

    private List<PlatformAccount> getFilteredPlatformAccounts() {
        assert AccountManagerDelegate.isAccountManagerDelegateMigrationEnabled();
        List<PlatformAccount> filteredAccounts = new ArrayList<>();
        List<PatternMatcher> restrictions = assumeNonNull(mAccountRestrictionPatterns.get());
        for (PlatformAccount account : assumeNonNull(mAllPlatformAccounts.get())) {
            String email = account.getEmail();
            boolean matches = restrictions.isEmpty();
            for (PatternMatcher matcher : restrictions) {
                if (matches) {
                    break;
                }
                matches = matcher.matches(email);
            }
            if (matches) {
                filteredAccounts.add(account);
            }
        }

        return filteredAccounts;
    }

    private List<String> getFilteredAccountEmails() {
        assert !AccountManagerDelegate.isAccountManagerDelegateMigrationEnabled();
        List<String> ret = new ArrayList<>();
        List<PatternMatcher> restrictions = mAccountRestrictionPatterns.get();
        assumeNonNull(restrictions);
        for (Account account : assumeNonNull(mAllAccounts.get())) {
            String name = account.name;
            boolean matches = restrictions.isEmpty();
            for (PatternMatcher matcher : restrictions) {
                if (matches) {
                    break;
                }
                matches = matcher.matches(name);
            }
            if (matches) {
                ret.add(name);
            }
        }
        return ret;
    }

    /**
     * @param capabilityName the name of the capability used to query Identity services.
     * @return the name of the capability used to query GmsCore.
     */
    static String getAndroidCapabilityName(String capabilityName) {
        if (capabilityName.startsWith(ACCOUNT_CAPABILITY_NAME_PREFIX)) {
            return capabilityName.substring(ACCOUNT_CAPABILITY_NAME_PREFIX.length());
        }
        return capabilityName;
    }

    public void resetAccountsForTesting() {
        mAccountsPromise = new Promise<>();
        mAllAccounts.set(null);
        if (AccountManagerDelegate.isAccountManagerDelegateMigrationEnabled()) {
            updateAccountInfos(null);
            return;
        }
        updateAccounts(null);
    }

    @Override
    public void disallowTokenRequestsForTesting() {
        ThreadUtils.assertOnUiThread();
        mDisallowTokenRequestsForTesting = true;
    }

    /**
     * Records Signin.Android.AddAccountRestrictionState for the first account list loaded by this
     * instance. Does nothing if loading the accounts failed, because in that case the account list
     * is an empty fallback and must not be counted as "no accounts".
     *
     * @param hasAccounts Whether the loaded account list contains at least one account.
     */
    private void recordAddAccountRestrictionState(boolean hasAccounts) {
        if (!mDidAccountFetchSucceed) {
            return;
        }

        final @AddAccountRestrictionState int state;
        if (isAddingAccountsAllowed()) {
            state =
                    hasAccounts
                            ? AddAccountRestrictionState.ALLOWED_WITH_ACCOUNTS
                            : AddAccountRestrictionState.ALLOWED_NO_ACCOUNTS;
        } else {
            state =
                    hasAccounts
                            ? AddAccountRestrictionState.BLOCKED_WITH_ACCOUNTS
                            : AddAccountRestrictionState.BLOCKED_NO_ACCOUNTS;
        }
        RecordHistogram.recordEnumeratedHistogram(
                "Signin.Android.AddAccountRestrictionState",
                state,
                AddAccountRestrictionState.NUM_ENTRIES);
    }

    /**
     * Records Signin.Android.CreateAddAccountIntentResult. If Android returned no intent, the
     * DISALLOW_MODIFY_ACCOUNTS restriction is checked first, so NO_INTENT_RESTRICTED is recorded
     * even if Google account management is also disabled.
     *
     * @param intentCreated Whether Android returned an add-account intent.
     */
    private void recordCreateAddAccountIntentResult(boolean intentCreated) {
        final @CreateAddAccountIntentResult int result;
        if (intentCreated) {
            result = CreateAddAccountIntentResult.INTENT_CREATED;
        } else if (!isAddingAccountsAllowed()) {
            result = CreateAddAccountIntentResult.NO_INTENT_RESTRICTED;
        } else if (isGoogleAccountManagementDisabled()) {
            result = CreateAddAccountIntentResult.NO_INTENT_MANAGEMENT_DISABLED;
        } else {
            result = CreateAddAccountIntentResult.NO_INTENT_OTHER;
        }
        RecordHistogram.recordEnumeratedHistogram(
                "Signin.Android.CreateAddAccountIntentResult",
                result,
                CreateAddAccountIntentResult.NUM_ENTRIES);
    }

    /**
     * Returns whether a device or profile owner disabled account management for Google accounts.
     */
    private static boolean isGoogleAccountManagementDisabled() {
        // Null on devices without FEATURE_DEVICE_ADMIN.
        final @Nullable DevicePolicyManager devicePolicyManager =
                ContextUtils.getApplicationContext().getSystemService(DevicePolicyManager.class);
        if (devicePolicyManager == null) {
            return false;
        }
        final String @Nullable [] disabledAccountTypes =
                devicePolicyManager.getAccountTypesWithManagementDisabled();
        return disabledAccountTypes != null
                && Arrays.asList(disabledAccountTypes).contains(AccountUtils.GOOGLE_ACCOUNT_TYPE);
    }

    private class GetAccountAsyncTask extends AsyncTask<@Nullable List<GaiaId>> {
        private final List<String> mEmails;
        private final @Nullable Runnable mCallback;
        private final boolean mAccountListFetchSucceeded;
        private volatile boolean mHasSecurityException;

        GetAccountAsyncTask(List<String> emails, @Nullable Runnable callback) {
            assert !AccountManagerDelegate.isAccountManagerDelegateMigrationEnabled();
            mEmails = emails;
            mCallback = callback;
            mAccountListFetchSucceeded = mDidAccountListFetchSucceed;
        }

        @Override
        public @Nullable List<GaiaId> doInBackground() {
            final long seedingStartTime = SystemClock.elapsedRealtime();
            List<GaiaId> gaiaIds = new ArrayList<>();
            for (String email : mEmails) {
                final GaiaId gaiaId;
                try {
                    gaiaId = mDelegate.getAccountGaiaId(email);
                } catch (OutOfMemoryError e) {
                    // https://crbug.com/540644097
                    return null;
                } catch (SecurityException e) {
                    // Fail fast without retrying: GMSCore SecurityExceptions (e.g.
                    // MasqueradeException on Xiaomi/Redmi/POCO MIUI/HyperOS Dual Apps
                    // user 999) are terminal for the user profile, and retrying would loop
                    // indefinitely. https://crbug.com/591092693
                    Log.w(TAG, "SecurityException fetching gaia id from the delegate.", e);
                    mHasSecurityException = true;
                    return null;
                }
                if (gaiaId == null) {
                    // TODO(crbug.com/40275966): Add metrics to check how often we get a
                    // null gaiaId.
                    return null;
                }
                gaiaIds.add(gaiaId);
            }
            RecordHistogram.recordTimesHistogram(
                    "Signin.AndroidGetAccountIdsTime",
                    SystemClock.elapsedRealtime() - seedingStartTime);
            return gaiaIds;
        }

        @Override
        public void onPostExecute(@Nullable List<GaiaId> gaiaIds) {
            final List<AccountInfo> accounts;
            if (mHasSecurityException) {
                mDidAccountFetchSucceed = false;
                accounts =
                        mAccountsPromise.isFulfilled() ? mAccountsPromise.getResult() : List.of();
            } else if (gaiaIds == null) {
                fetchGaiaIdsAndUpdateCoreAccountInfos(mCallback);
                return;
            } else {
                accounts = new ArrayList<>();
                for (int index = 0; index < mEmails.size(); index++) {
                    String email = mEmails.get(index);
                    GaiaId gaiaId = gaiaIds.get(index);
                    accounts.add(new AccountInfo.Builder(email, gaiaId).build());
                }
                mDidAccountFetchSucceed = mAccountListFetchSucceeded;
            }
            if (mAccountsPromise.isFulfilled()) {
                mAccountsPromise = Promise.fulfilled(accounts);
            } else {
                mAccountsPromise.fulfill(accounts);
            }
            for (AccountsChangeObserver observer : mObservers) {
                observer.onAccountsChanged();
            }
            if (mCallback != null) {
                mCallback.run();
            }
        }
    }
}
