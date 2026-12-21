// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin.fullscreen_signin;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.content.Context;
import android.graphics.drawable.Drawable;
import android.text.SpannableString;
import android.text.TextUtils;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.privacy.settings.PrivacyPreferencesManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.signin.services.AccountPreviewDataService;
import org.chromium.chrome.browser.signin.services.AccountPreviewPreference;
import org.chromium.chrome.browser.signin.services.BadgeConfig;
import org.chromium.chrome.browser.signin.services.DisplayableProfileData;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.ProfileDataCache;
import org.chromium.chrome.browser.signin.services.ProfileDataUtils;
import org.chromium.chrome.browser.signin.services.SigninFlowTimestampsLogger;
import org.chromium.chrome.browser.signin.services.SigninFlowTimestampsLogger.Event;
import org.chromium.chrome.browser.signin.services.SigninFlowTimestampsLogger.FlowVariant;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.signin.services.SigninManager.SignInCallback;
import org.chromium.chrome.browser.signin.services.SigninManager.SignInStateObserver;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtils;
import org.chromium.chrome.browser.signin.services.SigninPreferencesManager;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.ui.signin.AccountPreviewPreferenceStringUtils;
import org.chromium.chrome.browser.ui.signin.ForcedSigninController;
import org.chromium.chrome.browser.ui.signin.ForcedSigninStatusProvider;
import org.chromium.chrome.browser.ui.signin.R;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncCoordinator.SigninFlow;
import org.chromium.chrome.browser.ui.signin.SigninSurveyController;
import org.chromium.chrome.browser.ui.signin.SigninUtils;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerCoordinator;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerDialogCoordinator;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninCoordinator.Delegate;
import org.chromium.components.externalauth.ExternalAuthUtils;
import org.chromium.components.signin.AccountManagerFacade;
import org.chromium.components.signin.AccountManagerFacadeProvider;
import org.chromium.components.signin.AccountUtils;
import org.chromium.components.signin.SigninFeatureMap;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.base.CoreAccountInfo;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.metrics.AccountConsistencyPromoAction;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.metrics.SigninFunnelEvent;
import org.chromium.components.signin.metrics.SignoutReason;
import org.chromium.components.sync.SyncService;
import org.chromium.components.sync.UserSelectableType;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.text.ChromeClickableSpan;
import org.chromium.ui.text.SpanApplier;
import org.chromium.ui.util.ColorUtils;
import org.chromium.ui.util.TokenHolder;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

