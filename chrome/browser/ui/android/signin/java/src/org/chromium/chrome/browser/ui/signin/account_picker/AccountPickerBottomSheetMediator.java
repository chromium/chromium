// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin.account_picker;

import static org.chromium.build.NullUtil.assertNonNull;

import android.accounts.AccountManager;
import android.app.Activity;
import android.content.Intent;

import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.base.DeviceInfo;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.signin.services.AccountPreviewDataService;
import org.chromium.chrome.browser.signin.services.AccountPreviewPreference;
import org.chromium.chrome.browser.signin.services.DisplayableProfileData;
import org.chromium.chrome.browser.signin.services.ProfileDataCache;
import org.chromium.chrome.browser.signin.services.SigninFlowTimestampsLogger;
import org.chromium.chrome.browser.signin.services.SigninFlowTimestampsLogger.Event;
import org.chromium.chrome.browser.signin.services.SigninFlowTimestampsLogger.FlowVariant;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtils;
import org.chromium.chrome.browser.signin.services.SigninPreferencesManager;
import org.chromium.chrome.browser.ui.enterprise_signals_disclaimer.EnterpriseSignalsDisclaimerCoordinator;
import org.chromium.chrome.browser.ui.signin.AccountPreviewPreferenceStringUtils;
import org.chromium.chrome.browser.ui.signin.SigninUtils;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerBottomSheetProperties.ViewState;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.components.signin.AccountManagerFacade;
import org.chromium.components.signin.AccountManagerFacadeProvider;
import org.chromium.components.signin.AccountUtils;
import org.chromium.components.signin.AccountsChangeObserver;
import org.chromium.components.signin.SigninFeatureMap;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.identitymanager.PrimaryAccountChangeEvent;
import org.chromium.components.signin.metrics.AccountConsistencyPromoAction;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.metrics.SigninFunnelEvent;
import org.chromium.components.signin.metrics.SignoutReason;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyObservable.PropertyObserver;

import java.util.List;
import java.util.Objects;

