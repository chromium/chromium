// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin.fullscreen_signin;

import static org.chromium.build.NullUtil.assertNonNull;

import android.content.Context;
import android.graphics.drawable.Drawable;
import android.text.SpannableString;

import org.chromium.base.Callback;
import org.chromium.base.supplier.MonotonicObservableSupplier;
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
import org.chromium.chrome.browser.signin.services.SigninMetricsUtils;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.ui.signin.AccountPreviewPreferenceStringUtils;
import org.chromium.chrome.browser.ui.signin.ForcedSigninController;
import org.chromium.chrome.browser.ui.signin.ForcedSigninStatusProvider;
import org.chromium.chrome.browser.ui.signin.R;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninCoordinator.Delegate;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEffect.NotifyForcedSigninScreenShown;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEffect.NotifyInitialLoadCompleted;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEffect.RecordLoadCompleted;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEffect.RecordSigninFunnelEvent;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEffect.ShowTermsOfService;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEffect.ShowUmaDialog;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEffect.SubscribeToLoadInputs;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.AccountsUpdated;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.ChildAccountStatusLoaded;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.MediatorCreated;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.MetricsConsentChanged;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.NativeReady;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.PoliciesLoaded;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.TosLinkClicked;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.UmaLinkClicked;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninStateMachine.Phase;
import org.chromium.components.externalauth.ExternalAuthUtils;
import org.chromium.components.signin.AccountUtils;
import org.chromium.components.signin.SigninFeatureMap;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.identitymanager.IdentityManager.RefreshTokensLoadingState;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.sync.SyncService;
import org.chromium.components.sync.UserSelectableType;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.text.ChromeClickableSpan;
import org.chromium.ui.text.SpanApplier;
import org.chromium.ui.util.ColorUtils;
import org.chromium.ui.util.TokenHolder;

import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.List;
import java.util.Objects;

/**
 * State-machine implementation of {@link FullscreenSigninCoordinator.Mediator}, behind {@link
 * org.chromium.components.signin.SigninFeatures#FULLSCREEN_SIGNIN_MEDIATOR_STATE_MACHINE}.
 *
 * <p>Decisions are made by {@link FullscreenSigninStateMachine}. This class feeds it events, runs
 * the effects it returns and renders its state into the model.
 */
