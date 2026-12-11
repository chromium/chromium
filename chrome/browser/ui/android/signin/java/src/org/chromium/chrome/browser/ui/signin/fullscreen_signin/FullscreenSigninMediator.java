// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin.fullscreen_signin;

import static org.chromium.build.NullUtil.assertNonNull;

import android.content.Context;
import android.graphics.drawable.Drawable;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.privacy.settings.PrivacyPreferencesManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.signin.services.BadgeConfig;
import org.chromium.chrome.browser.signin.services.DisplayableProfileData;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.ProfileDataCache;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtils;
import org.chromium.chrome.browser.ui.signin.R;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninCoordinator.Delegate;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEffect.NotifyInitialLoadCompleted;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEffect.RecordLoadCompleted;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEffect.RecordSigninFunnelEvent;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEffect.SubscribeToLoadInputs;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.AccountsUpdated;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.ChildAccountStatusLoaded;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.MediatorCreated;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.NativeReady;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninEvent.PoliciesLoaded;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninStateMachine.Phase;
import org.chromium.components.externalauth.ExternalAuthUtils;
import org.chromium.components.signin.SigninFeatureMap;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.List;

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
    private final Delegate mDelegate;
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
        mDelegate = delegate;
        mConfig = config;
        mAccessPoint = accessPoint;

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
        if (mProfileDataCache != null) {
            mProfileDataCache.removeObserver(mProfileDataCacheObserver);
            mProfileDataCache = null;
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
        mConfig = config;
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

    private void onChildAccountStatusAvailable() {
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
                mDelegate
                        .getChildAccountStatusSupplier()
                        .onAvailable(ignored -> onChildAccountStatusAvailable());
            }
            case RecordSigninFunnelEvent e ->
                    SigninMetricsUtils.logSigninFunnelEvent(mAccessPoint, e.funnelEvent);
            case NotifyInitialLoadCompleted _ -> mDelegate.onInitialLoadCompleted();
            case RecordLoadCompleted e ->
                    mDelegate.recordLoadCompletedHistograms(e.slowestLoadPoint);
        }
    }

    private void initializeProfileDataCache() {
        assert mProfileDataCache == null;
        // TODO(crbug.com/571803558): Remove once MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS is
        // enabled by default. The cache must read accounts from IdentityManager too.
        assert SigninFeatureMap.isEnabled(SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS);
        IdentityManager identityManager =
                assertNonNull(
                        IdentityServicesProvider.get().getIdentityManager(getOriginalProfile()));
        ProfileDataCache profileDataCache =
                ProfileDataCache.createWithDefaultImageSize(mContext, identityManager);
        mProfileDataCache = profileDataCache;
        // addObserver() doesn't notify synchronously for accounts already loaded.
        profileDataCache.addObserver(mProfileDataCacheObserver);
    }

    private void render() {
        // An account is only selected once loading has finished. Set before hiding the spinner so
        // the binder sees the selected account when transitioning to the loaded screen.
        CoreAccountId selectedAccountId = mStateMachine.getSelectedAccountId();
        mModel.set(
                FullscreenSigninProperties.BOTTOM_GROUP_ACCOUNT_DATA,
                selectedAccountId == null
                        ? null
                        : assertNonNull(mProfileDataCache).getById(selectedAccountId));
        // Shown until loading has finished.
        mModel.set(
                FullscreenSigninProperties.SHOW_INITIAL_LOAD_PROGRESS_SPINNER,
                mStateMachine.getPhase() != Phase.READY);
    }

    private Profile getOriginalProfile() {
        return assertNonNull(mDelegate.getProfileSupplier().get()).getOriginalProfile();
    }

    // FullscreenSigninStateMachine.ExternalState implementation.

    /**
     * Returns the filtered account IDs from {@link ProfileDataCache}, or null until native is
     * initialized and the accounts have finished loading.
     *
     * <p>Assumes MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS is enabled, which must be the default
     * before this mediator launches.
     */
    @Override
    public @Nullable List<CoreAccountId> getAccountIdsIfLoaded() {
        if (mProfileDataCache == null || !mProfileDataCache.getAccounts().isFulfilled()) {
            return null;
        }
        List<CoreAccountId> accountIds = new ArrayList<>();
        for (AccountInfo account : mProfileDataCache.getFilteredAccountInfoIfFulfilledOrEmpty()) {
            accountIds.add(account.getId());
        }
        return accountIds;
    }

    @Override
    public boolean arePoliciesLoaded() {
        return mDelegate.getPolicyLoadListener().get() != null;
    }

    @Override
    public boolean isChildAccountStatusLoaded() {
        return mDelegate.getChildAccountStatusSupplier().get() != null;
    }

    @Override
    public boolean isSigninSupported() {
        assert mDelegate.getNativeInitializationPromise().isFulfilled();
        assert arePoliciesLoaded();
        return ExternalAuthUtils.getInstance().canUseGooglePlayServices()
                && UserPrefs.get(getOriginalProfile()).getBoolean(Pref.SIGNIN_ALLOWED)
                && !mConfig.shouldDisableSignin;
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
