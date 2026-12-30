// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.graphics.Color;
import android.os.Bundle;
import android.view.View;

import androidx.activity.OnBackPressedCallback;
import androidx.activity.result.ActivityResult;
import androidx.annotation.ColorInt;

import org.chromium.base.Callback;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.signin.services.AccountPreviewDataService;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninFlowTimestampsLogger.FlowVariant;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtils;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtils.State;
import org.chromium.chrome.browser.signin.services.SigninPreferencesManager;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.NoAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.WithAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncCoordinator.SigninFlow;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerLaunchMode;
import org.chromium.chrome.browser.ui.signin.account_picker.PostSigninOperationResult;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncConfig;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncHelper;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler.BackPressResult;
import org.chromium.components.signin.AccountManagerFacadeProvider;
import org.chromium.components.signin.SigninFeatureMap;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.base.CoreAccountInfo;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.identitymanager.IdentityManager.RefreshTokensLoadingState;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.sync.SyncService;
import org.chromium.components.sync.UserSelectableType;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modaldialog.ModalDialogProperties.ButtonType;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.List;
import java.util.function.Function;
import java.util.function.Supplier;

/** Responsible of showing the correct sub-component of the sign-in and history opt-in flow. */
@NullMarked
public class BottomSheetSigninAndHistorySyncCoordinator extends SigninAndHistorySyncCoordinator
        implements SigninBottomSheetCoordinator.Delegate,
                HistorySyncCoordinator.HistorySyncDelegate,
                SigninSnackbarController.Listener,
                ActivityResultTracker.ResultListener {

    private static final String ADD_ACCOUNT_ACTIVITY_KEY = "ADD_ACCOUNT_ACTIVITY_KEY";
    private static final int HISTORY_SYNC_ENTER_ANIMATION_DELAY_MS = 100;
    private final WindowAndroid mWindowAndroid;
    private final Activity mActivity;
    private final ActivityResultTracker mActivityResultTracker;

    // TODO(https://crbug.com/469772349): Remove this interface once the migration is
    // completed, as this delegate is necessary only when the sign-in activity is used.
    private final @Nullable ActivityDelegate mActivityDelegate;
    private final Delegate mDelegate;
    private final DeviceLockActivityLauncher mDeviceLockActivityLauncher;
    private final @Nullable OneshotSupplier<Profile> mProfileSupplier;
    private final Supplier<BottomSheetController> mBottomSheetControllerSupplier;
    private final Supplier<ModalDialogManager> mModalDialogManagerSupplier;
    private final Supplier<@Nullable SnackbarManager> mSnackbarManagerSupplier;
    private final @SigninAccessPoint int mSigninAccessPoint;
    private final boolean mIsLegacyFlow;

    // Properties being set once for the coordinator's lifetime.
    private boolean mFlowInitialized;
    private @MonotonicNonNull Profile mProfile;
    private @MonotonicNonNull IdentityManager mIdentityManager;
    private @MonotonicNonNull SigninManager mSigninManager;

    // TODO(https://crbug.com/469772349): Remove @Nullable once the legacy flow will be removed.
    // Each access point use a different key as a same activity can host different instances of this
    // coordinator.
    private @Nullable String mRegisteredActivityKey;

    // Properties related to a started sign-in flow, that should be cleared after finishing the flow
    // finishes.
    private @Nullable AccountsLoadedObserver mAccountsLoadedObserver;
    private @Nullable SigninBottomSheetCoordinator mSigninBottomSheetCoordinator;
    private @Nullable HistorySyncCoordinator mHistorySyncCoordinator;
    private @Nullable PropertyModel mDialogModel;
    private BottomSheetSigninAndHistorySyncConfig mConfig;
    private @Nullable DelegateContext mDelegateContext;
    private boolean mDidShowSigninStep;
    private @Nullable String mPendingAddedAccountEmail;
    // This is used for the sign-in Activity only, doesn't need clean-up in the activityless sign-in
    // flow.
    private @ColorInt int mScrimStatusBarColor = Color.TRANSPARENT;

    /**
     * This is a delegate that the sign-in activity needs to implement.
     *
     * <p>TODO(https://crbug.com/469772349): Remove this interface once the migration is completed,
     * as this delegate is necessary only when the sign-in activity is used.
     */
    @Deprecated
    public interface ActivityDelegate {
        /** Called when the user starts the Google Play Services "add account" flow. */
        void addAccount();

        /**
         * Returns whether the history sync modal dialog is shown in full screen mode instead of
         * dialog mode.
         */
        boolean isHistorySyncShownFullScreen();

        /** Called to change the status bar color. */
        void setStatusBarColor(int statusBarColor);
    }

    /** This is a delegate that the sign-in flow embedder needs to implement. */
    public interface Delegate {

        /**
         * Notifies the delegate that the sign-in step has completed successfully, and allows it to
         * perform domain-specific post-sign-in logic before potentially closing the bottom sheet.
         * If you wish to wait until the entire flow (including History Sync) is finished and the
         * bottom sheet is dismissed, use {@link #onFlowComplete()} instead.
         *
         * <p>This is called while the sign-in bottom sheet is still visible.
         *
         * @param signedInAccount The account that was just signed in.
         * @param delegateContext The state persisted across activity recreation, if provided.
         * @param onComplete Callback to be called when the post-sign-in delegate logic is finished.
         */
        default void runPostSigninAction(
                CoreAccountInfo signedInAccount,
                @Nullable DelegateContext delegateContext,
                Callback<@PostSigninOperationResult Integer> onComplete) {
            onComplete.onResult(PostSigninOperationResult.SUCCESS);
        }

        /**
         * Called when the whole flow finishes. Also invoked with {@link
         * SigninAndHistorySyncCoordinator.Result#aborted()} — potentially synchronously during
         * {@link BottomSheetSigninAndHistorySyncCoordinator#startSigninFlow} — when the flow cannot
         * start, so callers should register any completion state before calling {@link
         * BottomSheetSigninAndHistorySyncCoordinator#startSigninFlow}.
         */
        default void onFlowComplete(SigninAndHistorySyncCoordinator.Result result) {}

        /**
         * Called when the sign-in flow has been undone, executing after the user has been signed
         * out and history sync has been optionally opted out.
         */
        default void onSigninUndone() {}

        /** Returns the sign-in flow variant for logging purposes. */
        default @FlowVariant String getSigninFlowVariant() {
            return FlowVariant.OTHER;
        }

        /**
         * Returns a factory method to restore {@link DelegateContext} from a bundle. If this method
         * returns null, the {@link DelegateContext} will not be restored across activity
         * recreation.
         */
        default @Nullable Function<Bundle, DelegateContext> getDelegateContextFactory() {
            return null;
        }

        /** Called when the coordinator is destroyed. */
        default void onSigninCoordinatorDestroyed() {}
    }

    /**
     * Creates an instance of {@link BottomSheetSigninAndHistorySyncCoordinator} for the sign-in
     * bottom sheet based flow, hosted by the access point's activity.
     *
     * <p>This method **Does Not** start the sign-in UI flow, {@link #startSigninFlow} must be
     * called to do so.
     *
     * <p>This 2-step start design is due to the need of registering the add account result callback
     * early, even without the need ot starting a sign-in flow, to catch any in-flight add account
     * result received after the base activity is recreated (e.g Chrome killed due to memory
     * pressure).
     *
     * @param windowAndroid The window that hosts the sign-in & history opt-in flow.
     * @param activity The {@link Activity} that hosts the sign-in &opt-in flow.
     * @param activityResultTracker the {@link ActivityResultTracker} for launching new activities
     *     and watching for their result.
     * @param delegate The delegate for this coordinator.
     * @param deviceLockActivityLauncher The launcher to start up the device lock page.
     * @param profileSupplier The supplier of the current profile.
     * @param bottomSheetControllerSupplier The supplier of the sign-in bottomsheet controller.
     * @param modalDialogManagerSupplier The supplier of the {@link ModalDialogManager}
     * @param snackbarManagerSupplier The supplier of the manager for displaying snackbars at the
     *     bottom of the activity.
     * @param signinAccessPoint The entry point for the sign-in.
     */
    public static BottomSheetSigninAndHistorySyncCoordinator createAndObserveAddAccountResult(
            WindowAndroid windowAndroid,
            Activity activity,
            ActivityResultTracker activityResultTracker,
            BottomSheetSigninAndHistorySyncCoordinator.Delegate delegate,
            DeviceLockActivityLauncher deviceLockActivityLauncher,
            OneshotSupplier<Profile> profileSupplier,
            Supplier<BottomSheetController> bottomSheetControllerSupplier,
            Supplier<ModalDialogManager> modalDialogManagerSupplier,
            Supplier<@Nullable SnackbarManager> snackbarManagerSupplier,
            @SigninAccessPoint int signinAccessPoint) {
        return new BottomSheetSigninAndHistorySyncCoordinator(
                windowAndroid,
                activity,
                activityResultTracker,
                delegate,
                deviceLockActivityLauncher,
                profileSupplier,
                bottomSheetControllerSupplier,
                modalDialogManagerSupplier,
                snackbarManagerSupplier,
                signinAccessPoint);
    }

    private BottomSheetSigninAndHistorySyncCoordinator(
            WindowAndroid windowAndroid,
            Activity activity,
            ActivityResultTracker activityResultTracker,
            Delegate delegate,
            DeviceLockActivityLauncher deviceLockActivityLauncher,
            OneshotSupplier<Profile> profileSupplier,
            Supplier<BottomSheetController> bottomSheetControllerSupplier,
            Supplier<ModalDialogManager> modalDialogManagerSupplier,
            Supplier<@Nullable SnackbarManager> snackbarManagerSupplier,
            @SigninAccessPoint int signinAccessPoint) {
        mWindowAndroid = windowAndroid;
        mActivity = activity;
        mActivityResultTracker = activityResultTracker;
        mDelegate = delegate;
        mDeviceLockActivityLauncher = deviceLockActivityLauncher;
        mProfileSupplier = profileSupplier;
        mBottomSheetControllerSupplier = bottomSheetControllerSupplier;
        mModalDialogManagerSupplier = modalDialogManagerSupplier;
        mSnackbarManagerSupplier = snackbarManagerSupplier;
        mSigninAccessPoint = signinAccessPoint;
        mActivityDelegate = null;
        mIsLegacyFlow = false;

        mRegisteredActivityKey = ADD_ACCOUNT_ACTIVITY_KEY + signinAccessPoint;
        activityResultTracker.register(this);

        // TODO(crbug.com/41493768): Implement the loading state UI.
    }

    /**
     * Creates an instance of {@link BottomSheetSigninAndHistorySyncCoordinator} and shows the
     * sign-in bottom sheet based flow, hosted by the (@link SigninAndHistorySyncActivity).
     *
     * <p>This method **Does** start the sign-in UI flow.
     *
     * @param windowAndroid The window that hosts the sign-in & history opt-in flow.
     * @param activity The {@link Activity} that hosts the sign-in &opt-in flow.
     * @param activityResultTracker the {@link ActivityResultTracker} for launching new activities
     *     and watching for their result.
     * @param activityDelegate The delegate for this coordinator implemented for the activity-based
     *     sign-in flow.
     * @param delegate The delegate for this coordinator.
     * @param deviceLockActivityLauncher The launcher to start up the device lock page.
     * @param profileProviderSupplier The supplier of the current {@link ProfileProvider}.
     * @param bottomSheetControllerSupplier The controller of the sign-in bottomsheet.
     * @param modalDialogManagerSupplier The supplier of the {@link ModalDialogManager}
     * @param config The configuration for the bottom sheet.
     * @param signinAccessPoint The entry point for the sign-in.
     * @deprecated Use the other constructor instead. This will be removed in
     *     https://crbug.com/469772349.
     */
    @Deprecated
    public BottomSheetSigninAndHistorySyncCoordinator(
            WindowAndroid windowAndroid,
            Activity activity,
            ActivityResultTracker activityResultTracker,
            ActivityDelegate activityDelegate,
            Delegate delegate,
            DeviceLockActivityLauncher deviceLockActivityLauncher,
            OneshotSupplier<ProfileProvider> profileProviderSupplier,
            BottomSheetController bottomSheetControllerSupplier,
            Supplier<ModalDialogManager> modalDialogManagerSupplier,
            BottomSheetSigninAndHistorySyncConfig config,
            @SigninAccessPoint int signinAccessPoint) {
        mWindowAndroid = windowAndroid;
        mActivity = activity;
        mActivityResultTracker = activityResultTracker;
        mActivityDelegate = activityDelegate;
        mDelegate = delegate;
        mDeviceLockActivityLauncher = deviceLockActivityLauncher;
        mProfileSupplier = null;
        mBottomSheetControllerSupplier = SupplierUtils.of(bottomSheetControllerSupplier);
        mModalDialogManagerSupplier = modalDialogManagerSupplier;
        mSigninAccessPoint = signinAccessPoint;
        mConfig = config;
        mSnackbarManagerSupplier = SupplierUtils.of(null);
        mIsLegacyFlow = true;

        profileProviderSupplier.onAvailable(
                profileProvider ->
                        onProfileAvailable(
                                profileProvider.getOriginalProfile(),
                                this::finishLoadingAndSelectSigninFlow));

        // TODO(crbug.com/41493768): Implement the loading state UI.
    }

    /**
     * Starts the sign-in and history sync UI flow.
     *
     * <p>This method should be called when the user takes an action to begin the sign-in flow
     * (e.g., tapping a "sign-in" button). While the coordinator constructor should be called early
     * (e.g. as soon as the access point's UI is ready) to handle prerequisites like registering the
     * "add account" activity callback or initialize the coordinator internals, this method is what
     * launches the flow with the given configuration.
     *
     * <p>See {@code //chrome/browser/ui/android/signin/seamless_signin.md} for seamless sign-in
     * requirements and overview.
     *
     * @param config The configuration for the bottom sheet.
     */
    @Initializer
    public void startSigninFlow(BottomSheetSigninAndHistorySyncConfig config) {
        startSigninFlowInternal(config, /* delegateContext= */ null);
    }

    /**
     * Starts the sign-in and history sync UI flow with a {@link DelegateContext} that will be
     * passed to delegate callbacks.
     *
     * @param config The configuration for the bottom sheet.
     * @param delegateContext The delegate-specific state.
     */
    @Initializer
    public void startSigninFlow(
            BottomSheetSigninAndHistorySyncConfig config, DelegateContext delegateContext) {
        startSigninFlowInternal(config, delegateContext);
    }

    private void startSigninFlowInternal(
            BottomSheetSigninAndHistorySyncConfig config,
            @Nullable DelegateContext delegateContext) {
        // Assert that the previous flow finished properly.
        assert !mDidShowSigninStep;
        assert mDialogModel == null;
        assert mPendingAddedAccountEmail == null;

        mConfig = config;
        mDelegateContext = delegateContext;
        assumeNonNull(mProfileSupplier)
                .runSyncOrOnAvailable(
                        profile -> {
                            validateProfile(profile);
                            if (canStartSigninAndHistorySyncOrShowError(
                                    mActivity,
                                    profile,
                                    config.historyOptInMode,
                                    mSigninAccessPoint,
                                    /* selectedEmail= */ null,
                                    SigninFlow.DEFAULT_SIGNIN)) {
                                onProfileAvailable(profile, this::finishLoadingAndSelectSigninFlow);
                            } else {
                                mProfile = profile;
                                onFlowComplete(SigninAndHistorySyncCoordinator.Result.aborted());
                            }
                        });
    }

    /**
     * Implements {@link SigninAndHistorySyncCoordinator}. Call the child coordinators' `destroy`
     * method to release resources, should be called when the hosting activity is destroyed.
     */
    @Override
    public void destroy() {
        if (mAccountsLoadedObserver != null) {
            assert mIdentityManager != null;
            mIdentityManager.removeObserver(mAccountsLoadedObserver);
            mAccountsLoadedObserver = null;
        }

        if (mSigninBottomSheetCoordinator != null) {
            mSigninBottomSheetCoordinator.destroy();
            mSigninBottomSheetCoordinator = null;
        }

        if (mHistorySyncCoordinator != null) {
            mHistorySyncCoordinator.destroy();
            mHistorySyncCoordinator = null;
        }

        if (!mIsLegacyFlow) {
            mActivityResultTracker.unregister(this);
        }

        mDelegate.onSigninCoordinatorDestroyed();
    }

    /** Returns the delegate provided to this coordinator. */
    public Delegate getDelegate() {
        return mDelegate;
    }

    /**
     * Implements {@link SigninAndHistorySyncCoordinator}. Called when an Google Play Services "add
     * account" flow started at the activity level has finished without being completed.
     */
    @Override
    public void onAddAccountCanceled() {
        // If the activity was killed during the add account flow (reason why the flow is not yet
        // initialized), proceed as if the user started the sign-in flow for the first time.
    }

    /**
     * Implements {@link SigninAndHistorySyncCoordinator}. Called when an account is added via
     * Google Play Services "add account" flow started at the activity level.
     */
    @Override
    public void onAccountAdded(String accountEmail) {
        // If the activity was killed during the "add account" flow, the account email is cached.
        // Once the sign-in flow is initialized, sign-in will start automatically using this cached
        // email. This ensures consistent behavior regardless of whether the base activity was
        // destroyed in the background during the "add account" flow.
        if (!mFlowInitialized) {
            mPendingAddedAccountEmail = accountEmail;
            return;
        }
        notifyAccountAdded(accountEmail);
    }

    /** Implements {@link SigninAndHistorySyncCoordinator}. */
    @Override
    public void onConfigurationChange() {
        if (mHistorySyncCoordinator != null) {
            assert mProfile != null;
            mHistorySyncCoordinator.maybeRecreateView();
            showDialogContentView();
        }
    }

    /** Implements {@link SigninAndHistorySyncCoordinator}. */
    @Override
    public @BackPressResult int handleBackPress() {
        return BackPressResult.UNKNOWN;
    }

    /** Implements {@link SigninBottomSheetCoordinator.Delegate}. */
    @Override
    public void addAccount() {
        if (mActivityDelegate == null) {
            SigninMetricsUtils.logAddAccountStateHistogram(State.REQUESTED);
            AccountManagerFacadeProvider.getInstance()
                    .createAddAccountIntent(
                            null,
                            intent -> {
                                if (intent == null) {
                                    // AccountManagerFacade couldn't create the intent, use
                                    // SigninUtils to open settings instead, unless the device
                                    // doesn't allow adding accounts.
                                    SigninMetricsUtils.logAddAccountStateHistogram(State.FAILED);
                                    SigninUtils.openDeviceSettingsForAllAccountsUnlessBlocked(
                                            mActivity, assertNonNull(mSigninManager));
                                    return;
                                }
                                SigninMetricsUtils.logAddAccountStateHistogram(State.STARTED);
                                Bundle configBundle =
                                        SigninAndHistorySyncBundleHelper.getBundle(
                                                mConfig, mDelegateContext);
                                mActivityResultTracker.startActivity(this, intent, configBundle);
                            });
        } else {
            mActivityDelegate.addAccount();
        }
    }

    /** Implements {@link SigninBottomSheetCoordinator.Delegate}. */
    @Override
    public void runPostSigninAction(
            CoreAccountInfo signedInAccount,
            Callback<@PostSigninOperationResult Integer> onComplete) {
        mDelegate.runPostSigninAction(signedInAccount, mDelegateContext, onComplete);
    }

    /** Implements {@link SigninBottomSheetCoordinator.Delegate}. */
    @Override
    public void onSignInComplete() {
        if (mSigninAccessPoint == SigninAccessPoint.BOOKMARK_MANAGER) {
            SyncService syncService =
                    assumeNonNull(SyncServiceFactory.getForProfile(assertNonNull(mProfile)));
            syncService.setSelectedType(UserSelectableType.BOOKMARKS, true);
            syncService.setSelectedType(UserSelectableType.READING_LIST, true);
        }

        if (mSigninBottomSheetCoordinator == null) {
            return;
        }

        if (mConfig.signinSurveyType != null) {
            SigninSurveyController.registerTrigger(mProfile, mConfig.signinSurveyType);
        }

        mSigninBottomSheetCoordinator.destroy();
        mSigninBottomSheetCoordinator = null;
        PostTask.postDelayedTask(
                TaskTraits.UI_DEFAULT,
                this::maybeShowHistoryOptInDialog,
                HISTORY_SYNC_ENTER_ANIMATION_DELAY_MS);
    }

    /** Implements {@link SigninBottomSheetCoordinator.Delegate}. */
    @Override
    public void onSignInCancel() {
        if (mSigninBottomSheetCoordinator == null) {
            return;
        }

        mSigninBottomSheetCoordinator.destroy();
        mSigninBottomSheetCoordinator = null;
        onFlowComplete(SigninAndHistorySyncCoordinator.Result.aborted());
    }

    /** Implements {@link SigninSnackbarController.Listener} */
    @Override
    public void onSigninUndone() {
        mDelegate.onSigninUndone();
    }

    /** Implements {@link SigninBottomSheetCoordinator.Delegate}. */
    @Override
    public void setStatusBarColor(@ColorInt int color) {
        if (mActivityDelegate == null) {
            return;
        }
        // TRANSPARENT is set at the start and end of the bottom sheet scrim fade out animation.
        // After the scrim fades out, the status bar background needs to be reset to match the
        // history sync full screen dialog if it's appearing next. In case the history sync dialog
        // is skipped, the activity will finish and the status bar color change is not shown to the
        // user.
        if (color != Color.TRANSPARENT) {
            mActivityDelegate.setStatusBarColor(color);
        } else if (mDialogModel != null && mScrimStatusBarColor != Color.TRANSPARENT) {
            updateStatusBarColorForHistorySync();
        }
        mScrimStatusBarColor = color;
    }

    /** Implements {@link HistorySyncDelegate} */
    @Override
    public void dismissHistorySync(boolean didSignOut, boolean isHistorySyncAccepted) {
        if (mHistorySyncCoordinator != null) {
            mHistorySyncCoordinator.destroy();
            mHistorySyncCoordinator = null;
        }
        if (!mIsLegacyFlow && mDialogModel != null) {
            mModalDialogManagerSupplier
                    .get()
                    .dismissDialog(mDialogModel, DialogDismissalCause.ACTION_ON_DIALOG_COMPLETED);
        }
        mDialogModel = null;

        SigninAndHistorySyncCoordinator.Result flowResult =
                new SigninAndHistorySyncCoordinator.Result(
                        mDidShowSigninStep && !didSignOut, isHistorySyncAccepted);
        onFlowComplete(flowResult);
    }

    /** Implements {@link ActivityResultTracker.ResultListener} */
    @Override
    public void onActivityResult(ActivityResult result, @Nullable Bundle savedInstanceData) {
        if (mConfig == null) {
            if (savedInstanceData == null) {
                throw new IllegalStateException(
                        "mConfig and savedInstanceData shouldn't be both null at this point.");
            }
            mConfig = SigninAndHistorySyncBundleHelper.getBottomSheetConfig(savedInstanceData);
            mDelegateContext =
                    SigninAndHistorySyncBundleHelper.getDelegateContext(
                            savedInstanceData, mDelegate.getDelegateContextFactory());
        }
        assumeNonNull(mProfileSupplier)
                .runSyncOrOnAvailable(
                        profile -> {
                            onProfileAvailable(
                                    profile,
                                    accounts -> {
                                        onAddAccountResult(
                                                result.getResultCode(), result.getData());
                                    });
                        });
    }

    /** Implements {@link ActivityResultTracker.ResultListener} */
    @Override
    public String getRestorationKey() {
        return assertNonNull(mRegisteredActivityKey);
    }

    private void onProfileAvailable(
            Profile profile, Callback<List<AccountInfo>> onAccountAvailable) {
        validateProfile(profile);
        mProfile = profile;
        mSigninManager = assertNonNull(IdentityServicesProvider.get().getSigninManager(profile));
        mIdentityManager = mSigninManager.getIdentityManager();
        if (SigninFeatureMap.isEnabled(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2)) {
            @RefreshTokensLoadingState
            int loadingState = mIdentityManager.getRefreshTokensLoadingState();
            if (loadingState != RefreshTokensLoadingState.IN_PROGRESS) {
                notifyAccountsLoaded(onAccountAvailable, loadingState);
            } else {
                if (mAccountsLoadedObserver != null) {
                    mIdentityManager.removeObserver(mAccountsLoadedObserver);
                }
                mAccountsLoadedObserver = new AccountsLoadedObserver(onAccountAvailable);
                mIdentityManager.addObserver(mAccountsLoadedObserver);
            }
        } else {
            AccountManagerFacadeProvider.getInstance()
                    .getAccounts()
                    .then(
                            accounts -> {
                                mFlowInitialized = true;
                                onAccountAvailable.onResult(accounts);
                            });
        }
    }

    private void notifyAccountsLoaded(
            Callback<List<AccountInfo>> onAccountAvailable, @RefreshTokensLoadingState int state) {
        assert mIdentityManager != null;
        assert state == RefreshTokensLoadingState.SUCCEEDED
                || state == RefreshTokensLoadingState.FAILED;
        mFlowInitialized = true;
        onAccountAvailable.onResult(
                state == RefreshTokensLoadingState.SUCCEEDED
                        ? mIdentityManager.getExtendedAccountInfoForAccountsWithRefreshToken()
                        : List.of());
    }

    private void validateProfile(Profile profile) {
        if (profile.isOffTheRecord()) {
            throw new IllegalStateException(
                    "This sign-in flow should not be initiated with an incognito profile.");
        }
    }

    private void finishLoadingAndSelectSigninFlow(List<AccountInfo> accounts) {
        // The history opt-in screen should be shown after the accounts are loaded to avoid showing
        // additional loading UI after history opt-in screen is shown.
        assumeNonNull(mIdentityManager);
        if (mIdentityManager.hasPrimaryAccount()) {
            maybeShowHistoryOptInDialog();
            return;
        }

        if (mConfig.withAccountSigninMode == WithAccountSigninMode.SEAMLESS_SIGNIN) {
            CoreAccountId accountId = assertNonNull(mConfig.selectedCoreAccountId);
            if (mIdentityManager.findExtendedAccountInfoByAccountId(accountId) == null) {
                // Account disappeared between the trigger of the sign-in promo and the start of the
                // sign-in bottom sheet.
                onFlowComplete(SigninAndHistorySyncCoordinator.Result.aborted());
                return;
            }
        }

        if (!accounts.isEmpty()) {
            showSigninBottomSheet();
            SigninMetricsUtils.logSigninStarted(mSigninAccessPoint);
            if (mPendingAddedAccountEmail != null) {
                notifyAccountAdded(mPendingAddedAccountEmail);
                mPendingAddedAccountEmail = null;
            }
            return;
        }

        switch (mConfig.noAccountSigninMode) {
            case NoAccountSigninMode.BOTTOM_SHEET:
                if (!assertNonNull(mSigninManager).canAddAccount()) {
                    // The only action of the sheet would be to add an account, which the device
                    // doesn't allow. Tell the user instead of showing the sheet. A failed account
                    // fetch counts as no accounts here, because the alternative is that dead end.
                    SigninUtils.showCantAddAccountToast(mActivity);
                    onFlowComplete(SigninAndHistorySyncCoordinator.Result.aborted());
                    return;
                }
                showSigninBottomSheet();
                SigninMetricsUtils.logSigninStarted(mSigninAccessPoint);
                break;
            case NoAccountSigninMode.NO_SIGNIN:
                // TODO(crbug.com/41493768): Implement the error state UI.
                onFlowComplete(SigninAndHistorySyncCoordinator.Result.aborted());
                break;
        }
    }

    private void showSigninBottomSheet() {
        assertNonNull(mProfile);
        assertNonNull(mSigninManager);
        @AccountPickerLaunchMode int accountPickerMode = AccountPickerLaunchMode.DEFAULT;
        switch (mConfig.withAccountSigninMode) {
            case WithAccountSigninMode.DEFAULT_ACCOUNT_BOTTOM_SHEET:
                accountPickerMode = AccountPickerLaunchMode.DEFAULT;
                break;
            case WithAccountSigninMode.CHOOSE_ACCOUNT_BOTTOM_SHEET:
                accountPickerMode = AccountPickerLaunchMode.CHOOSE_ACCOUNT;
                break;
        }

        AccountPreviewDataService accountPreviewDataService =
                IdentityServicesProvider.get().getAccountPreviewDataService(mProfile);

        mSigninBottomSheetCoordinator =
                new SigninBottomSheetCoordinator(this, mDelegate.getSigninFlowVariant());
        // show() is separate to ensure this instance is assigned before any synchronous callbacks
        // run.
        mSigninBottomSheetCoordinator.show(
                mWindowAndroid,
                mActivity,
                mModalDialogManagerSupplier.get(),
                mBottomSheetControllerSupplier.get(),
                mDeviceLockActivityLauncher,
                mSigninManager,
                SigninPreferencesManager.getInstance(mProfile),
                accountPreviewDataService,
                mConfig.bottomSheetStrings,
                accountPickerMode,
                mConfig.withAccountSigninMode == WithAccountSigninMode.SEAMLESS_SIGNIN,
                mSigninAccessPoint,
                mConfig.selectedCoreAccountId);
        mDidShowSigninStep = true;
    }

    private void maybeShowHistoryOptInDialog() {
        assert mProfile != null;
        if (!SigninAndHistorySyncCoordinator.shouldShowHistorySync(
                mProfile, mConfig.historyOptInMode)) {
            HistorySyncHelper historySyncHelper = HistorySyncHelper.getForProfile(mProfile);
            historySyncHelper.recordHistorySyncNotShown(mSigninAccessPoint);
            // TODO(crbug.com/376469696): Differentiate the failure & completion case here.
            onFlowComplete(new SigninAndHistorySyncCoordinator.Result(mDidShowSigninStep, false));
            return;
        }

        mDialogModel =
                new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                        .with(ModalDialogProperties.CANCEL_ON_TOUCH_OUTSIDE, false)
                        .with(
                                ModalDialogProperties.DIALOG_STYLES,
                                ModalDialogProperties.DialogStyles.DIALOG_WHEN_LARGE)
                        .with(
                                ModalDialogProperties.CONTROLLER,
                                new ModalDialogProperties.Controller() {
                                    // Button interactions are implemented as HistorySyncProperties.
                                    @Override
                                    public void onClick(
                                            PropertyModel model, @ButtonType int buttonType) {}

                                    @Override
                                    public void onDismiss(
                                            PropertyModel model,
                                            @DialogDismissalCause int dismissalCause) {
                                        if (mHistorySyncCoordinator != null) {
                                            mHistorySyncCoordinator.declineAndDismiss();
                                        } else if (mIsLegacyFlow) {
                                            // TODO(crbug.com/453930445): onFlowComplete can be
                                            // called twice. Remove after seamless sign-in launch.
                                            onFlowComplete(
                                                    SigninAndHistorySyncCoordinator.Result
                                                            .aborted());
                                        }
                                    }
                                })
                        .with(
                                ModalDialogProperties.APP_MODAL_DIALOG_BACK_PRESS_HANDLER,
                                new OnBackPressedCallback(/* enabled= */ true) {
                                    @Override
                                    public void handleOnBackPressed() {
                                        if (mHistorySyncCoordinator != null) {
                                            mHistorySyncCoordinator.declineAndDismiss();
                                        } else if (mIsLegacyFlow) {
                                            // TODO(crbug.com/453930445): onFlowComplete is
                                            // needlessly called twice, remove after seamless
                                            // sign-in launch.
                                            onFlowComplete(
                                                    SigninAndHistorySyncCoordinator.Result
                                                            .aborted());
                                        }
                                    }
                                })
                        .build();

        createHistorySyncCoordinator(mProfile);
        showDialogContentView();

        // Updating the status bar color for the history sync view in case animations are disabled
        // and the dialog model is created after the scrim animation finishes.
        if (mScrimStatusBarColor == Color.TRANSPARENT) {
            updateStatusBarColorForHistorySync();
        }
    }

    private void createHistorySyncCoordinator(Profile profile) {
        assert mHistorySyncCoordinator == null;
        boolean shouldSignOutOnDecline =
                mDidShowSigninStep
                        && mConfig.historyOptInMode == HistorySyncConfig.OptInMode.REQUIRED;
        boolean showEmailInFooter =
                !mDidShowSigninStep || mSigninAccessPoint == SigninAccessPoint.RECENT_TABS;
        mHistorySyncCoordinator =
                new HistorySyncCoordinator(
                        mActivity,
                        this,
                        profile,
                        mConfig.historySyncConfig,
                        mSigninAccessPoint,
                        showEmailInFooter,
                        shouldSignOutOnDecline,
                        /* isFre= */ false,
                        null);
        assert mDialogModel != null;
        mHistorySyncCoordinator.maybeRecreateView();
    }

    void showDialogContentView() {
        assumeNonNull(mHistorySyncCoordinator);
        View view = mHistorySyncCoordinator.getView();
        assumeNonNull(view);
        view.setBackgroundColor(getHistorySyncBackgroundColor());
        assumeNonNull(mDialogModel);
        mDialogModel.set(ModalDialogProperties.CUSTOM_VIEW, view);

        mModalDialogManagerSupplier
                .get()
                .showDialog(
                        mDialogModel,
                        ModalDialogManager.ModalDialogType.APP,
                        ModalDialogManager.ModalDialogPriority.VERY_HIGH);
    }

    private void onFlowComplete(SigninAndHistorySyncCoordinator.Result result) {
        if (mConfig.shouldShowSigninSnackbar) {
            SigninSnackbarController.showUndoSnackbarIfNeeded(
                    mActivity,
                    assertNonNull(mProfile),
                    mSnackbarManagerSupplier == null ? null : mSnackbarManagerSupplier.get(),
                    this,
                    result);
        }
        if (!mIsLegacyFlow) {
            resetSigninFlow();
        }
        mDelegate.onFlowComplete(result);
    }

    private @ColorInt int getHistorySyncBackgroundColor() {
        return SemanticColorUtils.getDefaultBgColor(mActivity);
    }

    private void updateStatusBarColorForHistorySync() {
        if (mActivityDelegate == null) {
            return;
        }
        if (mActivityDelegate.isHistorySyncShownFullScreen()) {
            mActivityDelegate.setStatusBarColor(getHistorySyncBackgroundColor());
        }
    }

    private void notifyAccountAdded(String accountEmail) {
        if (!mIsLegacyFlow && mSigninBottomSheetCoordinator == null) {
            showSigninBottomSheet();
        }

        if (mSigninBottomSheetCoordinator != null) {
            mSigninBottomSheetCoordinator.onAccountAdded(accountEmail);
        }
    }

    // Suppressing nullaway as it's similar to destroy method
    // See
    // https://chromium.googlesource.com/chromium/src/+/HEAD/styleguide/java/nullaway.md#object-construction-and-destruction
    @SuppressWarnings("NullAway")
    private void resetSigninFlow() {
        mConfig = null;
        mPendingAddedAccountEmail = null;
        mDidShowSigninStep = false;

        assert mAccountsLoadedObserver == null;
        assert mDialogModel == null;
        assert mSigninBottomSheetCoordinator == null;
        assert mHistorySyncCoordinator == null;
    }

    private class AccountsLoadedObserver implements IdentityManager.Observer {
        private final Callback<List<AccountInfo>> mOnRefreshTokensLoaded;

        AccountsLoadedObserver(Callback<List<AccountInfo>> onRefreshTokensLoaded) {
            mOnRefreshTokensLoaded = onRefreshTokensLoaded;
        }

        /** Implements {@link IdentityManager.Observer}. */
        @Override
        public void onRefreshTokensLoaded(@RefreshTokensLoadingState int state) {
            assert SigninFeatureMap.isEnabled(
                    SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2);
            assert mIdentityManager != null;
            mIdentityManager.removeObserver(this);
            mAccountsLoadedObserver = null;
            notifyAccountsLoaded(mOnRefreshTokensLoaded, state);
        }
    }
}