/** Mediator of the account picker bottom sheet in web sign-in flow. */
@NullMarked
public class AccountPickerBottomSheetMediator
        implements AccountPickerCoordinator.Listener,
                AccountPickerBottomSheetView.BackPressListener,
                AccountPickerDelegate.SigninStateController,
                IdentityManager.Observer,
                ProfileDataCache.Observer,
                EnterpriseSignalsDisclaimerCoordinator.Delegate {

    /** Delegate of the AccountPickerBottomSheetMediator. */
    interface Delegate {
        /**
         * Sets up the management notice hosted by the {@link ViewState#CONFIRM_MANAGEMENT} screen
         * for the given account.
         *
         * @param accountId The id of the account being signed in.
         */
        void setUpManagementNoticeForAccount(CoreAccountId accountId);
    }

    private final WindowAndroid mWindowAndroid;
    private final Activity mActivity;
    private final IdentityManager mIdentityManager;
    private final SigninManager mSigninManager;
    private final @Nullable AccountPreviewDataService mAccountPreviewDataService;
    private final AccountPickerDelegate mAccountPickerDelegate;
    private final Delegate mDelegate;
    private final Runnable mDismissBottomSheet;
    private final AccountPickerBottomSheetStrings mAccountPickerBottomSheetStrings;
    private final DeviceLockActivityLauncher mDeviceLockActivityLauncher;
    private final @ViewState int mInitialViewState;
    private final ProfileDataCache mProfileDataCache;
    private final PropertyModel mModel;
    private final AccountManagerFacade mAccountManagerFacade;
    private final AccountsChangeObserver mAccountManagerAccountsChangeObserver =
            this::onAccountsChanged;
    private final boolean mIsSeamlessSignin;
    private @Nullable Runnable mRequestDisplayBottomSheet;
    private @Nullable AccountInfo mSelectedAccount;
    private @Nullable AccountInfo mDefaultAccount;

    // This field is used to save the added account email while the account info becomes available
    // for sign-in.
    private @Nullable String mPendingAddedAccountEmail;
    // Whether the user accepted management for the selected account in this sheet.
    private boolean mAcceptedAccountManagement;
    // Whether a sign-in started by this sheet is in progress.
    private boolean mIsSigningIn;
    // Whether another flow signed in while this sheet was shown, e.g. the forced sign-in screen.
    // The sheet then closes without signing in.
    private boolean mSignedInByAnotherFlow;

    // Properties for metrics recording.
    private final AccountPickerDismissalLogger mDismissalLogger;
    private @Nullable SigninFlowTimestampsLogger mSigninTimestampsLogger;
    private @Nullable AccountInfo mAddedAccount;
    private final @SigninAccessPoint int mSigninAccessPoint;
    private boolean mInitializedWithNoAccount;
    // TODO(crbug.com/328747528): The web sign-in specific logic should be moved out of the bottom
    // sheet MVC.
    private final boolean mIsWebSignin;
    private final SigninPreferencesManager mSigninPreferencesManager;

    private final PropertyObserver<PropertyKey> mModelPropertyChangedObserver;
    private final SettableNonNullObservableSupplier<Boolean> mBackPressStateChangedSupplier =
            ObservableSuppliers.createNonNull(false);
    private final CallbackController mCallbackController = new CallbackController();

    static AccountPickerBottomSheetMediator create(
            WindowAndroid windowAndroid,
            IdentityManager identityManager,
            SigninManager signinManager,
            SigninPreferencesManager signinPreferencesManager,
            @Nullable AccountPreviewDataService accountPreviewDataService,
            AccountPickerDelegate accountPickerDelegate,
            Runnable dismissBottomSheet,
            AccountPickerBottomSheetStrings accountPickerBottomSheetStrings,
            DeviceLockActivityLauncher deviceLockActivityLauncher,
            @AccountPickerLaunchMode int launchMode,
            boolean isWebSignin,
            @SigninAccessPoint int signinAccessPoint,
            @Nullable CoreAccountId accountId,
            Delegate delegate) {
        @ViewState int initialView;
        switch (launchMode) {
            case AccountPickerLaunchMode.CHOOSE_ACCOUNT:
                initialView = ViewState.EXPANDED_ACCOUNT_LIST;
                break;
            case AccountPickerLaunchMode.DEFAULT:
                initialView = ViewState.COLLAPSED_ACCOUNT_LIST;
                break;
            case AccountPickerLaunchMode.SEAMLESS_SIGNIN:
                throw new IllegalStateException("Should be handled by createForSeamlessSignin()");
            default:
                throw new IllegalStateException(
                        "All values of AccountPickerLaunchMode should be handled.");
        }

        return new AccountPickerBottomSheetMediator(
                windowAndroid,
                identityManager,
                signinManager,
                signinPreferencesManager,
                accountPreviewDataService,
                accountPickerDelegate,
                /* requestDisplayBottomSheet= */ null,
                dismissBottomSheet,
                accountPickerBottomSheetStrings,
                deviceLockActivityLauncher,
                launchMode,
                initialView,
                isWebSignin,
                signinAccessPoint,
                accountId,
                delegate);
    }

    static AccountPickerBottomSheetMediator createForSeamlessSignin(
            WindowAndroid windowAndroid,
            IdentityManager identityManager,
            SigninManager signinManager,
            SigninPreferencesManager signinPreferencesManager,
            @Nullable AccountPreviewDataService accountPreviewDataService,
            AccountPickerDelegate accountPickerDelegate,
            Runnable requestDisplayBottomSheet,
            Runnable dismissBottomSheet,
            AccountPickerBottomSheetStrings accountPickerBottomSheetStrings,
            DeviceLockActivityLauncher deviceLockActivityLauncher,
            @SigninAccessPoint int signinAccessPoint,
            CoreAccountId accountId,
            Delegate delegate) {
        return new AccountPickerBottomSheetMediator(
                windowAndroid,
                identityManager,
                signinManager,
                signinPreferencesManager,
                accountPreviewDataService,
                accountPickerDelegate,
                requestDisplayBottomSheet,
                dismissBottomSheet,
                accountPickerBottomSheetStrings,
                deviceLockActivityLauncher,
                AccountPickerLaunchMode.SEAMLESS_SIGNIN,
                ViewState.NONE,
                /* isWebSignin= */ false,
                signinAccessPoint,
                accountId,
                delegate);
    }

    private AccountPickerBottomSheetMediator(
            WindowAndroid windowAndroid,
            IdentityManager identityManager,
            SigninManager signinManager,
            SigninPreferencesManager signinPreferencesManager,
            @Nullable AccountPreviewDataService accountPreviewDataService,
            AccountPickerDelegate accountPickerDelegate,
            @Nullable Runnable requestDisplayBottomSheet,
            Runnable dismissBottomSheet,
            AccountPickerBottomSheetStrings accountPickerBottomSheetStrings,
            DeviceLockActivityLauncher deviceLockActivityLauncher,
            @AccountPickerLaunchMode int launchMode,
            @ViewState int initialViewState,
            boolean isWebSignin,
            @SigninAccessPoint int signinAccessPoint,
            @Nullable CoreAccountId accountId,
            Delegate delegate) {
        mWindowAndroid = windowAndroid;
        mActivity = assertNonNull(windowAndroid.getActivity().get());
        mIdentityManager = identityManager;
        mSigninManager = signinManager;
        mAccountPreviewDataService = accountPreviewDataService;
        mAccountPickerDelegate = accountPickerDelegate;
        mDelegate = delegate;
        mRequestDisplayBottomSheet = requestDisplayBottomSheet;
        mDismissBottomSheet = dismissBottomSheet;
        mAccountPickerBottomSheetStrings = accountPickerBottomSheetStrings;
        mProfileDataCache = ProfileDataCache.createWithDefaultImageSize(mActivity, identityManager);
        mDeviceLockActivityLauncher = deviceLockActivityLauncher;
        mInitialViewState = initialViewState;
        mIsWebSignin = isWebSignin;
        mSigninPreferencesManager = signinPreferencesManager;
        mSigninAccessPoint = signinAccessPoint;
        mIsSeamlessSignin = launchMode == AccountPickerLaunchMode.SEAMLESS_SIGNIN;

        mAccountManagerFacade = AccountManagerFacadeProvider.getInstance();

        switch (launchMode) {
            case AccountPickerLaunchMode.CHOOSE_ACCOUNT:
            case AccountPickerLaunchMode.DEFAULT:
                mModel =
                        AccountPickerBottomSheetProperties.createModel(
                                this::onSelectedAccountClicked,
                                this::onContinueAsClicked,
                                this::onAccountPickerDismissClicked,
                                this::onConfirmManagementCancelClicked,
                                accountPickerBottomSheetStrings);
                initializeAccountPickerAccountAndModel(accountId);
                logBottomSheetShown();
                break;
            case AccountPickerLaunchMode.SEAMLESS_SIGNIN:
                // Seamless sign-in is started from a sign-in promo, which already logged the
                // funnel impression and the sign-in button click. Later steps (errors, completion)
                // are logged as they happen.
                assert requestDisplayBottomSheet != null
                        : "Seamless sign-in requires a display request callback.";
                assert accountId != null : "Seamless sign-in requires an initial account ID.";
                mModel =
                        AccountPickerBottomSheetProperties.createModelForSeamlessSignin(
                                this::onContinueAsClicked,
                                this::onConfirmManagementCancelClicked,
                                accountPickerBottomSheetStrings);
                mDefaultAccount =
                        assertNonNull(
                                identityManager.findExtendedAccountInfoByAccountId(accountId));
                setSelectedAccount(mDefaultAccount);
                break;
            default:
                throw new IllegalStateException(
                        "All values of AccountPickerLaunchMode should be handled.");
        }

        mDismissalLogger =
                new AccountPickerDismissalLogger(
                        mSigninAccessPoint,
                        mIsWebSignin,
                        mSigninPreferencesManager,
                        this::isAccountPickerShown);

        mModelPropertyChangedObserver =
                (source, propertyKey) -> {
                    if (AccountPickerBottomSheetProperties.VIEW_STATE == propertyKey) {
                        mBackPressStateChangedSupplier.set(shouldHandleBackPress());
                    }
                };
        mModel.addObserver(mModelPropertyChangedObserver);
        mProfileDataCache.addObserver(this);
        if (!SigninFeatureMap.isEnabled(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2)) {
            mAccountManagerFacade.addObserver(mAccountManagerAccountsChangeObserver);
        }
        mIdentityManager.addObserver(this);
    }

    /** Implements {@link AccountPickerCoordinator.Listener}. */
    @Override
    public void onAccountSelected(AccountInfo account) {
        assert !mIsSeamlessSignin
                : "Account selection is not supported in the seamless sign-in flow.";
        if (mPendingAddedAccountEmail != null) {
            // If another account is selected before the added account is available then clear the
            // pending added account email so that it doesn't get selected automatically in
            // #updateAccounts().
            mPendingAddedAccountEmail = null;
        }
        setSelectedAccount(account);
        launchDeviceLockIfNeededAndSignIn();
    }

    /** Implements {@link AccountPickerCoordinator.Listener}. */
    @Override
    public void addAccount() {
        SigninMetricsUtils.logSigninFunnelEvent(
                mSigninAccessPoint, SigninFunnelEvent.ACCOUNT_PICKER_ADD_ACCOUNT_CLICKED);
        startAddAccountFlow();
    }

    private void startAddAccountFlow() {
        assert !mIsSeamlessSignin
                : "Adding an account is not supported in the seamless sign-in flow.";
        SigninMetricsUtils.logAccountConsistencyPromoAction(
                AccountConsistencyPromoAction.ADD_ACCOUNT_STARTED, mSigninAccessPoint);

        if (mAccountPickerDelegate.canHandleAddAccount()) {
            mAccountPickerDelegate.addAccount();
            return;
        }

        final WindowAndroid.IntentCallback onAddAccountCompleted =
                (int resultCode, @Nullable Intent data) -> {
                    @Nullable String addedAccountEmail =
                            data == null
                                    ? null
                                    : data.getStringExtra(AccountManager.KEY_ACCOUNT_NAME);
                    if (resultCode != Activity.RESULT_OK || addedAccountEmail == null) {
                        return;
                    }
                    onAccountAddedInternal(addedAccountEmail);
                };
        mAccountManagerFacade.createAddAccountIntent(
                null,
                intent -> {
                    if (intent == null) {
                        // AccountManagerFacade couldn't create intent, use SigninUtils to open
                        // settings instead, unless the device doesn't allow adding accounts.
                        SigninUtils.openDeviceSettingsForAllAccountsUnlessBlocked(
                                mActivity, mSigninManager);
                        return;
                    }

                    mWindowAndroid.showIntent(intent, onAddAccountCompleted, null);
                });
    }

    /**
     * Called by the embedder when an account is added through the latter. Sign-in the just added
     * user.
     */
    public void onAccountAdded(String accountEmail) {
        assert !mIsSeamlessSignin
                : "Signing in an added account is not supported in the seamless sign-in flow.";
        assert mAccountPickerDelegate.canHandleAddAccount();
        onAccountAddedInternal(accountEmail);
    }

    private void onAccountAddedInternal(String accountEmail) {
        SigninMetricsUtils.logAccountConsistencyPromoAction(
                AccountConsistencyPromoAction.ADD_ACCOUNT_COMPLETED, mSigninAccessPoint);

        var accounts = getAccounts();
        mAddedAccount = AccountUtils.findAccountByEmail(accounts, accountEmail);
        if (mAddedAccount == null) {
            // #updateAccounts() will call #onAccountSelected() when the account is available.
            mPendingAddedAccountEmail = accountEmail;
            return;
        }
        onAccountSelected(mAddedAccount);
    }

    /**
     * Notifies when user clicks the back-press button.
     *
     * @return true if the listener handles the back press, false if not.
     */
    @Override
    public boolean onBackPressed() {
        if (shouldHandleBackPress()) {
            if (isAccountPickerShown()) {
                SigninMetricsUtils.logSigninFunnelEvent(
                        mSigninAccessPoint, SigninFunnelEvent.ACCOUNT_PICKER_DISMISSED);
            }
            mModel.set(AccountPickerBottomSheetProperties.VIEW_STATE, mInitialViewState);
            return true;
        }
        return false;
    }

    @Override
    public NonNullObservableSupplier<Boolean> getBackPressStateChangedSupplier() {
        return mBackPressStateChangedSupplier;
    }

    private void onAccountsChanged() {
        mAccountManagerFacade.getAccounts().then(this::updateAccounts);
    }

    /** Implements {@link ProfileDataCache.Observer}. */
    @Override
    public void onAccountsUpdated(List<DisplayableProfileData> accounts) {
        if (!SigninFeatureMap.isEnabled(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2)) {
            // For disabled flag, we are observing AMF for account list changes in
            // onAccountsChanged().
            return;
        }
        updateAccounts(getAccounts());
    }

    /** Implements {@link ProfileDataCache.Observer}. */
    @Override
    public void onProfileDataUpdated(DisplayableProfileData profileData) {
        updateSelectedAccountData(profileData);
    }

    /** Implements {@link IdentityManager.Observer}. */
    @Override
    public void onPrimaryAccountChanged(PrimaryAccountChangeEvent eventDetails) {
        if (eventDetails.getEventTypeFor() != PrimaryAccountChangeEvent.Type.SET
                || mIsSigningIn
                || mSignedInByAnotherFlow) {
            return;
        }
        // Another flow signed in while the sheet was shown. The sheet's sign-in is no longer
        // needed, and starting it would first sign that account out. Closing is posted so that the
        // sheet isn't torn down while the other flow is still notifying observers.
        mSignedInByAnotherFlow = true;
        PostTask.postTask(
                TaskTraits.UI_DEFAULT,
                mCallbackController.makeCancelable(this::closeAfterSigninByAnotherFlow));
    }

    /** Implements {@link AccountPickerDelegate.SigninStateController controller}. */
    @Override
    public void showGenericError() {
        assertNonNull(mSigninTimestampsLogger).recordTimestamp(Event.SIGNIN_ABORTED);
        // Switches the bottom sheet to the general error view that allows the user to try again.
        mModel.set(AccountPickerBottomSheetProperties.VIEW_STATE, ViewState.SIGNIN_GENERAL_ERROR);
        if (mIsSeamlessSignin && mRequestDisplayBottomSheet != null) {
            mRequestDisplayBottomSheet.run();
        }
    }

    /** Implements {@link AccountPickerDelegate.SigninStateController controller}. */
    @Override
    public void showAuthError() {
        assert !mIsSeamlessSignin
                : "Showing auth error is not supported for seamless sign-in flow.";
        // Switches the bottom sheet to the auth error view that asks the user to reauth.
        assertNonNull(mSigninTimestampsLogger).recordTimestamp(Event.SIGNIN_ABORTED);
        mModel.set(AccountPickerBottomSheetProperties.VIEW_STATE, ViewState.SIGNIN_AUTH_ERROR);
    }

    /** Implements {@link AccountPickerDelegate.SigninStateController}. */
    @Override
    public void onSigninComplete() {
        assertNonNull(mSigninTimestampsLogger).recordTimestamp(Event.SIGNIN_COMPLETED);
    }

    /** Implements {@link EnterpriseSignalsDisclaimerCoordinator.Delegate}. */
    @Override
    public void showInfoPage(String url) {
        SigninUtils.showInfoPage(mActivity, url);
    }

    /** Implements {@link EnterpriseSignalsDisclaimerCoordinator.Delegate}. */
    @Override
    public void onAccept() {
        if (mModel.get(AccountPickerBottomSheetProperties.VIEW_STATE)
                != ViewState.CONFIRM_MANAGEMENT) {
            return;
        }

        onConfirmManagementAccepted();
    }

    /** Implements {@link EnterpriseSignalsDisclaimerCoordinator.Delegate}. */
    @Override
    public void onDecline() {
        if (mModel.get(AccountPickerBottomSheetProperties.VIEW_STATE)
                != ViewState.CONFIRM_MANAGEMENT) {
            return;
        }
        onConfirmManagementCancelClicked();
    }

    PropertyModel getModel() {
        return mModel;
    }

    /** Returns whether the expanded account picker list is currently shown. */
    boolean isAccountPickerShown() {
        return mModel.get(AccountPickerBottomSheetProperties.VIEW_STATE)
                == ViewState.EXPANDED_ACCOUNT_LIST;
    }

    void destroy() {
        mCallbackController.destroy();
        mAccountPickerDelegate.onAccountPickerDestroy();
        mProfileDataCache.removeObserver(this);
        if (!SigninFeatureMap.isEnabled(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2)) {
            mAccountManagerFacade.removeObserver(mAccountManagerAccountsChangeObserver);
        }
        mIdentityManager.removeObserver(this);
        mModel.removeObserver(mModelPropertyChangedObserver);
    }

    private boolean shouldHandleBackPress() {
        if (mIsSeamlessSignin) {
            // Seamless sign-in always dismisses the bottom sheet on back press
            return false;
        }
        boolean hasExpandedAccountList =
                isAccountPickerShown() && mInitialViewState != ViewState.EXPANDED_ACCOUNT_LIST;
        boolean isOnConfirmManagement =
                mModel.get(AccountPickerBottomSheetProperties.VIEW_STATE)
                        == ViewState.CONFIRM_MANAGEMENT;
        boolean isOnErrorScreen =
                mModel.get(AccountPickerBottomSheetProperties.VIEW_STATE)
                                == ViewState.SIGNIN_GENERAL_ERROR
                        || mModel.get(AccountPickerBottomSheetProperties.VIEW_STATE)
                                == ViewState.SIGNIN_AUTH_ERROR;
        return hasExpandedAccountList || isOnConfirmManagement || isOnErrorScreen;
    }

    private void initializeAccountPickerAccountAndModel(@Nullable CoreAccountId accountId) {
        List<AccountInfo> accounts = getAccounts();
        if (accounts.isEmpty()) {
            // If all accounts disappeared, no matter if the account list initial state, we will go
            // to the zero account screen.
            setNoAccountState();
            mInitializedWithNoAccount = true;
            return;
        }

        @Nullable AccountInfo requestedAccount =
                accountId == null ? null : AccountUtils.findAccountByAccountId(accounts, accountId);
        if (requestedAccount != null) {
            mDefaultAccount = requestedAccount;
        } else {
            // Also reached if the requested account is signed in to another profile.
            AccountPreviewPreference preference = getValidAccountPreference(accounts);
            if (preference != null) {
                mDefaultAccount =
                        assertNonNull(
                                AccountUtils.findAccountByGaiaId(accounts, preference.getGaiaId()));
                updateSubtitleForPreferredAccountIfNeeded(preference);
            } else {
                mDefaultAccount = accounts.get(0);
            }
        }

        setSelectedAccount(mDefaultAccount);
        mModel.set(AccountPickerBottomSheetProperties.VIEW_STATE, mInitialViewState);
    }

    /**
     * Logs that the bottom sheet was shown with or without accounts, or with the account list
     * expanded, in the sign-in funnel.
     */
    private void logBottomSheetShown() {
        if (mInitializedWithNoAccount) {
            SigninMetricsUtils.logSigninFunnelEvent(
                    mSigninAccessPoint, SigninFunnelEvent.BOTTOM_SHEET_SHOWN_NO_ACCOUNT);
        } else if (mInitialViewState == ViewState.COLLAPSED_ACCOUNT_LIST) {
            SigninMetricsUtils.logSigninFunnelEvent(
                    mSigninAccessPoint, SigninFunnelEvent.BOTTOM_SHEET_SHOWN_WITH_ACCOUNT);
        } else if (mInitialViewState == ViewState.EXPANDED_ACCOUNT_LIST) {
            SigninMetricsUtils.logSigninFunnelEvent(
                    mSigninAccessPoint, SigninFunnelEvent.ACCOUNT_PICKER_SHOWN);
        }
    }

    private void updateAccounts(List<AccountInfo> accounts) {
        if (mIsSeamlessSignin) {
            if (mSelectedAccount != null
                    && AccountUtils.findAccountByAccountId(accounts, mSelectedAccount.getId())
                            == null) {
                // Account has been removed.
                abandonSeamlessSignin();
            }
            return;
        }

        if (accounts.isEmpty()) {
            // If all accounts disappeared, no matter if the account list is collapsed or expanded,
            // we will go to the zero account screen.
            setNoAccountState();
            return;
        }

        @Nullable AccountInfo pendingAddedAccount =
                mPendingAddedAccountEmail == null
                        ? null
                        : AccountUtils.findAccountByEmail(accounts, mPendingAddedAccountEmail);
        if (pendingAddedAccount != null) {
            mPendingAddedAccountEmail = null;
            mAddedAccount = pendingAddedAccount;
            onAccountSelected(mAddedAccount);
            return;
        }

        // Do not update the subtitle once set during initialization to avoid visual flicker.
        AccountPreviewPreference preference = getValidAccountPreference(accounts);
        mDefaultAccount =
                preference != null
                        ? assertNonNull(
                                AccountUtils.findAccountByGaiaId(accounts, preference.getGaiaId()))
                        : accounts.get(0);
        mSelectedAccount =
                mSelectedAccount == null
                        ? null
                        : AccountUtils.findAccountByAccountId(accounts, mSelectedAccount.getId());
        @ViewState int viewState = mModel.get(AccountPickerBottomSheetProperties.VIEW_STATE);
        if (viewState == ViewState.NO_ACCOUNTS) {
            // When a non-empty account list appears while it is currently zero-account screen,
            // we should change the screen to collapsed account list and set the selected account
            // to the first account of the account list
            setSelectedAccount(mDefaultAccount);
            mModel.set(
                    AccountPickerBottomSheetProperties.VIEW_STATE,
                    ViewState.COLLAPSED_ACCOUNT_LIST);
        } else if (viewState == ViewState.COLLAPSED_ACCOUNT_LIST && mSelectedAccount == null) {
            // When it is already collapsed account list, we update the selected account only
            // when the current selected account name is no longer in the new account list
            setSelectedAccount(mDefaultAccount);
        }
    }

    private void setNoAccountState() {
        assert !mIsSeamlessSignin;
        mModel.set(AccountPickerBottomSheetProperties.VIEW_STATE, ViewState.NO_ACCOUNTS);
        mSelectedAccount = null;
        mDefaultAccount = null;
        mModel.set(AccountPickerBottomSheetProperties.SELECTED_ACCOUNT_DATA, null);
    }

    private List<AccountInfo> getAccounts() {
        if (SigninFeatureMap.isEnabled(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2)) {
            // Excludes the accounts signed in to other profiles.
            return mProfileDataCache.getFilteredAccountInfoIfFulfilledOrEmpty();
        }
        return AccountUtils.getAccountsIfFulfilledOrEmpty(mAccountManagerFacade.getAccounts());
    }

    private void setSelectedAccount(AccountInfo account) {
        if (!Objects.equals(account.getId(), AccountInfo.getIdFrom(mSelectedAccount))) {
            // Sign-in and Cancel update the stored acceptance based on this flag, so it must not
            // carry over from another account.
            mAcceptedAccountManagement = false;
        }
        mSelectedAccount = account;
        final var profileData = mProfileDataCache.getById(account.getId());
        updateSelectedAccountData(profileData);
    }

    private void updateSelectedAccountData(DisplayableProfileData profileData) {
        if (mSelectedAccount != null
                && mSelectedAccount.getId().equals(profileData.getAccountId())) {
            mModel.set(AccountPickerBottomSheetProperties.SELECTED_ACCOUNT_DATA, profileData);
            mModel.set(
                    AccountPickerBottomSheetProperties.SELECTED_ACCOUNT_DOMAIN,
                    mSigninManager.extractDomainName(profileData.getAccountEmail()));
        }
    }

    /**
     * Callback for the PropertyKey {@link
     * AccountPickerBottomSheetProperties#ON_SELECTED_ACCOUNT_CLICKED}.
     */
    private void onSelectedAccountClicked() {
        assert !mIsSeamlessSignin;

        // Clicking on the selected account when the account list is collapsed will expand the
        // account list and make the account list visible
        SigninMetricsUtils.logSigninFunnelEvent(
                mSigninAccessPoint, SigninFunnelEvent.CHOOSE_OTHER_ACCOUNT_CLICKED);
        mModel.set(AccountPickerBottomSheetProperties.VIEW_STATE, ViewState.EXPANDED_ACCOUNT_LIST);
        SigninMetricsUtils.logSigninFunnelEvent(
                mSigninAccessPoint, SigninFunnelEvent.ACCOUNT_PICKER_SHOWN);
    }

    /**
     * Callback for the PropertyKey {@link
     * AccountPickerBottomSheetProperties#ON_CONTINUE_AS_CLICKED}.
     */
    private void onContinueAsClicked() {
        @ViewState int viewState = mModel.get(AccountPickerBottomSheetProperties.VIEW_STATE);
        switch (viewState) {
            case ViewState.COLLAPSED_ACCOUNT_LIST -> {
                assert !mIsSeamlessSignin;
                SigninMetricsUtils.logSigninFunnelEvent(
                        mSigninAccessPoint, SigninFunnelEvent.SIGNIN_BUTTON_CLICKED);
                launchDeviceLockIfNeededAndSignIn();
            }
            case ViewState.SIGNIN_GENERAL_ERROR -> {
                if (mAcceptedAccountManagement) {
                    // User already accepted account management and is re-trying login, so the
                    // management status check & confirmation sheet can be skipped.
                    startSigninTimestampLogging();
                    signInAfterCheckingManagement();
                } else {
                    launchDeviceLockIfNeededAndSignIn();
                }
            }
            case ViewState.NO_ACCOUNTS -> {
                assert !mIsSeamlessSignin;
                SigninMetricsUtils.logSigninFunnelEvent(
                        mSigninAccessPoint, SigninFunnelEvent.ADD_ACCOUNT_CLICKED);
                // Skip addAccount(), which logs the account picker add account event.
                startAddAccountFlow();
            }
            case ViewState.SIGNIN_AUTH_ERROR -> {
                assert !mIsSeamlessSignin;
                updateCredentials();
            }
            case ViewState.CONFIRM_MANAGEMENT -> onConfirmManagementAccepted();
            default -> {}
        }
    }

    /** Called when the user accepts account management on the confirm management screen. */
    private void onConfirmManagementAccepted() {
        mAcceptedAccountManagement = true;
        assertNonNull(mSigninTimestampsLogger).onManagementNoticeAccepted();
        SigninMetricsUtils.logAccountConsistencyPromoAction(
                AccountConsistencyPromoAction.CONFIRM_MANAGEMENT_ACCEPTED, mSigninAccessPoint);
        signInAfterCheckingManagement();
    }

    /**
     * Callback for the PropertyKey {@link
     * AccountPickerBottomSheetProperties#ON_CONFIRM_MANAGEMENT_CANCEL_CLICKED}.
     */
    private void onConfirmManagementCancelClicked() {
        if (mAcceptedAccountManagement) {
            // The user accepted management for this account earlier in this sheet, e.g. before a
            // post-sign-in error. Take that back, so that the user is asked again at startup.
            mAcceptedAccountManagement = false;
            mSigninManager.setUserAcceptedAccountManagement(false);
        }
        if (mIsSeamlessSignin) {
            mDismissalLogger.logDismissedButtonClick();
            // Seamless sign-in does not have an initial account picker view. Hide the bottom sheet.
            mDismissBottomSheet.run();
            mAccountPickerDelegate.onSignInCancel();
        } else {
            mModel.set(AccountPickerBottomSheetProperties.VIEW_STATE, mInitialViewState);
        }
    }

    /**
     * Callback for the PropertyKey {@link
     * AccountPickerBottomSheetProperties#ON_ACCOUNT_PICKER_DISMISS_CLICKED}
     */
    private void onAccountPickerDismissClicked() {
        assert !mIsSeamlessSignin : "Account picker sheet is not supported for seamless sign-in";
        @ViewState int viewState = mModel.get(AccountPickerBottomSheetProperties.VIEW_STATE);
        if (viewState == ViewState.COLLAPSED_ACCOUNT_LIST || viewState == ViewState.NO_ACCOUNTS) {
            SigninMetricsUtils.logSigninFunnelEvent(
                    mSigninAccessPoint, SigninFunnelEvent.SIGNIN_DECLINED_BUTTON_CLICKED);
        }
        mDismissalLogger.logDismissedButtonClick();
        mDismissBottomSheet.run();
        mAccountPickerDelegate.onSignInCancel();
    }

    void launchDeviceLockIfNeededAndSignIn() {
        if (DeviceInfo.isAutomotive()) {
            mDeviceLockActivityLauncher.launchDeviceLockActivity(
                    mActivity,
                    AccountInfo.getIdFrom(mSelectedAccount),
                    /* requireDeviceLockReauthentication= */ true,
                    mWindowAndroid,
                    (resultCode, data) -> {
                        if (resultCode == Activity.RESULT_OK) {
                            signIn();
                        } else if (mIsSeamlessSignin) {
                            // Act like the sign-in has been cancelled.
                            // In non seamless mode, a bottomsheet should still be shown on the
                            // screen and sign-in is not yet cancelled at this stage.
                            abandonSeamlessSignin();
                        }
                    },
                    DeviceLockActivityLauncher.Source.ACCOUNT_PICKER);
        } else {
            signIn();
        }
    }

    private void signIn() {
        if (mSelectedAccount == null) {
            handleMissingSelectedAccountForSignIn();
            return;
        }

        startSigninTimestampLogging();
        mModel.set(AccountPickerBottomSheetProperties.VIEW_STATE, ViewState.SIGNIN_IN_PROGRESS);
        mSigninManager.isAccountManaged(
                mSelectedAccount,
                mCallbackController.makeCancelable(
                        (Boolean isAccountManaged) -> {
                            if (mSignedInByAnotherFlow) {
                                // The sheet is closing because another flow signed in.
                                return;
                            }
                            assertNonNull(mSigninTimestampsLogger)
                                    .recordTimestamp(Event.MANAGEMENT_STATUS_LOADED);
                            if (isAccountManaged) {
                                SigninMetricsUtils.logAccountConsistencyPromoAction(
                                        AccountConsistencyPromoAction.CONFIRM_MANAGEMENT_SHOWN,
                                        mSigninAccessPoint);
                                shownConfirmManagementSheet();
                                assertNonNull(mSigninTimestampsLogger).onManagementNoticeShown();
                            } else {
                                signInAfterCheckingManagement();
                            }
                        }));
    }

    private void shownConfirmManagementSheet() {
        if (ChromeFeatureList.isEnabled(ChromeFeatureList.ANDROID_NEW_MANAGEMENT_NOTICE)) {
            mDelegate.setUpManagementNoticeForAccount(assertNonNull(mSelectedAccount).getId());
        }
        mModel.set(AccountPickerBottomSheetProperties.VIEW_STATE, ViewState.CONFIRM_MANAGEMENT);
        if (mIsSeamlessSignin && mRequestDisplayBottomSheet != null) {
            mRequestDisplayBottomSheet.run();
        }
    }

    private void signInAfterCheckingManagement() {
        if (mSignedInByAnotherFlow) {
            // The sheet is closing because another flow signed in. Don't replace that sign-in.
            return;
        }
        if (mSelectedAccount == null) {
            handleMissingSelectedAccountForSignIn();
            return;
        }

        mModel.set(AccountPickerBottomSheetProperties.VIEW_STATE, ViewState.SIGNIN_IN_PROGRESS);

        if (mInitializedWithNoAccount) {
            SigninMetricsUtils.logAccountConsistencyPromoAction(
                    AccountConsistencyPromoAction.SIGNED_IN_WITH_NO_DEVICE_ACCOUNT,
                    mSigninAccessPoint);
        } else if (Objects.equals(mSelectedAccount.getId(), AccountInfo.getIdFrom(mAddedAccount))) {
            SigninMetricsUtils.logAccountConsistencyPromoAction(
                    AccountConsistencyPromoAction.SIGNED_IN_WITH_ADDED_ACCOUNT, mSigninAccessPoint);
        } else if (Objects.equals(
                mSelectedAccount.getId(), AccountInfo.getIdFrom(mDefaultAccount))) {
            SigninMetricsUtils.logAccountConsistencyPromoAction(
                    AccountConsistencyPromoAction.SIGNED_IN_WITH_DEFAULT_ACCOUNT,
                    mSigninAccessPoint);
        } else {
            SigninMetricsUtils.logAccountConsistencyPromoAction(
                    AccountConsistencyPromoAction.SIGNED_IN_WITH_NON_DEFAULT_ACCOUNT,
                    mSigninAccessPoint);
        }

        if (mIsWebSignin) {
            mSigninPreferencesManager.clearWebSigninAccountPickerActiveDismissalCount();
        }

        if (mIdentityManager.hasPrimaryAccount()) {
            // Signout before sign-in is from web sign-in traffic (crbug.com/435381574)
            mSigninManager.signOut(SignoutReason.SIGNIN_RETRIGGERED);
        }

        // Signing out clears the management acceptance, so set it after the sign-out above. It has
        // to be set before signing in, since sign-in fetches user policy only if it's set.
        if (mAcceptedAccountManagement) {
            mSigninManager.setUserAcceptedAccountManagement(true);
        }

        AccountInfo selectedAccount = mSelectedAccount;
        mIsSigningIn = true;
        mSigninManager.signin(
                selectedAccount,
                mSigninAccessPoint,
                new SigninManager.SignInCallback() {
                    @Override
                    public void onSignInComplete() {
                        mIsSigningIn = false;
                        // Delegates can optionally run extra operations immediately after sign-in
                        // while the loading bottom sheet is still shown. For example, websignin
                        // creates a WebSigninTrackerBridge which asynchronously awaits cookie sync.
                        // If this fails reauthentication is necessary.
                        mAccountPickerDelegate.runPostSigninAction(
                                selectedAccount,
                                result -> handlePostSigninResult(selectedAccount, result));
                    }

                    @Override
                    public void onSignInAborted() {
                        mIsSigningIn = false;
                        // Take back the acceptance set above. Keep it if a primary account is
                        // present (defensive guard matching FreManagementNoticeDialogHelper, since
                        // the acceptance may now belong to that account).
                        if (mAcceptedAccountManagement && !mIdentityManager.hasPrimaryAccount()) {
                            mSigninManager.setUserAcceptedAccountManagement(false);
                        }
                        showGenericError();
                    }
                });
    }

    private void handlePostSigninResult(
            AccountInfo signedInAccount, @PostSigninOperationResult int result) {
        @ViewState int viewState = mModel.get(AccountPickerBottomSheetProperties.VIEW_STATE);
        assert viewState == ViewState.SIGNIN_IN_PROGRESS;

        if (result == PostSigninOperationResult.SUCCESS) {
            // TODO(crbug.com/469772349): After {@link SigninStateController} is removed, inline
            // {@link #onSigninComplete()} here.
            mAccountPickerDelegate.onSignInComplete(
                    signedInAccount, AccountPickerBottomSheetMediator.this);
        } else if (result == PostSigninOperationResult.AUTH_ERROR) {
            showAuthError();
        } else if (result == PostSigninOperationResult.OTHER_ERROR) {
            showGenericError();
        } else {
            throw new IllegalStateException("Unexpected result: " + result);
        }
    }

    /** Handles a missing selected account during sign-in. */
    private void handleMissingSelectedAccountForSignIn() {
        if (mIsSeamlessSignin) {
            abandonSeamlessSignin();
        } else {
            mModel.set(
                    AccountPickerBottomSheetProperties.VIEW_STATE, ViewState.SIGNIN_GENERAL_ERROR);
        }
    }

    private void abandonSeamlessSignin() {
        assert mIsSeamlessSignin;

        if (mSelectedAccount == null) {
            // The seamless sign-in flow has already been abandoned.
            return;
        }
        // Permanently hide the bottom sheet and prevent any further sign-in attempts with the
        // now-invalid account.
        mSelectedAccount = null;
        mDefaultAccount = null;
        mRequestDisplayBottomSheet = null;
        if (mSigninTimestampsLogger != null) {
            mSigninTimestampsLogger.recordTimestamp(Event.SIGNIN_ABORTED);
        }

        // Dismisses the bottom sheet, if shown.
        mDismissBottomSheet.run();
        mAccountPickerDelegate.onSignInCancel();
    }

    /** Closes the sheet without signing in, after another flow signed in. */
    private void closeAfterSigninByAnotherFlow() {
        if (mIsSeamlessSignin) {
            // Also prevents the seamless flow from displaying the sheet again later.
            abandonSeamlessSignin();
            return;
        }
        mDismissBottomSheet.run();
        mAccountPickerDelegate.onSignInCancel();
    }

    private void updateCredentials() {
        final Callback<Boolean> onUpdateCredentialsCompleted =
                isSuccess -> {
                    if (isSuccess) {
                        mModel.set(
                                AccountPickerBottomSheetProperties.VIEW_STATE,
                                ViewState.COLLAPSED_ACCOUNT_LIST);
                    }
                };
        assertNonNull(mSelectedAccount);
        mAccountManagerFacade.updateCredentials(
                mSelectedAccount.getId(), mActivity, onUpdateCredentialsCompleted);
    }

    private void startSigninTimestampLogging() {
        @FlowVariant String flowVariant = mAccountPickerDelegate.getSigninFlowVariant();
        mSigninTimestampsLogger = SigninFlowTimestampsLogger.startLogging(flowVariant);
    }

    private @Nullable AccountPreviewPreference getValidAccountPreference(
            List<AccountInfo> accounts) {
        if (mAccountPreviewDataService != null
                && SigninFeatureMap.isEnabled(
                        SigninFeatures.ENABLE_ACCOUNT_PREVIEW_PREFERRED_ACCOUNT)) {
            AccountPreviewPreference preference =
                    mAccountPreviewDataService.getPreferredAccountForSignin();
            if (preference != null
                    && AccountUtils.findAccountByGaiaId(accounts, preference.getGaiaId()) != null) {
                return preference;
            }
        }
        return null;
    }

    private void updateSubtitleForPreferredAccountIfNeeded(AccountPreviewPreference preference) {
        // TODO(crbug.com/553530451): Migrate access point specific subtitle customization to a per
        // access point string delegate instead of checking individual access points here.
        // We shouldn't use access point in such a helper.
        boolean isCustomizedSubtitleEnabled =
                mIsWebSignin || mSigninAccessPoint == SigninAccessPoint.NTP_SIGNED_OUT_ICON;
        if (!isCustomizedSubtitleEnabled) {
            return;
        }
        String customizedSubtitle =
                mIsWebSignin
                        ? AccountPreviewPreferenceStringUtils.getSubtitleForWebSignin(
                                mActivity, preference)
                        : AccountPreviewPreferenceStringUtils.getSubtitleForDefaultFlow(
                                mActivity, preference);
        if (customizedSubtitle == null) {
            return;
        }
        AccountPickerBottomSheetStrings newStrings =
                new AccountPickerBottomSheetStrings.Builder(mAccountPickerBottomSheetStrings)
                        .setSubtitleString(customizedSubtitle)
                        .build();
        mModel.set(AccountPickerBottomSheetProperties.BOTTOM_SHEET_STRINGS, newStrings);
    }
}