@NullMarked
class FullscreenSigninMediator
        implements FullscreenSigninCoordinator.Mediator,
                FullscreenSigninStateMachine.ExternalState {
    private final Context mContext;
    private final ModalDialogManager mModalDialogManager;
    private final Delegate mDelegate;
    private final MonotonicObservableSupplier<Boolean> mChildAccountStatusSupplier;
    private final Callback<Boolean> mChildAccountStatusObserver =
            this::onChildAccountStatusAvailable;
    private final PrivacyPreferencesManager mPrivacyPreferencesManager;
    private final @SigninAccessPoint int mAccessPoint;
    private final PropertyModel mModel;
    private final FullscreenSigninStateMachine mStateMachine;
    private final ProfileDataCache.Observer mProfileDataCacheObserver =
            new ProfileDataCache.Observer() {
                @Override
                public void onAccountsUpdated(List<DisplayableProfileData> accounts) {
                    if (mProfileDataCache != null
                            && mProfileDataCache.getAccounts().isFulfilled()) {
                        dispatch(new AccountsUpdated());
                    }
                }

                @Override
                public void onProfileDataUpdated(DisplayableProfileData profileData) {
                    // The selected account's name or avatar can arrive after its account.
                    CoreAccountId selectedAccountId = mStateMachine.getSelectedAccountId();
                    if (selectedAccountId != null
                            && selectedAccountId.equals(profileData.getAccountId())) {
                        render();
                    }
                }
            };

    private FullscreenSigninConfig mConfig;
    // Created once native is ready. Provides the account list and the selected account's data.
    private @Nullable ProfileDataCache mProfileDataCache;
    // Cached when acquiring the forced sign-in token so destroy() can release it without
    // re-querying the profile supplier.
    private @Nullable ForcedSigninStatusProvider mForcedSigninStatusProvider;
    private int mForcedSigninToken = TokenHolder.INVALID_TOKEN;
    // Cached because ChromeClickableSpan lacks equals(); rebuilding would rebind the footer on
    // every render and reset its visibility to VISIBLE in FullscreenSigninViewBinder.
    private @Nullable SpannableString mFooter;
    // Events dispatched while another event is being handled, in order.
    private final ArrayDeque<FullscreenSigninEvent> mPendingEvents = new ArrayDeque<>();
    private boolean mIsDispatching;
    private boolean mIsHandling;
    private boolean mDestroyed;

    FullscreenSigninMediator(
            Context context,
            ModalDialogManager modalDialogManager,
            Delegate delegate,
            PrivacyPreferencesManager privacyPreferencesManager,
            FullscreenSigninConfig config,
            @SigninAccessPoint int accessPoint) {
        mContext = context;
        mModalDialogManager = modalDialogManager;
        mDelegate = delegate;
        mChildAccountStatusSupplier = delegate.getChildAccountStatusSupplier();
        mPrivacyPreferencesManager = privacyPreferencesManager;
        mConfig = config;
        mAccessPoint = accessPoint;

        mModel =
                FullscreenSigninProperties.createModel(
                        this::onSelectedAccountClicked,
                        this::onContinueAsClicked,
                        this::onDismissClicked,
                        isSigninSupportedBeforeNative(),
                        mConfig.logoId,
                        mContext.getString(R.string.fre_welcome),
                        mConfig.subtitle,
                        mConfig.dismissText,
                        /* showInitialLoadProgressSpinner= */ true);
        mStateMachine = new FullscreenSigninStateMachine(this);

        // If native is ready, creating the cache first lets a screen whose inputs are all ready
        // finish loading synchronously.
        if (mDelegate.getNativeInitializationPromise().isFulfilled()) {
            initializeProfileDataCache();
        }
        dispatch(new MediatorCreated());

        SigninMetricsUtils.logSigninStarted(mAccessPoint);
    }

    @Override
    public PropertyModel getModel() {
        return mModel;
    }

    @Override
    public void destroy() {
        assert !mDestroyed;
        mChildAccountStatusSupplier.removeObserver(mChildAccountStatusObserver);
        if (mProfileDataCache != null) {
            mProfileDataCache.removeObserver(mProfileDataCacheObserver);
            mProfileDataCache = null;
        }
        if (mForcedSigninStatusProvider != null) {
            mForcedSigninStatusProvider.hideForcedSigninScreen(mForcedSigninToken);
            mForcedSigninStatusProvider = null;
            mForcedSigninToken = TokenHolder.INVALID_TOKEN;
        }
        mDestroyed = true;
    }

    @Override
    public void reset() {
        // TODO(crbug.com/579875669): Clear the sign-in spinners and animation when the user comes
        // back to this screen.
    }

    @Override
    public boolean isContinueOrDismissClicked() {
        // TODO(crbug.com/579875669): Return whether sign-in or dismissal is in progress.
        return false;
    }

    @Override
    public void onAccountAdded(String accountEmail) {
        // TODO(crbug.com/579875669): Select the newly added account.
    }

    // TODO(crbug.com/486190792): Remove once FREStringChanges feature is launched.
    @Override
    public void setConfig(FullscreenSigninConfig config) {
        if (mDestroyed) return;
        // Only title and subtitle may change across setConfig().
        assert config.dismissText.equals(mConfig.dismissText);
        assert config.logoId == mConfig.logoId;
        assert config.shouldDisableSignin == mConfig.shouldDisableSignin;
        assert Objects.equals(config.selectedAccountEmail, mConfig.selectedAccountEmail);
        mConfig = config;
        render();
    }

    @Override
    public void onAddAccountCanceled() {
        // TODO(crbug.com/579875669): Handle the add-account flow being canceled.
    }

    @Override
    public void onDeviceLockCanceled() {
        // TODO(crbug.com/579875669): Let the user continue after device lock is canceled.
    }

    @Override
    public void proceedWithSignIn() {
        // TODO(crbug.com/579875669): Sign in with the selected account.
    }

    @Override
    public void dismiss() {
        // TODO(crbug.com/579875669): Dismiss the screen without signing in.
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
        // TODO(crbug.com/579875669): Return the selected account's sign-in animation badge.
        return null;
    }

    @Override
    public @Nullable BadgeConfig getContinueButtonBadgeConfigForTesting() {
        // TODO(crbug.com/579875669): Return the selected account's continue button badge.
        return null;
    }

    private void onNativeLoaded() {
        // Inputs arrive asynchronously, so this can run after destroy(). See
        // https://crbug.com/40214143.
        if (mDestroyed) return;
        // Record before creating the cache, so the timing isn't inflated.
        mDelegate.recordNativeInitializedHistogram();
        if (mProfileDataCache == null) {
            initializeProfileDataCache();
        }
        dispatch(new NativeReady());
    }

    private void onPolicyLoad() {
        dispatch(new PoliciesLoaded());
    }

    private void onChildAccountStatusAvailable(boolean isChild) {
        mChildAccountStatusSupplier.removeObserver(mChildAccountStatusObserver);
        dispatch(new ChildAccountStatusLoaded());
    }

    /**
     * Handles {@code event}, renders the new state and runs the resulting effects in order. An
     * event dispatched while another is being handled (from {@link #render()} or an effect) is
     * queued and handled after it.
     */
    private void dispatch(FullscreenSigninEvent event) {
        assert !mIsHandling;
        // Inputs arrive asynchronously, so they can arrive after the mediator is destroyed. See
        // https://crbug.com/40214143.
        if (mDestroyed) return;
        mPendingEvents.add(event);
        if (mIsDispatching) return;
        mIsDispatching = true;
        // An effect can destroy the mediator, so stop handling effects and events once it is.
        while (!mDestroyed && !mPendingEvents.isEmpty()) {
            mIsHandling = true;
            List<FullscreenSigninEffect> effects = mStateMachine.handle(mPendingEvents.remove());
            mIsHandling = false;
            // Render before running effects, so the delegate sees the model for the new state (e.g.
            // the FRE swaps its layout when told the initial load completed).
            render();
            for (FullscreenSigninEffect effect : effects) {
                if (mDestroyed) break;
                runEffect(effect);
            }
        }
        mIsDispatching = false;
    }

    private void runEffect(FullscreenSigninEffect effect) {
        switch (effect) {
            case SubscribeToLoadInputs _ -> {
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
            case NotifyForcedSigninScreenShown _ -> {
                assert mForcedSigninStatusProvider == null;
                ForcedSigninStatusProvider provider =
                        ForcedSigninStatusProvider.getForProfile(getOriginalProfile());
                mForcedSigninToken = provider.showForcedSigninScreen();
                mForcedSigninStatusProvider = provider;
            }
            case RecordSigninFunnelEvent e ->
                    SigninMetricsUtils.logSigninFunnelEvent(mAccessPoint, e.funnelEvent);
            case NotifyInitialLoadCompleted _ -> mDelegate.onInitialLoadCompleted();
            case RecordLoadCompleted e ->
                    mDelegate.recordLoadCompletedHistograms(e.slowestLoadPoint);
            case ShowTermsOfService _ ->
                    mDelegate.showInfoPage(
                            ColorUtils.inNightMode(mContext)
                                    ? R.string.google_terms_of_service_dark_mode_url
                                    : R.string.google_terms_of_service_url);
            // TODO(crbug.com/579875669): Dismiss any open UMA dialog before showing a new one to
            // avoid queuing duplicates on a rapid double-tap.
            case ShowUmaDialog e ->
                    new UMADialogCoordinator(
                            mContext,
                            mModalDialogManager,
                            allow -> dispatch(new MetricsConsentChanged(allow)),
                            e.allowMetricsAndCrashUploading);
        }
    }

    private void initializeProfileDataCache() {
        assert mProfileDataCache == null;
        // TODO(crbug.com/571803558): Remove once MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS is
        // enabled by default. The cache must read accounts from IdentityManager too.
        assert SigninFeatureMap.isEnabled(SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS);
        ProfileDataCache profileDataCache =
                ProfileDataCache.createWithDefaultImageSize(mContext, getIdentityManager());
        mProfileDataCache = profileDataCache;
        // addObserver() doesn't notify synchronously for accounts already loaded.
        profileDataCache.addObserver(mProfileDataCacheObserver);
    }

    private void render() {
        assert !mDestroyed;
        assert !mIsHandling;
        // Loading-phase properties are initialized in the model and don't change until load ends.
        if (mStateMachine.getPhase() == Phase.LOADING) return;
        mModel.set(
                FullscreenSigninProperties.IS_SIGNIN_SUPPORTED, mStateMachine.isSigninSupported());
        mModel.set(
                FullscreenSigninProperties.SHOW_ENTERPRISE_MANAGEMENT_NOTICE,
                mStateMachine.shouldShowEnterpriseManagementNotice());
        mModel.set(
                FullscreenSigninProperties.ENABLE_ACCOUNT_SELECTION,
                mStateMachine.isAccountSelectionEnabled());
        mModel.set(
                FullscreenSigninProperties.SHOULD_HIDE_DISMISS_BUTTON,
                mStateMachine.shouldHideDismissButton());
        CoreAccountId selectedAccountId = mStateMachine.getSelectedAccountId();
        mModel.set(
                FullscreenSigninProperties.BOTTOM_GROUP_ACCOUNT_DATA,
                selectedAccountId == null
                        ? null
                        : assertNonNull(mProfileDataCache).getById(selectedAccountId));
        mModel.set(FullscreenSigninProperties.TITLE_STRING, getTitle());
        mModel.set(FullscreenSigninProperties.SUBTITLE_STRING, getSubtitle());
        mModel.set(FullscreenSigninProperties.FOOTER_STRING, getFooter());
        // Always set last so TransitionManager animates into the populated screen.
        mModel.set(FullscreenSigninProperties.SHOW_INITIAL_LOAD_PROGRESS_SPINNER, false);
    }

    private String getTitle() {
        if (mStateMachine.isSigninForcedByPolicy()) {
            return mContext.getString(R.string.signin_fre_title_signin_forced_by_policy);
        }
        if (!mStateMachine.isSigninSupported()) {
            return mContext.getString(R.string.fre_welcome);
        }
        return mConfig.title;
    }

    private @Nullable String getSubtitle() {
        if (!mStateMachine.isSigninSupported()) {
            return null;
        }
        if (mStateMachine.isSigninForcedByPolicy()) {
            return mContext.getString(R.string.signin_fre_subtitle_signin_forced_by_policy);
        }
        if (mStateMachine.shouldShowEnterpriseManagementNotice()) {
            return null;
        }
        if (mStateMachine.isSyncDataManaged()) {
            return mContext.getString(R.string.signin_fre_subtitle_without_sync);
        }
        // TODO(crbug.com/553530451): Migrate access point specific subtitle customization to a per
        // access point string delegate instead of checking individual access points here.
        AccountPreviewPreference shownAccountPreference = mStateMachine.getShownAccountPreference();
        if (mAccessPoint == SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO
                && shownAccountPreference != null) {
            String customizedSubtitle =
                    AccountPreviewPreferenceStringUtils.getSubtitleForDefaultFlow(
                            mContext, shownAccountPreference);
            if (customizedSubtitle != null) {
                return customizedSubtitle;
            }
        }
        return mConfig.subtitle;
    }

    private @Nullable SpannableString getFooter() {
        if (!mDelegate.shouldDisplayFooterText()) {
            return null;
        }
        if (mFooter != null) {
            return mFooter;
        }
        String footerString = mContext.getString(R.string.signin_fre_footer_tos);
        List<SpanApplier.SpanInfo> spans = new ArrayList<>();
        spans.add(
                new SpanApplier.SpanInfo(
                        "<TOS_LINK>",
                        "</TOS_LINK>",
                        new ChromeClickableSpan(mContext, view -> dispatch(new TosLinkClicked()))));
        if (mStateMachine.isMetricsReportingPermittedByPolicy()) {
            footerString += " " + mContext.getString(R.string.signin_fre_footer_metrics_reporting);
            ChromeClickableSpan umaSpan =
                    new ChromeClickableSpan(
                            mContext,
                            view -> dispatch(new UmaLinkClicked()),
                            mContext.getString(
                                    R.string.signin_fre_footer_metrics_reporting_settings));
            spans.add(new SpanApplier.SpanInfo("<UMA_LINK>", "</UMA_LINK>", umaSpan));
        }
        mFooter = SpanApplier.applySpans(footerString, spans.toArray(new SpanApplier.SpanInfo[0]));
        return mFooter;
    }

    private boolean isSigninSupportedBeforeNative() {
        return ExternalAuthUtils.getInstance().canUseGooglePlayServices()
                && !mConfig.shouldDisableSignin;
    }

    private Profile getOriginalProfile() {
        return assertNonNull(mDelegate.getProfileSupplier().get()).getOriginalProfile();
    }

    private IdentityManager getIdentityManager() {
        return assertNonNull(
                IdentityServicesProvider.get().getIdentityManager(getOriginalProfile()));
    }

    private boolean hasPolicies() {
        return assertNonNull(mDelegate.getPolicyLoadListener().get());
    }

    // FullscreenSigninStateMachine.ExternalState implementation.

    /**
     * Returns the filtered accounts from {@link ProfileDataCache}, or null until native is
     * initialized and the accounts have finished loading.
     *
     * <p>Assumes MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS is enabled, which must be the default
     * before this mediator launches.
     */
    @Override
    public @Nullable List<AccountInfo> getAccountsIfLoaded() {
        if (mProfileDataCache == null || !mProfileDataCache.getAccounts().isFulfilled()) {
            return null;
        }
        return mProfileDataCache.getFilteredAccountInfoIfFulfilledOrEmpty();
    }

    @Override
    public boolean arePoliciesLoaded() {
        return mDelegate.getPolicyLoadListener().get() != null;
    }

    @Override
    public boolean isChildAccountStatusLoaded() {
        return mChildAccountStatusSupplier.get() != null;
    }

    @Override
    public @Nullable String getConfiguredAccountEmail() {
        return mConfig.selectedAccountEmail;
    }

    @Override
    public boolean isAccountHiddenFromAccountList(String email) {
        assert mProfileDataCache != null && mProfileDataCache.getAccounts().isFulfilled();
        IdentityManager identityManager = getIdentityManager();
        if (identityManager.getRefreshTokensLoadingState() != RefreshTokensLoadingState.SUCCEEDED) {
            return false;
        }
        // An account is hidden if IdentityManager has it on the device, but ProfileDataCache
        // excludes it from this profile (e.g. signed in to another profile).
        AccountInfo account =
                AccountUtils.findAccountByEmail(
                        identityManager.getExtendedAccountInfoForAccountsWithRefreshToken(), email);
        if (account == null) return false;
        for (DisplayableProfileData profileData : mProfileDataCache.getAccounts().getResult()) {
            if (profileData.getAccountId().equals(account.getId())) return false;
        }
        return true;
    }

    @Override
    public @Nullable AccountPreviewPreference getPreferredAccount() {
        assert mDelegate.getNativeInitializationPromise().isFulfilled();
        if (!mDelegate.canUsePreferredAccount()
                || !SigninFeatureMap.isEnabled(
                        SigninFeatures.ENABLE_ACCOUNT_PREVIEW_PREFERRED_ACCOUNT)) {
            return null;
        }
        AccountPreviewDataService service =
                IdentityServicesProvider.get().getAccountPreviewDataService(getOriginalProfile());
        return service != null ? service.getPreferredAccountForSignin() : null;
    }

    @Override
    public boolean isSigninSupported() {
        assert mDelegate.getNativeInitializationPromise().isFulfilled();
        assert arePoliciesLoaded();
        return isSigninSupportedBeforeNative()
                && UserPrefs.get(getOriginalProfile()).getBoolean(Pref.SIGNIN_ALLOWED);
    }

    @Override
    public boolean isSigninForcedByPolicy() {
        assert mDelegate.getNativeInitializationPromise().isFulfilled();
        return hasPolicies() && ForcedSigninController.isForcedSigninPolicyEnabled();
    }

    @Override
    public boolean shouldShowEnterpriseManagementNotice() {
        assert mDelegate.getNativeInitializationPromise().isFulfilled();
        return hasPolicies() && mDelegate.shouldDisplayManagementNoticeOnManagedDevices();
    }

    @Override
    public boolean isSyncDataManaged() {
        assert mDelegate.getNativeInitializationPromise().isFulfilled();
        assert arePoliciesLoaded();
        SyncService syncService = SyncServiceFactory.getForProfile(getOriginalProfile());
        if (syncService == null) {
            return false;
        }
        for (int typeId = UserSelectableType.FIRST_TYPE;
                typeId <= UserSelectableType.LAST_TYPE;
                typeId++) {
            if (syncService.isTypeManagedByPolicy(typeId)) {
                return true;
            }
        }
        return false;
    }

    @Override
    public boolean isMetricsReportingPermittedByPolicy() {
        assert mDelegate.getNativeInitializationPromise().isFulfilled();
        return !hasPolicies()
                || mPrivacyPreferencesManager.isUsageAndCrashReportingPermittedByPolicy();
    }

    private void onSelectedAccountClicked() {
        // TODO(crbug.com/579875669): Open the account picker.
    }

    private void onContinueAsClicked() {
        // TODO(crbug.com/579875669): Start signing in with the selected account.
    }

    private void onDismissClicked() {
        // TODO(crbug.com/579875669): Start dismissing the screen.
    }
}
