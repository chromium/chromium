// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.accounts.AccountManager;
import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.drawable.Drawable;
import android.os.Bundle;
import android.transition.Scene;
import android.transition.Transition;
import android.transition.TransitionInflater;
import android.transition.TransitionManager;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.view.accessibility.AccessibilityEvent;
import android.widget.FrameLayout;

import androidx.activity.OnBackPressedCallback;
import androidx.annotation.MainThread;
import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;
import androidx.fragment.app.Fragment;

import org.chromium.base.DeviceInfo;
import org.chromium.base.IntentUtils;
import org.chromium.base.Promise;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.firstrun.FirstRunFragment;
import org.chromium.chrome.browser.firstrun.FirstRunUtils;
import org.chromium.chrome.browser.firstrun.MobileFreProgress;
import org.chromium.chrome.browser.firstrun.SkipTosDialogPolicyListener;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.privacy.settings.PrivacyPreferencesManagerImpl;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.signin.services.BadgeConfig;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtils;
import org.chromium.chrome.browser.ui.device_lock.DeviceLockCoordinator;
import org.chromium.chrome.browser.ui.enterprise_signals_disclaimer.EnterpriseSignalsDisclaimerCoordinator;
import org.chromium.chrome.browser.ui.signin.ConfirmManagedSyncDataDialogCoordinator;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.SigninSurveyController;
import org.chromium.chrome.browser.ui.signin.SigninUtils;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninConfig;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninCoordinator;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninLoadPoint;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninView;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.components.policy.EnterpriseInfo;
import org.chromium.components.signin.AccountManagerFacadeProvider;
import org.chromium.components.signin.metrics.AccountConsistencyPromoAction;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.metrics.SigninFunnelEvent;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManagerHolder;

