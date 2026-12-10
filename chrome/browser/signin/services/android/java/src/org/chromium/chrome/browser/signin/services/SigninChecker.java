// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin.services;

import org.chromium.base.CallbackController;
import org.chromium.base.Log;
import org.chromium.base.ThreadUtils;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.signin.services.SigninManager.SignInCallback;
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
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.identitymanager.IdentityManager.RefreshTokensLoadingState;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.metrics.SignoutReason;

import java.util.List;

/**
 * This class regroups sign-in checks when Chrome starts up, when accounts change on device, or when
 * sign-in availability prefs change.
 */
@NullMarked
public class SigninChecker implements Destroyable {
    private static final String TAG = "SigninChecker";
    private final AccountManagerFacade mAccountManagerFacade;
    private final SigninManager mSigninManager;
    private final IdentityManager mIdentityManager;
    private final PrefService mPrefService;
    private final PrefChangeRegistrar mPrefChangeRegistrar;
    private final CallbackController mCallbackController = new CallbackController();
    // TODO(crbug.com/493130564): After MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2 launch,
    // remove the AccountManagerFacade observer and make the IdentityManager observer a final,
    // non-null field.
    private @Nullable AccountManagerAccountsChangeObserver mAccountManagerAccountsChangeObserver;
    private @Nullable IdentityManagerAccountsChangeObserver mIdentityManagerAccountsChangeObserver;
    // Counter to record the number of child account checks done for tests.
    private int mNumOfChildAccountChecksDone;

    /** This class is managed by {@link SigninManagerImpl}. */
    SigninChecker(SigninManager signinManager, PrefService prefService) {
        mSigninManager = signinManager;
        mIdentityManager = signinManager.getIdentityManager();
        mAccountManagerFacade = AccountManagerFacadeProvider.getInstance();
        mPrefService = prefService;
        mPrefChangeRegistrar = mPrefService.createPrefChangeRegistrar();
        mPrefChangeRegistrar.addObserver(
                Pref.SIGNIN_ALLOWED,
                () -> maybeSignOutIfSigninNotAllowed(SignoutReason.PREF_CHANGED));
        observeAccounts();
        maybeSignOutIfSigninNotAllowed(SignoutReason.SIGNIN_NOT_ALLOWED_ON_PROFILE_INIT);
    }

    @Override
    public void destroy() {
        mPrefChangeRegistrar.destroy();
        mCallbackController.destroy();
        if (mAccountManagerAccountsChangeObserver != null) {
            mAccountManagerFacade.removeObserver(mAccountManagerAccountsChangeObserver);
            mAccountManagerAccountsChangeObserver = null;
        }
        if (mIdentityManagerAccountsChangeObserver != null) {
            mIdentityManager.removeObserver(mIdentityManagerAccountsChangeObserver);
            mIdentityManagerAccountsChangeObserver = null;
        }
    }

    private void observeAccounts() {
        assert mAccountManagerAccountsChangeObserver == null;
        assert mIdentityManagerAccountsChangeObserver == null;
        if (SigninFeatureMap.isEnabled(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2)) {
            var observer = new IdentityManagerAccountsChangeObserver();
            mIdentityManagerAccountsChangeObserver = observer;
            mIdentityManager.addObserver(observer);
            observer.checkAccounts();
        } else {
            var observer = new AccountManagerAccountsChangeObserver();
            mAccountManagerAccountsChangeObserver = observer;
            mAccountManagerFacade.addObserver(observer);
            if (mAccountManagerFacade.getAccounts().isFulfilled()) {
                observer.onAccountsChanged();
            }
        }
    }

    public int getNumOfChildAccountChecksDoneForTests() {
        return mNumOfChildAccountChecksDone;
    }

    public void resetForTesting() {
        mNumOfChildAccountChecksDone = 0;
    }