@NullMarked
class FullscreenSigninMediatorLegacy
        implements FullscreenSigninCoordinator.Mediator,
                AccountPickerCoordinator.Listener,
                UMADialogCoordinator.Listener,
                SignInStateObserver {
    private static final String TAG = "SigninFRMediator";

    private static final int SIGNIN_ANIMATION_DELAY_MS = 600;
    private static boolean sAnimationsEnabled = true;

    private final Context mContext;
    private final ModalDialogManager mModalDialogManager;
    private final AccountManagerFacade mAccountManagerFacade;
    private @MonotonicNonNull SigninManager mSigninManager;
    private @Nullable AccountPreviewDataService mAccountPreviewDataService;

    private @MonotonicNonNull ForcedSigninStatusProvider mForcedSigninStatusProvider;
    private final Delegate mDelegate;
    private final MonotonicObservableSupplier<Boolean> mChildAccountStatusSupplier;
    private final Callback<Boolean> mChildAccountStatusObserver =
            this::onChildAccountStatusAvailable;
    private final PrivacyPreferencesManager mPrivacyPreferencesManager;
    private final @SigninAccessPoint int mAccessPoint;
    private FullscreenSigninConfig mConfig;
    private final PropertyModel mModel;

    // Two separate caches are necessary because scaling the large (110dp) animation image down
    // to the small (40dp) button size would make the child account badge unreadable.
    private @Nullable ProfileDataCache mContinueButtonProfileDataCache;
    private @Nullable ProfileDataCache mSigninAnimationProfileDataCache;
    // Both caches hold the same accounts, so only the continue button cache is observed for
    // account list changes. The animation cache is observed for profile data only.
    private final ProfileDataCache.Observer mContinueButtonObserver =
            new ContinueButtonProfileDataCacheObserver();
    private final ProfileDataCache.Observer mSigninAnimationObserver =
            new SigninAnimationProfileDataCacheObserver();
    private boolean mDestroyed;

    /** Whether the initial load phase has been completed. See {@link #onInitialLoadCompleted}. */
    private boolean mInitialLoadCompleted;

    private @Nullable AccountPickerDialogCoordinator mDialogCoordinator;
    private @Nullable AccountInfo mSelectedAccount;
    private @Nullable AccountInfo mDefaultAccount;
    private @Nullable AccountInfo mAddedAccount;
    // This field is used to save the added account email while the account info becomes available
    // on device for sign-in.
    private @Nullable String mPendingSelectedAccountEmail;
    private boolean mAllowMetricsAndCrashUploading;
    private boolean mIsSigninSupported;
    private boolean mIsSigninForcedByPolicy;
    private boolean mIsChild;
    private int mForcedSigninToken = TokenHolder.INVALID_TOKEN;

    FullscreenSigninMediatorLegacy(
            Context context,
            ModalDialogManager modalDialogManager,
            Delegate delegate,
            PrivacyPreferencesManager privacyPreferencesManager,
            FullscreenSigninConfig config,
            @SigninAccessPoint int accessPoint) {
        mContext = context;
        mModalDialogManager = modalDialogManager;
        mAccountManagerFacade = AccountManagerFacadeProvider.getInstance();
        mDelegate = delegate;
        mChildAccountStatusSupplier = delegate.getChildAccountStatusSupplier();
        mPrivacyPreferencesManager = privacyPreferencesManager;
        mAccessPoint = accessPoint;
        mConfig = config;
        mPendingSelectedAccountEmail = mConfig.selectedAccountEmail;

        boolean isNativeLoaded = mDelegate.getNativeInitializationPromise().isFulfilled();
        if (isNativeLoaded) {
            initializeProfileDataCache();
        }
        mInitialLoadCompleted =
                isNativeLoaded
                        && areAccountsLoaded()
                        && mChildAccountStatusSupplier.get() != null
                        && mDelegate.getPolicyLoadListener().get() != null;
        mModel =
                FullscreenSigninProperties.createModel(
                        this::onSelectedAccountClicked,
                        this::onContinueAsClicked,
                        this::onDismissClicked,
                        ExternalAuthUtils.getInstance().canUseGooglePlayServices()
                                && !mConfig.shouldDisableSignin,
                        mConfig.logoId,
                        mContext.getString(R.string.fre_welcome),
                        mConfig.subtitle,
                        mConfig.dismissText,
                        /* showInitialLoadProgressSpinner= */ !mInitialLoadCompleted);

        if (mInitialLoadCompleted) {
            onInitialLoadCompleted(assertNonNull(mDelegate.getPolicyLoadListener().get()));
        } else {
            mDelegate
                    .getNativeInitializationPromise()
                    .then(
                            result -> {
                                onNativeLoaded();
                            });
            mDelegate.getPolicyLoadListener().onAvailable(hasPolicies -> onPolicyLoad());
            mChildAccountStatusSupplier.addSyncObserverAndPostIfNonNull(
                    mChildAccountStatusObserver);
        }

        SigninMetricsUtils.logSigninStarted(accessPoint);
    }

    @Override
    public PropertyModel getModel() {
        return mModel;
    }

    // TODO(crbug.com/486190792): Remove once FREStringChanges feature is launched.
    @Override
    public void setConfig(FullscreenSigninConfig config) {
        String oldSubtitle = mConfig.subtitle;
        mConfig = config;
        if (mInitialLoadCompleted) {
            mModel.set(FullscreenSigninProperties.TITLE_STRING, getTitleText());
            if (TextUtils.equals(
                    mModel.get(FullscreenSigninProperties.SUBTITLE_STRING), oldSubtitle)) {
                mModel.set(FullscreenSigninProperties.SUBTITLE_STRING, mConfig.subtitle);
            }
        }
    }

    @Override
    public Drawable getProfilePictureForTesting() {
        return mModel.get(FullscreenSigninProperties.PROFILE_PICTURE);
    }

    @Override
    public void setStartAnimationForTesting(boolean start) {
        mModel.set(FullscreenSigninProperties.START_ANIMATION, start);
    }

    @Override
    public @Nullable BadgeConfig getSigninAnimationBadgeConfigForTesting() {
        if (mSigninAnimationProfileDataCache == null || mSelectedAccount == null) return null;
        return mSigninAnimationProfileDataCache.getBadgeConfigForTesting( // IN-TEST
                mSelectedAccount.getId());
    }

    @Override
    public @Nullable BadgeConfig getContinueButtonBadgeConfigForTesting() {
        if (mContinueButtonProfileDataCache == null || mSelectedAccount == null) return null;
        return mContinueButtonProfileDataCache.getBadgeConfigForTesting( // IN-TEST
                mSelectedAccount.getId());
    }

    @Override
    public void destroy() {
        assert !mDestroyed;
        mChildAccountStatusSupplier.removeObserver(mChildAccountStatusObserver);
        if (mContinueButtonProfileDataCache != null) {
            mContinueButtonProfileDataCache.removeObserver(mContinueButtonObserver);
            mContinueButtonProfileDataCache = null;
        }
        if (mSigninAnimationProfileDataCache != null) {
            mSigninAnimationProfileDataCache.removeObserver(mSigninAnimationObserver);
            mSigninAnimationProfileDataCache = null;
        }
        if (mForcedSigninStatusProvider != null) {
            mForcedSigninStatusProvider.hideForcedSigninScreen(mForcedSigninToken);
            mForcedSigninToken = TokenHolder.INVALID_TOKEN;
        }
        if (mSigninManager != null) {
            mSigninManager.removeSignInStateObserver(this);
        }
        mDestroyed = true;
    }

    /**
     * Resets the sign-in progress and animation state of the model. Must only be called when the
     * user navigates back to the sign-in screen with the back button, as it also notifies the
     * delegate that the promo is shown again (see {@link
     * FullscreenSigninCoordinator.Delegate#logPromoShownFunnelEventOnBackPress}).
     */
    @Override
    public void reset() {
        mModel.set(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER_WITH_TEXT, false);
        mModel.set(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER, false);
        mModel.set(FullscreenSigninProperties.ANIMATOR_LISTENER, null);
        mModel.set(FullscreenSigninProperties.START_ANIMATION, false);
        // The sign-in animation replaced the title and the logo.
        mModel.set(FullscreenSigninProperties.TITLE_STRING, getTitleText());
        mModel.set(FullscreenSigninProperties.PROFILE_PICTURE, null);
        refreshAccountsIfLoaded();
        refreshSigninSupported();
        logPromoShownFunnelEvent(/* isBackPress= */ true);
    }

    private void onNativeLoaded() {
        // This happens asynchronously, so this check is necessary to ensure we don't interact with
        // the delegate after the mediator is destroyed. See https://crbug.com/40214143.
        if (mDestroyed) return;

        mDelegate.recordNativeInitializedHistogram();
        if (mContinueButtonProfileDataCache == null) {
            initializeProfileDataCache();
        }
        checkWhetherInitialLoadCompleted(FullscreenSigninLoadPoint.NATIVE_INITIALIZATION);
    }

    private void onChildAccountStatusAvailable(boolean isChild) {
        mChildAccountStatusSupplier.removeObserver(mChildAccountStatusObserver);
        checkWhetherInitialLoadCompleted(FullscreenSigninLoadPoint.CHILD_STATUS_LOAD);
    }

    private void onPolicyLoad() {
        checkWhetherInitialLoadCompleted(FullscreenSigninLoadPoint.POLICY_LOAD);
    }

    /** Checks the initial load status. See {@link #onInitialLoadCompleted} for details. */
    private void checkWhetherInitialLoadCompleted(@FullscreenSigninLoadPoint int slowestLoadPoint) {
        // This happens asynchronously, so this check is necessary to ensure we don't interact with
        // the delegate after the mediator is destroyed. See https://crbug.com/40214143.
        if (mDestroyed) return;

        // The initialization flow requires native to be ready before the initial loading spinner
        // can be hidden. The caches are created once native is ready, in onNativeLoaded().
        if (mContinueButtonProfileDataCache == null) return;

        // We need the account fetching to be complete before we can hide the initial loading
        // spinner.
        if (!areAccountsLoaded()) return;

        if (mChildAccountStatusSupplier.get() != null
                && mDelegate.getPolicyLoadListener().get() != null
                && !mInitialLoadCompleted) {
            mInitialLoadCompleted = true;
            onInitialLoadCompleted(mDelegate.getPolicyLoadListener().get());
            mDelegate.recordLoadCompletedHistograms(slowestLoadPoint);
        }
    }

    /**
     * Called when the initial load phase is completed.
     *
     * <p>After creation, {@link FullscreenSigninView} displays a loading spinner that is shown
     * until policies and the child account status are being checked. If needed, that phase also
     * waits for the native to be loaded (for example, if any app restrictions are detected). This
     * method is invoked when this initial waiting phase is over and the "Continue" button can be
     * displayed. It checks policies and child accounts to decide which version of the UI to
     * display.
     *
     * @param hasPolicies Whether any enterprise policies have been found on the device. 'true' here
     *     also means that native has been initialized.
     */
    private void onInitialLoadCompleted(boolean hasPolicies) {
        if (mDestroyed) return;

        Log.i(TAG, "#onInitialLoadCompleted() hasPolicies:%s", hasPolicies);
        Profile profile = getProfile();
        List<AccountInfo> accounts = getAccounts();
        updateAccounts(accounts);
        mSigninManager = assertNonNull(IdentityServicesProvider.get().getSigninManager(profile));
        mAccountPreviewDataService =
                IdentityServicesProvider.get().getAccountPreviewDataService(profile);
        mForcedSigninStatusProvider = ForcedSigninStatusProvider.getForProfile(profile);

        // If no account was preselected or just added, set the preferred account as default
        // before showing the UI. This is necessary to override the previously selected account
        // in case updateAccount is called before the initial load completion.
        AccountPreviewPreference accountPreference = null;
        if (getPreselectedAccountEmail() == null
                && mPendingSelectedAccountEmail == null
                && mAddedAccount == null) {
            if (!accounts.isEmpty()) {
                accountPreference = getValidAccountPreference(accounts);
                if (accountPreference != null) {
                    mDefaultAccount =
                            assertNonNull(
                                    AccountUtils.findAccountByGaiaId(
                                            accounts, accountPreference.getGaiaId()));
                    setSelectedAccount(mDefaultAccount);
                }
            }
        }

        // 1. Update all fields.
        mIsSigninSupported = isSigninSupported(profile);
        if (hasPolicies) {
            mAllowMetricsAndCrashUploading =
                    mPrivacyPreferencesManager.isUsageAndCrashReportingPermittedByPolicy();
            mIsSigninForcedByPolicy = ForcedSigninController.isForcedSigninPolicyEnabled();
        } else {
            mAllowMetricsAndCrashUploading = true;
            mIsSigninForcedByPolicy = false;
        }

        // The account of a sign-in deep link that isn't on the device would have to be added
        // first. When the device doesn't allow that, this screen can't sign the user in.
        final boolean isSelectedAccountMissing = isSelectedAccountMissing();
        if (isSelectedAccountMissing && !mSigninManager.canAddAccount()) {
            abortFlowBecauseAccountCantBeAdded();
            return;
        }

        // SIGNIN_ALLOWED may have been turned off since the flow started, e.g. by the BrowserSignin
        // policy. Like refreshSigninSupported(), end the flow on screens without a welcome
        // version. Not for other reasons that sign-in isn't supported: launchers don't check all of
        // them, so the flow would close right away without a message.
        if (!mDelegate.isWelcomeScreenSupported()
                && !UserPrefs.get(profile).getBoolean(Pref.SIGNIN_ALLOWED)) {
            abortFlowBecauseSigninIsNotSupported();
            return;
        }

        // Sign-in can become allowed or disallowed while this screen is shown, e.g. when the
        // BrowserSignin policy arrives through cloud policy.
        // TODO(crbug.com/579875669): Do the same in FullscreenSigninMediator.
        mSigninManager.addSignInStateObserver(this);

        mForcedSigninToken =
                mIsSigninForcedByPolicy
                        ? mForcedSigninStatusProvider.showForcedSigninScreen()
                        : TokenHolder.INVALID_TOKEN;

        // 2. Update the property model.
        mModel.set(
                FullscreenSigninProperties.SHOW_ENTERPRISE_MANAGEMENT_NOTICE,
                hasPolicies && mDelegate.shouldDisplayManagementNoticeOnManagedDevices());
        updateSigninSupportedProperties(profile, accountPreference);

        mModel.set(
                FullscreenSigninProperties.FOOTER_STRING,
                getFooterString(!mAllowMetricsAndCrashUploading));
        mModel.set(FullscreenSigninProperties.SHOW_INITIAL_LOAD_PROGRESS_SPINNER, false);

        // Apply supervised account properties
        // TODO(crbug.com/485515355): Read the capability from the AccountInfo that IdentityManager
        // provides, rather than from AccountManagerFacade.
        AccountUtils.checkIsSubjectToParentalControls(
                mAccountManagerFacade, accounts, this::onChildAccountStatusReady);

        logPromoShownFunnelEvent(/* isBackPress= */ false);
        // Directly start the flow to add a selected account if it is specified in the config for
        // signin and does not already exist on the device.
        if (isSelectedAccountMissing) {
            mDelegate.addAccount(mConfig.selectedAccountEmail);
        }
        mDelegate.onInitialLoadCompleted();
    }

    /**
     * Ends the flow with a toast, because this screen would have to add an account and the device
     * doesn't allow that.
     */
    private void abortFlowBecauseAccountCantBeAdded() {
        // The loading spinner keeps covering the screen's content, so that nothing can be tapped
        // while the screen fades out. It's set again here, because the model starts without it
        // when the initial load was already complete when this mediator was created.
        mModel.set(FullscreenSigninProperties.SHOW_INITIAL_LOAD_PROGRESS_SPINNER, true);
        SigninUtils.showCantAddAccountToast(mContext);
        mDelegate.abortFlow();
    }

    /** Ends the flow because sign-in isn't supported and this screen has no welcome version. */
    private void abortFlowBecauseSigninIsNotSupported() {
        // As in abortFlowBecauseAccountCantBeAdded(), hide the screen's content while the screen
        // fades out, so that nothing can be tapped.
        mModel.set(FullscreenSigninProperties.SHOW_INITIAL_LOAD_PROGRESS_SPINNER, true);
        mDelegate.abortFlow();
    }

    /**
     * Logs the Signin.SigninFunnel.{AccessPoint} promo shown event, with or without an account
     * depending on whether an account is currently selected and if sign-in is allowed.
     *
     * @param isBackPress Whether the promo is shown again because the user navigated back to the
     *     sign-in screen. In that case, logging is delegated to {@link
     *     FullscreenSigninCoordinator.Delegate#logPromoShownFunnelEventOnBackPress}.
     */
    private void logPromoShownFunnelEvent(boolean isBackPress) {
        if (mDestroyed || !mInitialLoadCompleted || !mIsSigninSupported) return;
        @SigninFunnelEvent
        int event =
                mSelectedAccount != null
                        ? SigninFunnelEvent.PROMO_SHOWN_WITH_ACCOUNT
                        : SigninFunnelEvent.PROMO_SHOWN_NO_ACCOUNT;
        if (isBackPress) {
            // Only flows that reuse the FullscreenSigninCoordinator on back press (e.g. the FRE)
            // should log another promo shown event.
            mDelegate.logPromoShownFunnelEventOnBackPress(mAccessPoint, event);
        } else {
            SigninMetricsUtils.logSigninFunnelEvent(mAccessPoint, event);
        }
    }

    /**
     * Creates the caches, which provide account list changes as well as profile images and badges.
     * Called once, after native is initialized. Before that, the initial load spinner covers the
     * UI, so accounts are not needed.
     */
    private void initializeProfileDataCache() {
        assert mDelegate.getNativeInitializationPromise().isFulfilled();
        assert mContinueButtonProfileDataCache == null;
        assert mSigninAnimationProfileDataCache == null;
        IdentityManager identityManager = getIdentityManager();

        mContinueButtonProfileDataCache =
                ProfileDataCache.createWithDefaultImageSize(mContext, identityManager);
        mContinueButtonProfileDataCache.addObserver(mContinueButtonObserver);
        // Create a separate cache for the sign-in animation. We use the logo height (110dp)
        // to ensure the profile picture is high-resolution when it replaces the Chrome logo.
        // A separate cache is used because scaling a 110dp image back down to 40dp for the
        // "Continue" button would make the child account badge nearly invisible.
        mSigninAnimationProfileDataCache =
                ProfileDataCache.create(
                        mContext, identityManager, R.dimen.fullscreen_signin_logo_default_height);
        mSigninAnimationProfileDataCache.addObserver(mSigninAnimationObserver);
        updateSelectedAccountData();
    }

    /** Returns whether this screen can sign the user in. */
    private boolean isSigninSupported(Profile profile) {
        // SigninManager.isSigninAllowed() isn't used, since it's false once the user is signed in,
        // e.g. after going back from the next page. SigninManager.isSigninSupported() is last
        // because it can enter the device into a field trial, through canAddAccount().
        return !mConfig.shouldDisableSignin
                && UserPrefs.get(profile).getBoolean(Pref.SIGNIN_ALLOWED)
                && assertNonNull(mSigninManager)
                        .isSigninSupported(/* requireUpdatedPlayServices= */ true);
    }

    private String getTitleText() {
        if (mIsSigninForcedByPolicy) {
            return mContext.getString(R.string.signin_fre_title_signin_forced_by_policy);
        }
        if (!mIsSigninSupported) {
            return mContext.getString(R.string.fre_welcome);
        }
        return mConfig.title;
    }

    private @Nullable String getSubtitleText(
            Profile profile,
            boolean hasPolicies,
            @Nullable AccountPreviewPreference shownAccountPreference) {
        if (!mIsSigninSupported || mIsChild) {
            return null;
        }
        if (mIsSigninForcedByPolicy) {
            return mContext.getString(R.string.signin_fre_subtitle_signin_forced_by_policy);
        } else if (hasPolicies && mDelegate.shouldDisplayManagementNoticeOnManagedDevices()) {
            return null;
        }

        SyncService syncService = SyncServiceFactory.getForProfile(profile);
        assumeNonNull(syncService);
        boolean isSyncDataManaged = false;
        for (int typeId = UserSelectableType.FIRST_TYPE;
                typeId <= UserSelectableType.LAST_TYPE;
                typeId++) {
            if (syncService.isTypeManagedByPolicy(typeId)) {
                isSyncDataManaged = true;
                break;
            }
        }
        if (isSyncDataManaged) {
            return mContext.getString(R.string.signin_fre_subtitle_without_sync);
        }
        // TODO(crbug.com/553530451): Migrate access point specific subtitle customization to a per
        // access point string delegate instead of checking individual access points here.
        boolean isCustomizedSubtitleEnabled =
                mAccessPoint == SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO;
        if (isCustomizedSubtitleEnabled && shownAccountPreference != null) {
            String customizedSubtitle =
                    AccountPreviewPreferenceStringUtils.getSubtitleForDefaultFlow(
                            mContext, shownAccountPreference);
            if (customizedSubtitle != null) {
                return customizedSubtitle;
            }
        }
        return mConfig.subtitle;
    }

    /**
     * Updates the properties that depend on whether sign-in is supported. Called on initial load,
     * and again when sign-in becomes allowed or disallowed.
     *
     * @param accountPreference The preferred account to tailor the subtitle to, if any.
     */
    private void updateSigninSupportedProperties(
            Profile profile, @Nullable AccountPreviewPreference accountPreference) {
        mModel.set(FullscreenSigninProperties.IS_SIGNIN_SUPPORTED, mIsSigninSupported);
        updateShouldHideDismissButton();
        mModel.set(FullscreenSigninProperties.TITLE_STRING, getTitleText());
        mModel.set(
                FullscreenSigninProperties.SUBTITLE_STRING,
                getSubtitleText(
                        profile,
                        assertNonNull(mDelegate.getPolicyLoadListener().get()),
                        accountPreference));
    }

    private void updateShouldHideDismissButton() {
        mModel.set(
                FullscreenSigninProperties.SHOULD_HIDE_DISMISS_BUTTON,
                mIsChild || mIsSigninForcedByPolicy || !mIsSigninSupported);
    }

    /** Returns whether an account is selected in the config and isn't on the device. */
    private boolean isSelectedAccountMissing() {
        if (mConfig.selectedAccountEmail == null) {
            return false;
        }

        if (!assumeNonNull(mContinueButtonProfileDataCache).getAccounts().isFulfilled()) {
            throw new IllegalStateException(
                    "The ProfileDataCache accounts promise should be fulfilled before calling"
                            + " onInitialLoadCompleted.");
        }
        List<DisplayableProfileData> accounts =
                mContinueButtonProfileDataCache.getAccounts().getResult();

        final DisplayableProfileData selectedProfileData =
                ProfileDataUtils.findProfileDataByEmail(accounts, mConfig.selectedAccountEmail);
        // An account that is on the device but hidden from the account list isn't missing.
        return selectedProfileData == null && getPreselectedAccountEmail() != null;
    }

    @Override
    public void onAccountAdded(String accountEmail) {
        if (mDestroyed) return;
        SigninMetricsUtils.logSigninFunnelEvent(mAccessPoint, SigninFunnelEvent.ACCOUNT_ADDED);
        var accounts = getAccountsIfLoadedOrEmpty();
        mAddedAccount = AccountUtils.findAccountByEmail(accounts, accountEmail);
        if (mAddedAccount == null) {
            mPendingSelectedAccountEmail = accountEmail;
            return;
        }

        setSelectedAccount(mAddedAccount);
        if (mDialogCoordinator != null) mDialogCoordinator.dismissDialog();
    }

    @Override
    public void onAddAccountCanceled() {
        if (getPreselectedAccountEmail() == null) {
            return;
        }
        mDelegate.abortFlow();
    }

    @Override
    public void onDeviceLockCanceled() {
        // No-op: onContinueAsClicked() launches device lock without disabling the screen, so it is
        // still interactive.
    }

    /** Observes the continue button cache for both account list and profile data changes. */
    private class ContinueButtonProfileDataCacheObserver implements ProfileDataCache.Observer {
        @Override
        public void onAccountsUpdated(List<DisplayableProfileData> accounts) {
            updateAccountsAndCheck(getAccountsIfLoadedOrEmpty());
        }

        @Override
        public void onProfileDataUpdated(DisplayableProfileData profileData) {
            if (mSelectedAccount != null
                    && mSelectedAccount.getId().equals(profileData.getAccountId())) {
                updateSelectedAccountData();
            }
        }
    }

    /** Observes the sign-in animation cache for profile data changes only. */
    private class SigninAnimationProfileDataCacheObserver implements ProfileDataCache.Observer {
        @Override
        public void onAccountsUpdated(List<DisplayableProfileData> accounts) {}

        @Override
        public void onProfileDataUpdated(DisplayableProfileData profileData) {
            if (mSelectedAccount != null
                    && mSelectedAccount.getId().equals(profileData.getAccountId())) {
                updateSelectedAccountData();
            }
        }
    }

    private void updateAccountsAndCheck(List<AccountInfo> accounts) {
        updateAccounts(accounts);
        checkWhetherInitialLoadCompleted(FullscreenSigninLoadPoint.ACCOUNT_FETCHING);
    }

    @Override
    public void onAccountSelected(AccountInfo account) {
        // An account was selected in the account picker.
        if (mDefaultAccount != null && account.getId().equals(mDefaultAccount.getId())) {
            SigninMetricsUtils.logSigninFunnelEvent(
                    mAccessPoint, SigninFunnelEvent.DEFAULT_ACCOUNT_SELECTED);
        } else {
            SigninMetricsUtils.logSigninFunnelEvent(
                    mAccessPoint, SigninFunnelEvent.NON_DEFAULT_ACCOUNT_SELECTED);
        }
        selectAccount(account);
    }

    /** Selects {@code account} and closes the account picker if it is open. */
    private void selectAccount(AccountInfo account) {
        if (mPendingSelectedAccountEmail != null) {
            // If the user manually selects an account before the pending selection is available in
            // the account list, clear the pending email to prevent it from overriding the user's
            // manual choice in #updateAccounts().
            mPendingSelectedAccountEmail = null;
        }
        setSelectedAccount(account);
        if (mDialogCoordinator != null) mDialogCoordinator.dismissDialog();
    }

    /** Called when the account picker dialog is dismissed without selecting an account. */
    private void onAccountPickerDismissed() {
        if (mDestroyed) return;
        SigninMetricsUtils.logSigninFunnelEvent(
                mAccessPoint, SigninFunnelEvent.ACCOUNT_PICKER_DISMISSED);
    }

    @Override
    public void addAccount() {
        // "Add account to device" was clicked in the account picker.
        SigninMetricsUtils.logSigninFunnelEvent(
                mAccessPoint, SigninFunnelEvent.ACCOUNT_PICKER_ADD_ACCOUNT_CLICKED);
        mDelegate.addAccount(getPreselectedAccountEmail());
    }

    /** Implements {@link UMADialogCoordinator.Listener} */
    @Override
    public void onAllowMetricsAndCrashUploadingChecked(boolean allowMetricsAndCrashUploading) {
        mAllowMetricsAndCrashUploading = allowMetricsAndCrashUploading;
    }

    /** Implements {@link SignInStateObserver}. */
    @Override
    public void onSignInAllowedChanged() {
        if (mDestroyed) return;
        // Keep the screen as is while signing in. onSignInAborted() and reset() apply the change.
        if (isContinueOrDismissClicked()) return;
        refreshSigninSupported();
        if (!mIsSigninSupported && mDialogCoordinator != null) {
            // Close the account picker, which selects the account to sign in with.
            mDialogCoordinator.dismissDialog();
        }
    }

    /**
     * Updates the screen if sign-in became allowed or disallowed. Screens without a welcome version
     * end the flow instead when sign-in isn't supported.
     */
    private void refreshSigninSupported() {
        if (!mInitialLoadCompleted) return;
        Profile profile = getProfile();
        boolean isSigninSupported = isSigninSupported(profile);
        if (isSigninSupported == mIsSigninSupported) return;

        mIsSigninSupported = isSigninSupported;
        if (!mIsSigninSupported && !mDelegate.isWelcomeScreenSupported()) {
            abortFlowBecauseSigninIsNotSupported();
            return;
        }
        // Read the preferred account again, as the service clears it when sign-in becomes
        // disallowed.
        updateSigninSupportedProperties(
                profile, getValidAccountPreference(getAccountsIfLoadedOrEmpty()));
    }

    private void openUmaDialog() {
        new UMADialogCoordinator(
                mContext, mModalDialogManager, this, mAllowMetricsAndCrashUploading);
    }

    /**
     * Callback for the PropertyKey {@link FullscreenSigninProperties#ON_SELECTED_ACCOUNT_CLICKED}.
     */
    private void onSelectedAccountClicked() {
        if (isContinueOrDismissClicked()) return;
        SigninMetricsUtils.logSigninFunnelEvent(
                mAccessPoint, SigninFunnelEvent.CHOOSE_OTHER_ACCOUNT_CLICKED);

        IdentityManager identityManager =
                IdentityServicesProvider.get()
                        .getIdentityManager(
                                assumeNonNull(mDelegate.getProfileSupplier().get())
                                        .getOriginalProfile());
        mDialogCoordinator =
                new AccountPickerDialogCoordinator(
                        mContext,
                        this,
                        this::onAccountPickerDismissed,
                        mModalDialogManager,
                        assertNonNull(identityManager),
                        assertNonNull(mSigninManager));
        SigninMetricsUtils.logSigninFunnelEvent(
                mAccessPoint, SigninFunnelEvent.ACCOUNT_PICKER_SHOWN);
    }

    /** Callback for the PropertyKey {@link FullscreenSigninProperties#ON_CONTINUE_AS_CLICKED}. */
    private void onContinueAsClicked() {
        assert mDelegate.getNativeInitializationPromise().isFulfilled();
        if (isContinueOrDismissClicked()) return;
        assert !mModel.get(FullscreenSigninProperties.SHOW_INITIAL_LOAD_PROGRESS_SPINNER)
                : "The continue button shouldn't be visible while the load spinner is shown!";

        if (!mModel.get(FullscreenSigninProperties.IS_SIGNIN_SUPPORTED)) {
            mDelegate.acceptTermsOfService(mAllowMetricsAndCrashUploading);
            mDelegate.advanceToNextPage();
            return;
        }
        if (mSelectedAccount == null) {
            // Without an account, the button starts the add account flow instead of signing in.
            SigninMetricsUtils.logSigninFunnelEvent(
                    mAccessPoint, SigninFunnelEvent.ADD_ACCOUNT_CLICKED);
            mDelegate.addAccount(getPreselectedAccountEmail());
            return;
        }

        SigninMetricsUtils.logSigninFunnelEvent(
                mAccessPoint, SigninFunnelEvent.SIGNIN_BUTTON_CLICKED);
        if (DeviceInfo.isAutomotive()) {
            mDelegate.displayDeviceLockPage(mSelectedAccount.getId());
            return;
        }
        proceedWithSignIn();
    }

    /** Accepts ToS and completes the account sign-in with the selected account. */
    @Override
    public void proceedWithSignIn() {
        // This is needed to get metrics/crash reports from the sign-in flow itself.
        mDelegate.acceptTermsOfService(mAllowMetricsAndCrashUploading);
        mDelegate.recordUserSignInHistograms(getSigninPromoAction());
        SigninFlowTimestampsLogger signinTimestampsLogger =
                SigninFlowTimestampsLogger.startLogging(FlowVariant.FULLSCREEN);
        // If the user signs into an account on the FRE, goes to the next page and presses
        // back to come back to the welcome screen, then there will already be an account signed in.
        AccountInfo signedInAccount = getSignedInAccount();
        if (signedInAccount != null
                && mSelectedAccount != null
                && signedInAccount.getId().equals(mSelectedAccount.getId())) {
            mDelegate.advanceToNextPage();
            return;
        }

        if (mSelectedAccount != null) {
            mModel.set(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER_WITH_TEXT, true);
            startSignInAnimation(signinTimestampsLogger);
        }
    }

    /**
     * Starts the sign-in animation.
     *
     * @param signinTimestampsLogger a logger for signin flow events.
     */
    private void startSignInAnimation(SigninFlowTimestampsLogger signinTimestampsLogger) {
        DisplayableProfileData profileData =
                mModel.get(FullscreenSigninProperties.BOTTOM_GROUP_ACCOUNT_DATA);
        mModel.set(
                FullscreenSigninProperties.TITLE_STRING,
                String.format(
                        mContext.getString(R.string.signed_in_fre_title),
                        profileData.getGivenNameOrFullNameOrEmail()));
        mModel.set(
                FullscreenSigninProperties.PROFILE_PICTURE,
                // If the signin animation is starting, an account should already have been selected
                // and the sign-in animation profile picture data cache should have been
                // initialized.
                assumeNonNull(mSigninAnimationProfileDataCache)
                        .getById(assumeNonNull(mSelectedAccount).getId())
                        .getImage());
        if (sAnimationsEnabled) {
            mModel.set(FullscreenSigninProperties.SHOW_ANIMATION, mConfig.logoId == 0);
            if (mConfig.logoId != 0) {
                // The animation view is hidden when a custom logo is used, so the animation would
                // never end. Only wait for the delay that lets users read the welcome text.
                ThreadUtils.postOnUiThreadDelayed(
                        () -> finishSignIn(signinTimestampsLogger), SIGNIN_ANIMATION_DELAY_MS);
                return;
            }
            mModel.set(
                    FullscreenSigninProperties.ANIMATOR_LISTENER,
                    new AnimatorListenerAdapter() {
                        @Override
                        public void onAnimationEnd(Animator animation) {
                            if (mDestroyed) return;
                            mModel.set(FullscreenSigninProperties.ANIMATOR_LISTENER, null);
                            mModel.set(FullscreenSigninProperties.SHOW_ANIMATION, false);
                            mModel.set(FullscreenSigninProperties.START_ANIMATION, false);

                            // To give users more time to read the welcome text, we will wait for a
                            // delay time (according to UX request).
                            ThreadUtils.postOnUiThreadDelayed(
                                    () -> finishSignIn(signinTimestampsLogger),
                                    SIGNIN_ANIMATION_DELAY_MS);
                        }

                        @Override
                        public void onAnimationCancel(Animator animation) {
                            getSigninCallback(signinTimestampsLogger).onSignInAborted();
                        }
                    });
            // PROFILE_PICTURE is expected to be set before starting the animation.
            mModel.set(FullscreenSigninProperties.START_ANIMATION, true);
        } else {
            finishSignIn(signinTimestampsLogger);
        }
    }

    /**
     * Finishes the sign-in flow, either by signing out and then in with the selected account, or by
     * checking for account management and signing in with the selected account.
     *
     * @param signinTimestampsLogger a logger for signin flow events.
     */
    private void finishSignIn(SigninFlowTimestampsLogger signinTimestampsLogger) {
        if (mDestroyed) return;
        AccountInfo signedInAccount = getSignedInAccount();
        final SignInCallback signInCallback = getSigninCallback(signinTimestampsLogger);
        assumeNonNull(mSelectedAccount);
        if (signedInAccount != null) {
            // If there already exists another signed-in account, first
            // sign-out and then sign-in with the selected account.
            signOutThenSignInWithSelectedAccount(
                    mSelectedAccount, signinTimestampsLogger, signInCallback);
        } else {
            checkAccountManagementAndSignIn(
                    mSelectedAccount, signinTimestampsLogger, signInCallback);
        }
    }

    /** Performs sign-in after confirming account management with the user, if necessary. */
    private void checkAccountManagementAndSignIn(
            AccountInfo account,
            SigninFlowTimestampsLogger signinTimestampsLogger,
            SignInCallback signInCallback) {
        FreManagementNoticeDialogHelper.checkAccountManagementAndSignIn(
                account,
                assertNonNull(mSigninManager),
                signinTimestampsLogger,
                mAccessPoint,
                /* isSigninForced= */ mIsChild || mIsSigninForcedByPolicy,
                signInCallback,
                mContext,
                mModalDialogManager,
                mDelegate);
    }

    /**
     * @param signinTimestampsLogger a logger for signin flow events.
     * @return a {@link SignInCallback} that reacts to sign-in being completed or aborted.
     */
    private SignInCallback getSigninCallback(SigninFlowTimestampsLogger signinTimestampsLogger) {
        return new SignInCallback() {
            @Override
            public void onSignInComplete() {
                if (mDestroyed) return;
                signinTimestampsLogger.recordTimestamp(Event.SIGNIN_COMPLETED);
                if (mConfig.signinSurveyType != null) {
                    SigninSurveyController.registerTrigger(getProfile(), mConfig.signinSurveyType);
                }
                mDelegate.advanceToNextPage();
            }

            @Override
            public void onSignInAborted() {
                if (mDestroyed) return;
                signinTimestampsLogger.recordTimestamp(Event.SIGNIN_ABORTED);
                // TODO(crbug.com/40790332): For now we enable the buttons again to not
                // block the users from continuing to the next page. Should show a dialog
                // with the signin error.
                mModel.set(
                        FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER_WITH_TEXT, false);
                mModel.set(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER, false);
                mModel.set(FullscreenSigninProperties.LOGO_DRAWABLE_ID, mConfig.logoId);
                mModel.set(FullscreenSigninProperties.SHOW_ANIMATION, mConfig.logoId == 0);
                mModel.set(FullscreenSigninProperties.TITLE_STRING, getTitleText());
                mModel.set(FullscreenSigninProperties.ANIMATOR_LISTENER, null);
                mModel.set(FullscreenSigninProperties.START_ANIMATION, false);
                mModel.set(FullscreenSigninProperties.PROFILE_PICTURE, null);
                refreshAccountsIfLoaded();
                refreshSigninSupported();
            }
        };
    }

    /**
     * Signs out from the current account and then signs in with the selected account.
     *
     * @param selectedAccount The account to sign in with.
     * @param signinTimestampsLogger a logger for signin flow events.
     * @param signInCallback The callback to be called after sign-in completes or aborts.
     */
    private void signOutThenSignInWithSelectedAccount(
            AccountInfo selectedAccount,
            SigninFlowTimestampsLogger signinTimestampsLogger,
            SignInCallback signInCallback) {
        Runnable signOutCallback =
                () -> {
                    if (mDestroyed) return;
                    checkAccountManagementAndSignIn(
                            selectedAccount, signinTimestampsLogger, signInCallback);
                };
        assumeNonNull(mSigninManager).signOut(SignoutReason.ABORT_SIGNIN, signOutCallback);
    }

    /**
     * Returns the original {@link Profile} of the user. Must only be called after native is
     * initialized, as the profile is available by then.
     */
    private Profile getProfile() {
        return assertNonNull(mDelegate.getProfileSupplier().get()).getOriginalProfile();
    }

    private IdentityManager getIdentityManager() {
        return assertNonNull(IdentityServicesProvider.get().getIdentityManager(getProfile()));
    }

    /**
     * Returns the signed-in {@link AccountInfo} of the user, or null if the user isn't signed in.
     */
    private @Nullable AccountInfo getSignedInAccount() {
        return getIdentityManager().getPrimaryAccountInfo();
    }

    private @AccountConsistencyPromoAction int getSigninPromoAction() {
        assert mSelectedAccount != null;
        if (mDefaultAccount != null && mSelectedAccount.getId().equals(mDefaultAccount.getId())) {
            return AccountConsistencyPromoAction.SIGNED_IN_WITH_DEFAULT_ACCOUNT;
        } else if (mAddedAccount != null
                && mSelectedAccount.getId().equals(mAddedAccount.getId())) {
            return AccountConsistencyPromoAction.SIGNED_IN_WITH_ADDED_ACCOUNT;
        }
        return AccountConsistencyPromoAction.SIGNED_IN_WITH_NON_DEFAULT_ACCOUNT;
    }

    /** Callback for the PropertyKey {@link FullscreenSigninProperties#ON_DISMISS_CLICKED}. */
    private void onDismissClicked() {
        if (isContinueOrDismissClicked()) return;
        assert !mModel.get(FullscreenSigninProperties.SHOW_INITIAL_LOAD_PROGRESS_SPINNER)
                : "The dismiss button shouldn't be visible while the load spinner is shown!";

        assert mDelegate.getNativeInitializationPromise().isFulfilled();

        SigninMetricsUtils.logSigninFunnelEvent(
                mAccessPoint, SigninFunnelEvent.SIGNIN_DECLINED_BUTTON_CLICKED);
        dismiss();
    }

    /** Dismisses the sign-in page and continues without a signed-in account. */
    @Override
    public void dismiss() {
        mDelegate.recordSigninDismissedHistograms();
        mDelegate.acceptTermsOfService(mAllowMetricsAndCrashUploading);
        SigninPreferencesManager.getInstance().temporarilySuppressNewTabPagePromos();
        // If switching account, dismissing the page should not sign the user out of the already
        // signed in account.
        if (mConfig.signinFlow != SigninFlow.SWITCH_ACCOUNT
                && getIdentityManager().hasPrimaryAccount()) {
            mModel.set(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER, true);
            Runnable signOutCallback =
                    () -> {
                        if (mDestroyed) {
                            // FirstRunActivity was destroyed while we were waiting for the
                            // sign-out.
                            return;
                        }

                        mDelegate.advanceToNextPage();
                    };
            assumeNonNull(mSigninManager).signOut(SignoutReason.ABORT_SIGNIN, signOutCallback);
        } else {
            mDelegate.advanceToNextPage();
        }
    }

    /**
     * Returns whether the user has already clicked either 'Continue' or 'Dismiss'. If the user has
     * pressed either of the two buttons consecutive taps are ignored. See crbug.com/40214140 for
     * details.
     */
    @Override
    public boolean isContinueOrDismissClicked() {
        // These property keys are set when continue or dismiss button is clicked respectively.
        return mModel.get(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER_WITH_TEXT)
                || mModel.get(FullscreenSigninProperties.SHOW_SIGNIN_PROGRESS_SPINNER);
    }

    private void setSelectedAccount(AccountInfo account) {
        mSelectedAccount = account;
        updateSelectedAccountData();
    }

    // TODO(crbug.com/485515355): Consider splitting into two methods, one updating
    // BOTTOM_GROUP_ACCOUNT_DATA and one updating PROFILE_PICTURE, to simplify cache observer logic.
    private void updateSelectedAccountData() {
        if (mSelectedAccount == null) return;

        if (mContinueButtonProfileDataCache != null
                && mContinueButtonProfileDataCache.getAccounts().isFulfilled()) {
            // Both caches are initialized together so they're either both null or none of them are.
            assert mSigninAnimationProfileDataCache != null;

            mModel.set(
                    FullscreenSigninProperties.BOTTOM_GROUP_ACCOUNT_DATA,
                    mContinueButtonProfileDataCache.getById(mSelectedAccount.getId()));
            mModel.set(FullscreenSigninProperties.ENABLE_ACCOUNT_SELECTION, !mIsChild);

            // Until real data arrives, PROFILE_PICTURE is a placeholder silhouette.
            // When the sign-in animation starts, it sets the PROFILE_PICTURE and then sets
            // START_ANIMATION to true in the model.
            // We perform the check below because if START_ANIMATION is false, we are still
            // displaying the Chrome icon. In that scenario, the arrival of the profile picture data
            // should not cause the Chrome icon to be replaced. However, if the animation has
            // already started, we'll replace the placeholder with the real profile image.
            if (mModel.get(FullscreenSigninProperties.START_ANIMATION)) {
                mModel.set(
                        FullscreenSigninProperties.PROFILE_PICTURE,
                        mSigninAnimationProfileDataCache
                                .getById(mSelectedAccount.getId())
                                .getImage());
            }
        }
    }

    /** Applies the account list updates ignored while signing in, see {@link #updateAccounts}. */
    private void refreshAccountsIfLoaded() {
        if (mContinueButtonProfileDataCache != null && areAccountsLoaded()) {
            updateAccounts(getAccounts());
        }
    }

    private void updateAccounts(List<AccountInfo> accounts) {
        if (isContinueOrDismissClicked()) {
            // Keep the account being signed in, even if it is hidden meanwhile, e.g. because it was
            // signed in to another profile.
            return;
        }
        @Nullable AccountInfo pendingSelectedAccount =
                mPendingSelectedAccountEmail == null
                        ? null
                        : AccountUtils.findAccountByEmail(accounts, mPendingSelectedAccountEmail);
        if (pendingSelectedAccount == null
                && mPendingSelectedAccountEmail != null
                && isAccountHiddenFromAccountList(mPendingSelectedAccountEmail)) {
            // The account won't appear in the list. Fall back to the default account.
            mPendingSelectedAccountEmail = null;
        }
        if (pendingSelectedAccount != null) {
            if (mAddedAccount != null
                    && TextUtils.equals(mAddedAccount.getEmail(), mPendingSelectedAccountEmail)) {
                mAddedAccount = pendingSelectedAccount;
            }
            mPendingSelectedAccountEmail = null;
            selectAccount(pendingSelectedAccount);
        } else if (accounts.isEmpty()) {
            mDefaultAccount = null;
            mSelectedAccount = null;
            mModel.set(FullscreenSigninProperties.BOTTOM_GROUP_ACCOUNT_DATA, null);
            mModel.set(FullscreenSigninProperties.ENABLE_ACCOUNT_SELECTION, false);
            if (mDialogCoordinator != null) {
                mDialogCoordinator.dismissDialog();
            }
        } else {
            // Do not update the subtitle once set during initialization to avoid visual flicker.
            AccountPreviewPreference preference = getValidAccountPreference(accounts);
            mDefaultAccount =
                    preference != null
                            ? assertNonNull(
                                    AccountUtils.findAccountByGaiaId(
                                            accounts, preference.getGaiaId()))
                            : accounts.get(0);
            mSelectedAccount =
                    mSelectedAccount == null
                            ? null
                            : AccountUtils.findAccountByAccountId(
                                    accounts, mSelectedAccount.getId());
            if (mSelectedAccount == null) {
                setSelectedAccount(mDefaultAccount);
            }
        }

        // TODO(crbug.com/485515355): Update the IdentityManager documentation to state that, on
        // Android, accounts are in the same order as in AccountManagerFacade.
        AccountUtils.checkIsSubjectToParentalControls(
                mAccountManagerFacade, accounts, this::onChildAccountStatusReady);
    }

    private void onChildAccountStatusReady(boolean isChild, @Nullable CoreAccountInfo childInfo) {
        if (mContinueButtonProfileDataCache == null) return;
        // Both caches are initialized together so they're either both null or none of them are.
        assert mSigninAnimationProfileDataCache != null;

        mIsChild = isChild;
        mModel.set(FullscreenSigninProperties.SHOW_ACCOUNT_SUPERVISION_NOTICE, mIsChild);
        if (mIsChild) {
            // Subtitle is hidden for child accounts.
            mModel.set(FullscreenSigninProperties.SUBTITLE_STRING, null);
        }
        mModel.set(
                FullscreenSigninProperties.ENABLE_ACCOUNT_SELECTION,
                !mIsChild && mSelectedAccount != null);
        updateShouldHideDismissButton();
        // Selected account data will be updated by the ProfileDataCache observers.

        if (isChild && childInfo != null) {
            mContinueButtonProfileDataCache.setBadge(
                    childInfo.getId(),
                    BadgeConfig.create(R.drawable.ic_account_child_20dp)
                            .withDefaultSizeChildAccountConfig()
                            .build(mContext));
            // The recommendation for a 32dp icon is to use the 40dp icon and scale it down.
            mSigninAnimationProfileDataCache.setBadge(
                    childInfo.getId(),
                    BadgeConfig.create(R.drawable.ic_account_child_40dp)
                            .withLargeChildAccountConfig()
                            .build(mContext));
        } else {
            // The child account status is re-checked on every account list update, so an account
            // may stop being supervised while this screen is shown. The listener doesn't provide
            // the account in that case, so remove the child badge from all accounts. This is a
            // no-op for accounts without a badge, i.e. in the common case.
            for (AccountInfo account : getAccountsIfLoadedOrEmpty()) {
                mContinueButtonProfileDataCache.setBadge(account.getId(), null);
                mSigninAnimationProfileDataCache.setBadge(account.getId(), null);
            }
        }
    }

    /**
     * Builds footer string dynamically. Returns null if no footer text should be displayed. First
     * line has a TOS link. Second line appears only if MetricsReporting is not disabled by policy.
     */
    private @Nullable SpannableString getFooterString(boolean isMetricsReportingDisabled) {
        if (!mDelegate.shouldDisplayFooterText()) {
            return null;
        }
        String footerString = mContext.getString(R.string.signin_fre_footer_tos);

        ArrayList<SpanApplier.SpanInfo> spans = new ArrayList<>();
        // Terms of Service SpanInfo.
        final ChromeClickableSpan clickableTermsOfServiceSpan =
                new ChromeClickableSpan(
                        mContext,
                        view ->
                                mDelegate.showInfoPage(
                                        ColorUtils.inNightMode(mContext)
                                                ? R.string.google_terms_of_service_dark_mode_url
                                                : R.string.google_terms_of_service_url));
        spans.add(
                new SpanApplier.SpanInfo("<TOS_LINK>", "</TOS_LINK>", clickableTermsOfServiceSpan));

        // Metrics and Crash Reporting SpanInfo.
        if (!isMetricsReportingDisabled) {
            footerString += " " + mContext.getString(R.string.signin_fre_footer_metrics_reporting);
            final ChromeClickableSpan clickableUMADialogSpan =
                    new ChromeClickableSpan(
                            mContext,
                            view -> openUmaDialog(),
                            mContext.getString(
                                    R.string.signin_fre_footer_metrics_reporting_settings));
            spans.add(
                    new SpanApplier.SpanInfo("<UMA_LINK>", "</UMA_LINK>", clickableUMADialogSpan));
        }

        // Apply spans to footer string.
        return SpanApplier.applySpans(footerString, spans.toArray(new SpanApplier.SpanInfo[0]));
    }

    /**
     * Returns the email of the account requested by the config, or null if there is none or if it
     * is on the device but hidden from the account list, e.g. signed in to another profile.
     */
    private @Nullable String getPreselectedAccountEmail() {
        String email = mConfig.selectedAccountEmail;
        return email == null || isAccountHiddenFromAccountList(email) ? null : email;
    }

    private boolean isAccountHiddenFromAccountList(String email) {
        if (mContinueButtonProfileDataCache == null || !shouldUseIdentityManagerForAccounts()) {
            return false;
        }
        var accountsPromise = mContinueButtonProfileDataCache.getAccounts();
        if (!accountsPromise.isFulfilled()) return false;
        @Nullable AccountInfo account =
                getIdentityManager().findExtendedAccountInfoByEmailAddress(email);
        if (account == null) return false;
        for (DisplayableProfileData profileData : accountsPromise.getResult()) {
            if (profileData.getAccountId().equals(account.getId())) return false;
        }
        return true;
    }

    private boolean shouldUseIdentityManagerForAccounts() {
        assert mContinueButtonProfileDataCache != null;
        return SigninFeatureMap.isEnabled(SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS);
    }

    /**
     * Returns whether the account list has finished loading from the account source. Must only be
     * called after {@link #initializeProfileDataCache}, which creates the {@link ProfileDataCache}.
     */
    private boolean areAccountsLoaded() {
        if (shouldUseIdentityManagerForAccounts()) {
            return assertNonNull(mContinueButtonProfileDataCache).getAccounts().isFulfilled();
        }
        return mAccountManagerFacade.getAccounts().isFulfilled();
    }

    private List<AccountInfo> getAccountsIfLoadedOrEmpty() {
        if (!areAccountsLoaded()) {
            return Collections.emptyList();
        }
        return getAccounts();
    }

    /** Returns the account list. Must only be called once {@link #areAccountsLoaded} is true. */
    private List<AccountInfo> getAccounts() {
        assert areAccountsLoaded();
        if (shouldUseIdentityManagerForAccounts()) {
            return assertNonNull(mContinueButtonProfileDataCache)
                    .getFilteredAccountInfoIfFulfilledOrEmpty();
        }
        return mAccountManagerFacade.getAccounts().getResult();
    }

    static void disableAnimationsForTesting() {
        boolean oldValue = sAnimationsEnabled;
        sAnimationsEnabled = false;
        ResettersForTesting.register(() -> sAnimationsEnabled = oldValue);
    }

    private boolean isPreferredAccountEnabled() {
        // Checking the feature flag here is safe because canUsePreferredAccount() is only true for
        // flows created after native initialization (FullscreenSigninAndHistorySyncCoordinator)
        return mDelegate.canUsePreferredAccount()
                && SigninFeatureMap.isEnabled(
                        SigninFeatures.ENABLE_ACCOUNT_PREVIEW_PREFERRED_ACCOUNT);
    }

    private @Nullable AccountPreviewPreference getValidAccountPreference(
            List<AccountInfo> accounts) {
        if (isPreferredAccountEnabled() && mAccountPreviewDataService != null) {
            AccountPreviewPreference preference =
                    mAccountPreviewDataService.getPreferredAccountForSignin();
            if (preference != null
                    && AccountUtils.findAccountByGaiaId(accounts, preference.getGaiaId()) != null) {
                return preference;
            }
        }
        return null;
    }
}