/** This fragment handles the sign-in without sync consent during the FRE. */
@NullMarked
public class SigninFirstRunFragment extends Fragment
        implements FirstRunFragment,
                FullscreenSigninCoordinator.Delegate,
                DeviceLockCoordinator.Delegate,
                EnterpriseSignalsDisclaimerCoordinator.Delegate {
    private static final int ADD_ACCOUNT_REQUEST_CODE = 1;

    private @Nullable FrameLayout mFragmentView;
    private View mMainView;
    private ModalDialogManager mModalDialogManager;
    private @Nullable SkipTosDialogPolicyListener mSkipTosDialogPolicyListener;
    private FullscreenSigninCoordinator mFullscreenSigninCoordinator;
    private @Nullable DeviceLockCoordinator mDeviceLockCoordinator;
    private @Nullable EnterpriseSignalsDisclaimerCoordinator mManagementNoticeCoordinator;
    private ConfirmManagedSyncDataDialogCoordinator.@Nullable Listener mManagementNoticeListener;
    private @Nullable OnBackPressedCallback mManagementNoticeBackPressCallback;
    private boolean mExitFirstRunCalled;
    private boolean mDelayedExitFirstRunCalledForTesting;
    private boolean mCenteredLayoutInflated;

    public SigninFirstRunFragment() {}

    @Override
    public void onAttach(Context context) {
        super.onAttach(context);
        mModalDialogManager = ((ModalDialogManagerHolder) getActivity()).getModalDialogManager();
        mFullscreenSigninCoordinator =
                new FullscreenSigninCoordinator(
                        requireContext(),
                        mModalDialogManager,
                        this,
                        PrivacyPreferencesManagerImpl.getInstance(),
                        createConfig(context),
                        SigninAccessPoint.START_PAGE);

        var pageDelegate = assumeNonNull(getPageDelegate());
        if (pageDelegate.isLaunchedFromCct()) {
            mSkipTosDialogPolicyListener =
                    new SkipTosDialogPolicyListener(
                            pageDelegate.getPolicyLoadListener(),
                            EnterpriseInfo.getInstance(),
                            null);
            mSkipTosDialogPolicyListener.onAvailable(
                    (Boolean skipTos) -> {
                        if (skipTos) exitFirstRun();
                    });
        }
    }

    private static FullscreenSigninConfig createConfig(Context context) {
        return new FullscreenSigninConfig(
                /* title= */ context.getString(getTitleStringId()),
                /* subtitle= */ context.getString(getSubtitleStringId()),
                /* dismissText= */ context.getString(R.string.signin_fre_stay_signed_out_button),
                /* logoId= */ 0,
                /* shouldDisableSignin= */ DeviceInfo.isAutomotive(),
                /* surveyType= */ SigninSurveyController.SigninSurveyType.FRE,
                /* selectedAccountEmail= */ null,
                /* signinFlow= */ SigninAndHistorySyncCoordinator.SigninFlow.DEFAULT_SIGNIN);
    }

    @VisibleForTesting
    static @StringRes int getTitleStringId() {
        if (ChromeFeatureList.sFREStringChanges.isEnabled()) {
            if (ChromeFeatureList.sFREStringChangesPersonalized.getValue()) {
                return R.string.signin_fre_personalized_title;
            }
            if (ChromeFeatureList.sFREStringChangesSafety.getValue()) {
                return R.string.signin_fre_safety_title;
            }
            if (ChromeFeatureList.sFREStringChangesSeamlessness.getValue()) {
                return R.string.signin_fre_seamlessness_title;
            }
        }
        return R.string.signin_fre_title;
    }

    @VisibleForTesting
    static @StringRes int getSubtitleStringId() {
        // All FREStringChanges arms share the same subtitle.
        if (ChromeFeatureList.sFREStringChanges.isEnabled()
                && (ChromeFeatureList.sFREStringChangesPersonalized.getValue()
                        || ChromeFeatureList.sFREStringChangesSafety.getValue()
                        || ChromeFeatureList.sFREStringChangesSeamlessness.getValue())) {
            return R.string.signin_fre_experiment_subtitle;
        }
        return R.string.signin_fre_subtitle;
    }

    @Override
    public void onDetach() {
        super.onDetach();
        mFragmentView = null;
        if (mSkipTosDialogPolicyListener != null) {
            mSkipTosDialogPolicyListener.destroy();
            mSkipTosDialogPolicyListener = null;
        }
        mFullscreenSigninCoordinator.destroy();
        if (mDeviceLockCoordinator != null) {
            mDeviceLockCoordinator.destroy();
            mDeviceLockCoordinator = null;
        }
        if (mManagementNoticeBackPressCallback != null) {
            mManagementNoticeBackPressCallback.remove();
            mManagementNoticeBackPressCallback = null;
        }
        if (mManagementNoticeCoordinator != null) {
            mManagementNoticeCoordinator.destroy();
            mManagementNoticeCoordinator = null;
        }
    }

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        super.onConfigurationChanged(newConfig);
        assumeNonNull(mFragmentView);
        // Device lock or the management notice screens don't have configuration-specific layouts.
        // However, the main view does. Because of this on each configuration change the main view
        // must be reinflated, even if it's not currently displayed.
        mMainView =
                inflateFragmentView(
                        (LayoutInflater)
                                getActivity().getSystemService(Context.LAYOUT_INFLATER_SERVICE),
                        getActivity());
        // Keep the device lock page or management notice if it's currently displayed.
        if (mDeviceLockCoordinator == null && mManagementNoticeCoordinator == null) {
            mFragmentView.removeAllViews();
            mFragmentView.addView(mMainView);
        }
    }

    @Override
    public View onCreateView(
            LayoutInflater inflater,
            @Nullable ViewGroup container,
            @Nullable Bundle savedInstanceState) {
        mFragmentView = new FrameLayout(getActivity());
        mMainView = inflateFragmentView(inflater, getActivity());
        mFragmentView.addView(mMainView);

        return mFragmentView;
    }

    @Override
    public void onActivityResult(int requestCode, int resultCode, @Nullable Intent data) {
        if (requestCode != ADD_ACCOUNT_REQUEST_CODE) return;
        String accountEmail =
                data == null
                        ? null
                        : IntentUtils.safeGetStringExtra(data, AccountManager.KEY_ACCOUNT_NAME);
        if (resultCode != Activity.RESULT_OK || accountEmail == null) {
            mFullscreenSigninCoordinator.onAddAccountCanceled();
            return;
        }
        mFullscreenSigninCoordinator.onAccountAdded(accountEmail);
    }

    /** Implements {@link FirstRunFragment}. */
    @Override
    public void setInitialA11yFocus() {
        // Ignore calls before view is created.
        if (getView() == null) return;

        final View title = getView().findViewById(R.id.title);
        title.sendAccessibilityEvent(AccessibilityEvent.TYPE_VIEW_FOCUSED);
    }

    /** Implements {@link FirstRunFragment}. */
    @Override
    public void reset() {
        mFullscreenSigninCoordinator.reset();
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate}. */
    @Override
    public void addAccount(@Nullable String accountEmail) {
        assumeNonNull(getPageDelegate())
                .recordFreProgressHistogram(MobileFreProgress.WELCOME_ADD_ACCOUNT);
        AccountManagerFacadeProvider.getInstance()
                .createAddAccountIntent(
                        accountEmail,
                        (@Nullable Intent intent) -> {
                            if (intent != null) {
                                startActivityForResult(intent, ADD_ACCOUNT_REQUEST_CODE);
                                return;
                            }

                            // AccountManagerFacade couldn't create intent, use SigninUtils to open
                            // settings instead, unless the device doesn't allow adding accounts.
                            final Profile profile =
                                    assertNonNull(getProfileSupplier().get()).getOriginalProfile();
                            final SigninManager signinManager =
                                    IdentityServicesProvider.get().getSigninManager(profile);
                            SigninUtils.openDeviceSettingsForAllAccountsUnlessBlocked(
                                    getActivity(), assertNonNull(signinManager));
                            mFullscreenSigninCoordinator.onAddAccountCanceled();
                        });
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate}. */
    @Override
    public void acceptTermsOfService(boolean allowMetricsAndCrashUploading) {
        assumeNonNull(getPageDelegate()).acceptTermsOfService(allowMetricsAndCrashUploading);
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate}. */
    @Override
    public void advanceToNextPage() {
        var pageDelegate = getPageDelegate();
        if (pageDelegate != null) {
            pageDelegate.advanceToNextPage();
        }
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate} */
    @Override
    public void abortFlow() {
        exitFirstRun();
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate}. */
    @Override
    public void recordUserSignInHistograms(@AccountConsistencyPromoAction int promoAction) {
        @MobileFreProgress
        int progressState =
                promoAction == AccountConsistencyPromoAction.SIGNED_IN_WITH_DEFAULT_ACCOUNT
                        ? MobileFreProgress.WELCOME_SIGNIN_WITH_DEFAULT_ACCOUNT
                        : MobileFreProgress.WELCOME_SIGNIN_WITH_NON_DEFAULT_ACCOUNT;
        assumeNonNull(getPageDelegate()).recordFreProgressHistogram(progressState);
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate}. */
    @Override
    public void recordSigninDismissedHistograms() {
        assumeNonNull(getPageDelegate())
                .recordFreProgressHistogram(MobileFreProgress.WELCOME_DISMISS);
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate}. */
    @Override
    public void recordLoadCompletedHistograms(@FullscreenSigninLoadPoint int slowestLoadPoint) {
        assumeNonNull(getPageDelegate()).recordLoadCompletedHistograms(slowestLoadPoint);
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate}. */
    @Override
    public void recordNativeInitializedHistogram() {
        assumeNonNull(getPageDelegate()).recordNativeInitializedHistogram();
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate}. */
    @Override
    public void logPromoShownFunnelEventOnBackPress(
            @SigninAccessPoint int accessPoint, @SigninFunnelEvent int event) {
        // This fragment and its coordinator are reused when the user navigates back to the
        // sign-in page, so the promo shown event needs to be logged again.
        SigninMetricsUtils.logSigninFunnelEvent(accessPoint, event);
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate}. */
    @Override
    public void showInfoPage(@StringRes int url) {
        assumeNonNull(getPageDelegate()).showInfoPage(url);
    }

    @Override
    public OneshotSupplier<ProfileProvider> getProfileSupplier() {
        return assumeNonNull(getPageDelegate()).getProfileProviderSupplier();
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate}. */
    @Override
    public OneshotSupplier<Boolean> getPolicyLoadListener() {
        return assumeNonNull(getPageDelegate()).getPolicyLoadListener();
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate}. */
    @Override
    public MonotonicObservableSupplier<Boolean> getChildAccountStatusSupplier() {
        return assumeNonNull(getPageDelegate()).getChildAccountStatusSupplier();
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate}. */
    @Override
    public Promise<@Nullable Void> getNativeInitializationPromise() {
        return assumeNonNull(getPageDelegate()).getNativeInitializationPromise();
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate}. */
    @Override
    public boolean shouldDisplayManagementNoticeOnManagedDevices() {
        return true;
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate}. */
    @Override
    public boolean shouldDisplayFooterText() {
        return true;
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate}. */
    @Override
    public boolean shouldShowWelcomeScreenWhenNoAccountCanBeAdded() {
        return true;
    }

    @MainThread
    private void exitFirstRun() {
        // Make sure this function is called at most once.
        if (!mExitFirstRunCalled) {
            mExitFirstRunCalled = true;
            PostTask.postDelayedTask(
                    TaskTraits.UI_DEFAULT,
                    () -> {
                        mDelayedExitFirstRunCalledForTesting = true;

                        // If the fragment is no longer added or the host activity is finishing,
                        // someone else has handled the flow and we should not exit the FRE.
                        var pageDelegate = getPageDelegate();
                        if (!isAdded() || pageDelegate == null || requireActivity().isFinishing()) {
                            return;
                        }

                        pageDelegate.exitFirstRun();
                    },
                    FirstRunUtils.getSkipTosExitDelayMs());
        }
    }

    private View inflateFragmentView(LayoutInflater inflater, Activity activity) {
        boolean useLandscapeLayout = SigninUtils.shouldShowDualPanesHorizontalLayout(activity);
        boolean useCentered = useCenteredLayout();

        int layoutId;
        if (useLandscapeLayout) {
            layoutId =
                    useCentered
                            ? R.layout.fullscreen_signin_landscape_centered_view
                            : R.layout.fullscreen_signin_landscape_view;
        } else {
            layoutId =
                    useCentered
                            ? R.layout.fullscreen_signin_portrait_centered_view
                            : R.layout.fullscreen_signin_portrait_view;
        }

        final FullscreenSigninView view =
                (FullscreenSigninView) inflater.inflate(layoutId, null, false);
        mCenteredLayoutInflated = useCentered;
        mFullscreenSigninCoordinator.setView(view);
        return view;
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate}. */
    @Override
    public void displayDeviceLockPage(CoreAccountId selectedAccountId) {
        final Profile profile = assertNonNull(getProfileSupplier().get()).getOriginalProfile();

        mDeviceLockCoordinator =
                new DeviceLockCoordinator(
                        this,
                        assumeNonNull(getPageDelegate()).getWindowAndroid(),
                        profile,
                        getActivity(),
                        selectedAccountId);
    }

    /** Implements {@link DeviceLockCoordinator.Delegate}. */
    @Override
    public void setView(View view) {
        assumeNonNull(mFragmentView);
        mFragmentView.removeAllViews();
        mFragmentView.addView(view);
    }

    /** Implements {@link DeviceLockCoordinator.Delegate}. */
    @Override
    public void onDeviceLockReady() {
        if (mFragmentView != null) {
            restoreMainView();
        }
        if (mDeviceLockCoordinator != null) {
            mDeviceLockCoordinator.destroy();
            mDeviceLockCoordinator = null;

            // Hold off on continuing sign-in if the delegate is null (due to the host activity
            // being killed in the background.
            if (getPageDelegate() != null) {
                mFullscreenSigninCoordinator.continueSignIn();
            }
        }
    }

    /** Implements {@link DeviceLockCoordinator.Delegate}. */
    @Override
    public void onDeviceLockRefused() {
        mFullscreenSigninCoordinator.cancelSignInAndDismiss();
    }

    @Override
    public @DeviceLockActivityLauncher.Source String getSource() {
        return DeviceLockActivityLauncher.Source.FIRST_RUN;
    }

    private void restoreMainView() {
        assumeNonNull(mFragmentView);
        mFragmentView.removeAllViews();
        mFragmentView.addView(mMainView);
    }

    /** Implements {@link FullscreenSigninCoordinator.Delegate}. */
    @Override
    public void displayManagementNotice(
            CoreAccountId accountId, ConfirmManagedSyncDataDialogCoordinator.Listener listener) {
        if (!isAdded()) return;

        final Profile profile = assertNonNull(getProfileSupplier().get()).getOriginalProfile();
        mManagementNoticeListener = listener;
        mManagementNoticeCoordinator =
                new EnterpriseSignalsDisclaimerCoordinator(
                        requireContext(),
                        assertNonNull(IdentityServicesProvider.get().getIdentityManager(profile)),
                        accountId,
                        EnterpriseSignalsDisclaimerCoordinator.PresentationMode
                                .FIRST_RUN_EXPERIENCE,
                        this);
        setView(mManagementNoticeCoordinator.getView());

        // Treat back press while the notice is displayed as a decline.
        mManagementNoticeBackPressCallback =
                new OnBackPressedCallback(/* enabled= */ true) {
                    @Override
                    public void handleOnBackPressed() {
                        onDecline();
                    }
                };
        requireActivity()
                .getOnBackPressedDispatcher()
                .addCallback(this, mManagementNoticeBackPressCallback);
    }

    /** Implements {@link EnterpriseSignalsDisclaimerCoordinator.Delegate}. */
    @Override
    public void showInfoPage(String url) {
        assumeNonNull(getPageDelegate()).showInfoPage(url);
    }

    /** Implements {@link EnterpriseSignalsDisclaimerCoordinator.Delegate}. */
    @Override
    public void onAccept() {
        var listener = dismissManagementNotice();
        if (listener != null) {
            listener.onConfirm();
        }
    }

    /** Implements {@link EnterpriseSignalsDisclaimerCoordinator.Delegate}. */
    @Override
    public void onDecline() {
        var listener = dismissManagementNotice();
        if (listener != null) {
            listener.onCancel();
        }
    }

    /**
     * Hides and destroys the management notice.
     *
     * @return The listener that should be notified about the user's decision, or null if the notice
     *     wasn't showing.
     */
    private ConfirmManagedSyncDataDialogCoordinator.@Nullable Listener dismissManagementNotice() {
        var listener = mManagementNoticeListener;
        mManagementNoticeListener = null;
        if (mManagementNoticeBackPressCallback != null) {
            mManagementNoticeBackPressCallback.remove();
            mManagementNoticeBackPressCallback = null;
        }
        if (mManagementNoticeCoordinator != null) {
            if (mFragmentView != null) {
                restoreMainView();
            }
            mManagementNoticeCoordinator.destroy();
            mManagementNoticeCoordinator = null;
        }
        return listener;
    }

    boolean getDelayedExitFirstRunCalledForTesting() {
        return mDelayedExitFirstRunCalledForTesting;
    }

    Drawable getProfilePictureForTesting() {
        return mFullscreenSigninCoordinator.getProfilePictureForTesting(); // IN-TEST
    }

    void setStartAnimationForTesting(boolean start) {
        mFullscreenSigninCoordinator.setStartAnimationForTesting(start); // IN-TEST
    }

    @Nullable BadgeConfig getSigninAnimationBadgeConfigForTesting() {
        return mFullscreenSigninCoordinator.getSigninAnimationBadgeConfigForTesting(); // IN-TEST
    }

    @Nullable BadgeConfig getContinueButtonBadgeConfigForTesting() {
        return mFullscreenSigninCoordinator.getContinueButtonBadgeConfigForTesting(); // IN-TEST
    }

    @Override
    public void onInitialLoadCompleted() {
        if (!isAdded()) return;
        // Null when called synchronously from FullscreenSigninCoordinator's constructor in
        // onAttach() before mFullscreenSigninCoordinator is assigned.
        if (mFullscreenSigninCoordinator != null) {
            mFullscreenSigninCoordinator.setConfig(createConfig(requireContext()));
        }
        if (mCenteredLayoutInflated) return;
        if (mFragmentView == null) return;

        if (useCenteredLayout()) {
            // TODO(crbug.com/537826242): This scene transition is only needed to support
            // flag-guarding by transitioning between two different layout files
            // (standard vs centered). Once the flag is permanently enabled, we should merge them
            // into a single ConstraintLayout file and move this transition back to the view binder
            // (reusing beginDelayedTransition) to remove this scene transition code.
            mCenteredLayoutInflated = true;
            final FrameLayout fragmentView = mFragmentView;
            boolean useLandscapeLayout =
                    SigninUtils.shouldShowDualPanesHorizontalLayout(getActivity());
            int layoutId =
                    useLandscapeLayout
                            ? R.layout.fullscreen_signin_landscape_centered_view
                            : R.layout.fullscreen_signin_portrait_centered_view;

            Scene scene = Scene.getSceneForLayout(fragmentView, layoutId, getActivity());
            scene.setEnterAction(
                    () -> {
                        FullscreenSigninView newView =
                                assertNonNull(fragmentView.findViewById(R.id.fullscreen_signin));
                        mMainView = newView;
                        mFullscreenSigninCoordinator.setView(newView);
                    });
            Transition transition =
                    TransitionInflater.from(getActivity())
                            .inflateTransition(R.transition.fullscreen_signin_transition);

            TransitionManager.go(scene, transition);
        }
    }

    private boolean useCenteredLayout() {
        return getNativeInitializationPromise().isFulfilled()
                && ChromeFeatureList.isEnabled(ChromeFeatureList.ANDROID_FRE_LAYOUT_UPDATE);
    }
}