    private void maybeSignOutIfSigninNotAllowed(@SignoutReason int signoutReason) {
        ThreadUtils.assertOnUiThread();
        if (mPrefService.getBoolean(Pref.SIGNIN_ALLOWED)) {
            return;
        }
        // Check whether a clearable primary account is present before querying the feature so
        // unaffected devices (including child accounts and aborted in-flight sign-ins) do not
        // enter the field trial. In-flight sign-ins cannot complete while Pref.SIGNIN_ALLOWED is
        // false because PrimaryAccountMutatorImpl::SetPrimaryAccount() returns
        // PrimaryAccountError.SIGNIN_NOT_ALLOWED.
        if (!mIdentityManager.hasPrimaryAccount()
                || !mIdentityManager.isClearPrimaryAccountAllowed()) {
            return;
        }
        if (!SigninFeatureMap.isEnabled(SigninFeatures.SIGN_OUT_WHEN_SIGNIN_NOT_ALLOWED)) {
            return;
        }
        mSigninManager.runAfterOperationInProgress(
                mCallbackController.makeCancelable(() -> signOutIfSigninNotAllowed(signoutReason)));
    }

    private void signOutIfSigninNotAllowed(@SignoutReason int signoutReason) {
        ThreadUtils.assertOnUiThread();
        if (mPrefService.getBoolean(Pref.SIGNIN_ALLOWED)) {
            return;
        }
        // `isSignOutAllowed()` is required to protect child accounts (`profile_->IsChild()`),
        // because native `RemovePrimaryAccountButKeepTokens` (`kKeepAllAccountsAndClearPrimary`)
        // does not enforce `CLEAR_PRIMARY_ACCOUNT_DISALLOWED`.
        if (mSigninManager.isSignOutAllowed()) {
            mSigninManager.signOut(signoutReason);
        }
    }

    private void checkChildAccount(List<AccountInfo> accounts) {
        AccountUtils.checkIsSubjectToParentalControls(
                mAccountManagerFacade, accounts, this::onChildAccountStatusReady);
    }

    private void onChildAccountStatusReady(boolean isChild, @Nullable CoreAccountInfo childInfo) {
        ++mNumOfChildAccountChecksDone;
        if (!isChild) {
            return;
        }

        assert childInfo != null;
        mSigninManager.runAfterOperationInProgress(
                () -> {
                    AccountInfo accountInfo = mIdentityManager.getPrimaryAccountInfo();

                    if (accountInfo == null || childInfo.getId().equals(accountInfo.getId())) {
                        signInSupervisedUser(childInfo);
                    } else {
                        mSigninManager.signOut(
                                SignoutReason.SIGNOUT_BEFORE_SUPERVISED_SIGNIN,
                                () -> onChildAccountStatusReady(isChild, childInfo));
                    }
                });
    }

    private void signInSupervisedUser(CoreAccountInfo childInfo) {
        assert childInfo != null;
        if (!mSigninManager.isSigninAllowed()) {
            return;
        }
        Log.d(TAG, "The child account sign-in starts.");

        final SignInCallback signInCallback =
                new SignInCallback() {
                    @Override
                    public void onSignInComplete() {
                        ++mNumOfChildAccountChecksDone;
                    }

                    @Override
                    public void onSignInAborted() {}
                };
        mSigninManager.signin(childInfo, SigninAccessPoint.FORCED_SIGNIN, signInCallback);
    }

    private class AccountManagerAccountsChangeObserver implements AccountsChangeObserver {
        @Override
        public void onAccountsChanged() {
            var accountsPromise = mAccountManagerFacade.getAccounts();
            assert accountsPromise.isFulfilled();
            var accounts = accountsPromise.getResult();
            // In the FRE, supervised accounts are signed in by the SigninManager
            if (!FirstRunStatus.isFirstRunTriggered()) {
                checkChildAccount(accounts);
            }
        }
    }

    private class IdentityManagerAccountsChangeObserver implements IdentityManager.Observer {
        @Override
        public void onEndBatchOfRefreshTokenStateChanges() {
            checkAccounts();
        }

        private void checkAccounts() {
            if (mIdentityManager.getRefreshTokensLoadingState()
                    != RefreshTokensLoadingState.SUCCEEDED) {
                return;
            }
            // In the FRE, supervised accounts are signed in by the SigninManager
            if (FirstRunStatus.isFirstRunTriggered()) {
                return;
            }
            checkChildAccount(mIdentityManager.getExtendedAccountInfoForAccountsWithRefreshToken());
        }
    }
}
