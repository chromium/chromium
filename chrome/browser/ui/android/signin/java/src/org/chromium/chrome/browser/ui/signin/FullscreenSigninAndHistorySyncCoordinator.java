// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.os.SystemClock;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import org.chromium.base.Promise;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.build.annotations.EnsuresNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.privacy.settings.PrivacyPreferencesManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtils;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninCoordinator;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninLoadPoint;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninView;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncConfig;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncHelper;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncView;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler.BackPressResult;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.metrics.AccountConsistencyPromoAction;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.metrics.SigninFunnelEvent;
import org.chromium.components.signin.metrics.SignoutReason;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;

/** Parent coordinator for the re-FRE promo */
@NullMarked
public final class FullscreenSigninAndHistorySyncCoordinator extends SigninAndHistorySyncCoordinator
        implements HistorySyncCoordinator.HistorySyncDelegate,
                FullscreenSigninCoordinator.Delegate {
    public interface Delegate {
        /** Notifies when the user clicked the "add account" button with a specified email. */
        void addAccount(@Nullable String accountEmail);

        /**
         * The supplier that supplies whether reading policy value is necessary. See {@link
         * PolicyLoadListener} for details.
         */
        OneshotSupplier<Boolean> getPolicyLoadListener();

        /** Returns the supplier that supplies child account status. */
        MonotonicObservableSupplier<Boolean> getChildAccountStatusSupplier();

        /**
         * Returns the promise that provides information about native initialization. Callers can
         * use {@link Promise#isFulfilled()} to check whether the native has already been
         * initialized.
         */
        Promise<@Nullable Void> getNativeInitializationPromise();

        void onFlowComplete(SigninAndHistorySyncCoordinator.Result result);
    }

    private final WindowAndroid mWindowAndroid;
    private final Activity mActivity;
    private final ModalDialogManager mModalDialogManager;
    private final OneshotSupplier<ProfileProvider> mProfileSupplier;
    private final PrivacyPreferencesManager mPrivacyPreferencesManager;
    private final FullscreenSigninAndHistorySyncConfig mConfig;
    private final @SigninAccessPoint int mSigninAccessPoint;
    private final SigninManager mSigninManager;
    private final Delegate mDelegate;
    private final boolean mDidShowSignin;
    private final long mActivityStartTime;
    private final DeviceLockActivityLauncher mDeviceLockActivityLauncher;
    private final FrameLayout mViewHolder;
    private FullscreenSigninView mFullscreenSigninView;
    private View mHistorySyncView;
    private @Nullable FullscreenSigninCoordinator mSigninCoordinator;
    private @Nullable HistorySyncCoordinator mHistorySyncCoordinator;

    public FullscreenSigninAndHistorySyncCoordinator(
            WindowAndroid windowAndroid,
            Activity activity,
            ModalDialogManager modalDialogManager,
            OneshotSupplier<ProfileProvider> profileSupplier,
            PrivacyPreferencesManager privacyPreferencesManager,
            FullscreenSigninAndHistorySyncConfig config,
            @SigninAccessPoint int signinAccessPoint,
            Delegate delegate,
            long activityStartTime,
            DeviceLockActivityLauncher deviceLockActivityLauncher) {
        mWindowAndroid = windowAndroid;
        mActivity = activity;
        mViewHolder = new FrameLayout(activity);
        mViewHolder.setBackgroundColor(SemanticColorUtils.getDefaultBgColor(mActivity));
        mModalDialogManager = modalDialogManager;
        mProfileSupplier = profileSupplier;
        mPrivacyPreferencesManager = privacyPreferencesManager;
        mConfig = config;
        mSigninAccessPoint = signinAccessPoint;
        mDelegate = delegate;
        mActivityStartTime = activityStartTime;
        mDeviceLockActivityLauncher = deviceLockActivityLauncher;
        inflateViewBundle();
        Profile profile = assumeNonNull(mProfileSupplier.get()).getOriginalProfile();
        final SigninManager signinManager =
                IdentityServicesProvider.get().getSigninManager(profile);
        mSigninManager = assertNonNull(signinManager);
        if (isSignedIn()) {
            advanceToNextPage();
            mDidShowSignin = false;
        } else {
            showSigninScreen();
            // TODO(crbug.com/347657449): Record other AccountConsistencyPromoActions.
            SigninMetricsUtils.logAccountConsistencyPromoAction(
                    AccountConsistencyPromoAction.SHOWN, mSigninAccessPoint);
            mDidShowSignin = true;
        }
    }

    public View getView() {
        return mViewHolder;
    }

    /** Implements {@link SigninAndHistorySyncCoordinator}. */
    @Override
    public void destroy() {
        mViewHolder.removeAllViews();
        if (mSigninCoordinator != null) {
            mSigninCoordinator.destroy();
            mSigninCoordinator = null;
        }

        if (mHistorySyncCoordinator != null) {
            mHistorySyncCoordinator.destroy();
            mHistorySyncCoordinator = null;
        }

        if (mConfig.shouldCallTrackerDismissed) {
            Profile profile = assumeNonNull(mProfileSupplier.get()).getOriginalProfile();
            TrackerFactory.getTrackerForProfile(profile)
                    .dismissed(FeatureConstants.FULLSCREEN_SIGNIN_PROMO_FEATURE);
        }
    }

    /** Implements {@link SigninAndHistorySyncCoordinator}. */
    @Override
    public void onAddAccountCanceled() {
        assertNonNull(mSigninCoordinator);
        mSigninCoordinator.onAddAccountCanceled();
    }

    /** Implements {@link SigninAndHistorySyncCoordinator}. */
    @Override
    public void onAccountAdded(String accountName) {
        assertNonNull(mSigninCoordinator);
        mSigninCoordinator.onAccountAdded(accountName);
    }

    /**
     * Implements {@link SigninAndHistorySyncCoordinator}. Re-inflates the child views with the
     * correct layout after a configuration change and binds the active screen's view to its
     * coordinator. Does nothing when no screen is shown.
     */
    @Override
    public void onConfigurationChange() {
        if (mSigninCoordinator != null) {
            assert mHistorySyncCoordinator == null;
            inflateViewBundle();
            bindSigninView(mSigninCoordinator, mFullscreenSigninView);
        } else if (mHistorySyncCoordinator != null) {
            inflateViewBundle();
            bindHistorySyncView(mHistorySyncCoordinator, mHistorySyncView);
        }
    }

    /** Implements {@link SigninAndHistorySyncCoordinator}. */
    @Override
    public @BackPressResult int handleBackPress() {
        if (mSigninCoordinator != null) {
            assert mHistorySyncCoordinator == null;
            if (ForcedSigninController.isForcedSigninPolicyEnabled()) {
                return BackPressResult.SUCCESS;
            }
            if (isSignedIn()) {
                mSigninManager.signOut(SignoutReason.ABORT_SIGNIN);
            }
            mDelegate.onFlowComplete(SigninAndHistorySyncCoordinator.Result.aborted());
        } else if (mHistorySyncCoordinator != null) {
            if (!mDidShowSignin) {
                mDelegate.onFlowComplete(SigninAndHistorySyncCoordinator.Result.aborted());
                return BackPressResult.SUCCESS;
            }
            showSigninScreen();
            // mFullscreenSigninView is reused across transitions and retains the sign-in
            // spinner/animation state that FullscreenSigninProperties.createModel() leaves unset,
            // so the newly created coordinator still needs to reset it.
            mSigninCoordinator.reset();
        }
        return BackPressResult.SUCCESS;
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate} */
    @Override
    public void addAccount(@Nullable String accountEmail) {
        mDelegate.addAccount(accountEmail);
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate} */
    @Override
    public void advanceToNextPage() {
        if (!isSignedIn() || mHistorySyncCoordinator != null) {
            mDelegate.onFlowComplete(SigninAndHistorySyncCoordinator.Result.aborted());
            return;
        }
        Profile profile = assumeNonNull(mProfileSupplier.get()).getOriginalProfile();
        if (!SigninAndHistorySyncCoordinator.shouldShowHistorySync(
                profile, mConfig.historyOptInMode)) {
            HistorySyncHelper historySyncHelper = HistorySyncHelper.getForProfile(profile);
            historySyncHelper.recordHistorySyncNotShown(mSigninAccessPoint);
            // TODO(crbug.com/376469696): Differentiate the failure & completion case here.
            mDelegate.onFlowComplete(
                    new SigninAndHistorySyncCoordinator.Result(mDidShowSignin, false));
            return;
        }
        showHistorySyncScreen();
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate} */
    @Override
    public void abortFlow() {
        mDelegate.onFlowComplete(SigninAndHistorySyncCoordinator.Result.aborted());
    }

    @Override
    public void displayDeviceLockPage(CoreAccountId selectedAccountId) {
        mDeviceLockActivityLauncher.launchDeviceLockActivity(
                mActivity,
                selectedAccountId,
                /* requireDeviceLockReauthentication= */ true,
                mWindowAndroid,
                (resultCode, data) -> {
                    if (mSigninCoordinator == null) return;
                    if (resultCode == Activity.RESULT_OK) {
                        mSigninCoordinator.continueSignIn();
                    } else {
                        mSigninCoordinator.onDeviceLockCanceled();
                    }
                },
                DeviceLockActivityLauncher.Source.FULLSCREEN_SIGNIN);
    }

    @Override
    public void recordUserSignInHistograms(@AccountConsistencyPromoAction int promoAction) {
        SigninMetricsUtils.logAccountConsistencyPromoAction(promoAction, mSigninAccessPoint);
    }

    @Override
    public void recordSigninDismissedHistograms() {
        SigninMetricsUtils.logAccountConsistencyPromoAction(
                AccountConsistencyPromoAction.DISMISSED_BUTTON, mSigninAccessPoint);
    }

    @Override
    public void recordLoadCompletedHistograms(@FullscreenSigninLoadPoint int slowestLoadPoint) {
        RecordHistogram.recordTimesHistogram(
                "Signin.Timestamps.Android.Fullscreen.LoadCompleted",
                SystemClock.elapsedRealtime() - mActivityStartTime);
        RecordHistogram.recordEnumeratedHistogram(
                "Signin.Android.Fullscreen.SlowestLoadPoint",
                slowestLoadPoint,
                FullscreenSigninLoadPoint.MAX);
    }

    @Override
    public void recordNativeInitializedHistogram() {
        RecordHistogram.recordTimesHistogram(
                "Signin.Timestamps.Android.Fullscreen.NativeInitialized",
                SystemClock.elapsedRealtime() - mActivityStartTime);
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate} */
    @Override
    public void logPromoShownFunnelEventOnBackPress(
            @SigninAccessPoint int accessPoint, @SigninFunnelEvent int event) {
        // No-op: showSigninScreen() creates a new sign-in coordinator on back press, and the new
        // coordinator already logs the promo shown event once its initial load completes.
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate} */
    @Override
    public OneshotSupplier<ProfileProvider> getProfileSupplier() {
        return mProfileSupplier;
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate}. */
    @Override
    public boolean shouldDisplayManagementNoticeOnManagedDevices() {
        // Management notice shouldn't be shown in the Upgrade promo flow, even on managed devices,
        // unless the policy is forcing sign-in.
        return ForcedSigninController.isForcedSigninPolicyEnabled();
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate} */
    @Override
    public boolean shouldDisplayFooterText() {
        return false;
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate} */
    @Override
    public boolean canUsePreferredAccount() {
        return true;
    }

    // TODO(b/553341908): Implement FullscreenSigninCoordinator.Delegate#displayManagementNotice to
    // show the enterprise signals disclaimer.

    @Override
    public OneshotSupplier<Boolean> getPolicyLoadListener() {
        return mDelegate.getPolicyLoadListener();
    }

    @Override
    public MonotonicObservableSupplier<Boolean> getChildAccountStatusSupplier() {
        return mDelegate.getChildAccountStatusSupplier();
    }

    @Override
    public Promise<@Nullable Void> getNativeInitializationPromise() {
        return mDelegate.getNativeInitializationPromise();
    }

    /** Implements {@link HistorySyncCoordinator.HistorySyncDelegate} */
    @Override
    public void dismissHistorySync(boolean didSignOut, boolean isHistorySyncAccepted) {
        mViewHolder.removeAllViews();
        if (mHistorySyncCoordinator != null) {
            mHistorySyncCoordinator.destroy();
            mHistorySyncCoordinator = null;
        }
        SigninAndHistorySyncCoordinator.Result flowResult =
                new SigninAndHistorySyncCoordinator.Result(
                        mDidShowSignin && !didSignOut, isHistorySyncAccepted);
        mDelegate.onFlowComplete(flowResult);
    }

    @EnsuresNonNull({"mFullscreenSigninView", "mHistorySyncView"})
    private void inflateViewBundle() {
        boolean useLandscapeLayout = SigninUtils.shouldShowDualPanesHorizontalLayout(mActivity);
        ViewGroup viewBundle =
                (ViewGroup)
                        LayoutInflater.from(mActivity)
                                .inflate(
                                        useLandscapeLayout
                                                ? R.layout
                                                        .fullscreen_signin_and_history_sync_landscape_view
                                                : R.layout
                                                        .fullscreen_signin_and_history_sync_portrait_view,
                                        null);
        mFullscreenSigninView = viewBundle.findViewById(R.id.fullscreen_signin);
        mHistorySyncView = viewBundle.findViewById(R.id.history_sync);
        mViewHolder.setId(viewBundle.getId());
        // Remove all child views from the bundle so that they can be added to mViewHolder later.
        viewBundle.removeAllViews();
    }

    private boolean isSignedIn() {
        Profile profile = assumeNonNull(mProfileSupplier.get()).getOriginalProfile();
        IdentityManager identityManager =
                IdentityServicesProvider.get().getIdentityManager(profile);
        AccountInfo primaryAccount = assumeNonNull(identityManager).getPrimaryAccountInfo();
        if (primaryAccount == null) return false;

        // If switching account, being 'signed in' refers specifically to the target account.
        if (mConfig.signinConfig.signinFlow == SigninFlow.SWITCH_ACCOUNT) {
            AccountInfo targetAccount =
                    identityManager.findExtendedAccountInfoByEmailAddress(
                            assumeNonNull(mConfig.signinConfig.selectedAccountEmail));
            return targetAccount != null && targetAccount.getId().equals(primaryAccount.getId());
        }
        return true;
    }

    /**
     * Switches to the sign-in screen. Creates the sign-in coordinator, which must not exist yet,
     * and destroys the history sync coordinator if one exists.
     */
    @EnsuresNonNull("mSigninCoordinator")
    private void showSigninScreen() {
        assert mSigninCoordinator == null : "The sign-in screen is already shown.";
        if (mHistorySyncCoordinator != null) {
            mHistorySyncCoordinator.destroy();
            mHistorySyncCoordinator = null;
        }
        mSigninCoordinator =
                new FullscreenSigninCoordinator(
                        mActivity,
                        mModalDialogManager,
                        this,
                        mPrivacyPreferencesManager,
                        mConfig.signinConfig,
                        mSigninAccessPoint);
        bindSigninView(mSigninCoordinator, mFullscreenSigninView);
    }

    /**
     * Switches to the history sync screen. Creates the history sync coordinator, which must not
     * exist yet, and destroys the sign-in coordinator if one exists.
     */
    private void showHistorySyncScreen() {
        assert mHistorySyncCoordinator == null : "The history sync screen is already shown.";
        if (mSigninCoordinator != null) {
            mSigninCoordinator.destroy();
            mSigninCoordinator = null;
        }
        final boolean shouldSignOutOnDecline =
                mDidShowSignin && mConfig.historyOptInMode == HistorySyncConfig.OptInMode.REQUIRED;
        final Profile profile = assumeNonNull(mProfileSupplier.get()).getOriginalProfile();
        mHistorySyncCoordinator =
                new HistorySyncCoordinator(
                        mActivity,
                        this,
                        profile,
                        mConfig.historySyncConfig,
                        mSigninAccessPoint,
                        /* showEmailInFooter= */ !mDidShowSignin,
                        /* shouldSignOutOnDecline= */ shouldSignOutOnDecline,
                        /* isFre= */ false,
                        /* view= */ null);
        bindHistorySyncView(mHistorySyncCoordinator, mHistorySyncView);
    }

    private void bindSigninView(
            FullscreenSigninCoordinator signinCoordinator, FullscreenSigninView signinView) {
        mViewHolder.removeAllViews();
        mViewHolder.addView(signinView);
        signinCoordinator.setView(signinView);
    }

    private void bindHistorySyncView(
            HistorySyncCoordinator historySyncCoordinator, View historySyncView) {
        mViewHolder.removeAllViews();
        mViewHolder.addView(historySyncView);
        historySyncCoordinator.setView(
                (HistorySyncView) historySyncView,
                SigninUtils.shouldShowDualPanesHorizontalLayout(mActivity));
    }
}
