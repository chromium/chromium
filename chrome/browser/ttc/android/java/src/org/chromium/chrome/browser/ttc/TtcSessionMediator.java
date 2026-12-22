// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.Manifest;
import android.app.Activity;
import android.content.Context;
import android.content.pm.PackageManager;
import android.os.Handler;
import android.view.View;

import androidx.annotation.StringRes;

import org.chromium.base.Callback;
import org.chromium.base.ThreadUtils;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher.ActivityState;
import org.chromium.chrome.browser.lifecycle.StartStopWithNativeObserver;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarPrefs;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.NoAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.WithAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerBottomSheetStrings;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncConfig;
import org.chromium.components.browser_ui.settings.SettingsNavigation.SettingsFragment;
import org.chromium.components.browser_ui.util.CustomTabLauncher;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.function.Function;

/**
 * Runs TTC sessions for one activity and keeps the session pill's {@link PropertyModel} in sync
 * with the {@link TtcKeyedService}: follows the active profile, starts and ends sessions (sending a
 * signed-out user to sign in, showing the first run dialog and asking for the microphone permission
 * first), and mirrors the service's state into the model and into the window's {@link
 * TtcEntryPoint}.
 *
 * <p>The session belongs to the profile and is shared by every window. This mediator reports its
 * window's visibility to the profile's {@link TtcSessionWindowTracker}, which ends the session once
 * no window is visible, rather than ending it when this window alone stops.
 */
@NullMarked
class TtcSessionMediator
        implements TtcKeyedService.Observer,
                StartStopWithNativeObserver,
                TtcShortcutHandler.Delegate {
    /**
     * How long the pill keeps showing an error after the session ends. The native side ends the
     * session as soon as it reports an error, so without this the error would never be seen.
     */
    static final long ERROR_DISPLAY_MS = 3000;

    /** How long the captions stay up once nobody is speaking, e.g. after the model's reply. */
    static final long CAPTIONS_LINGER_MS = 8000;

    // TODO(crbug.com/588446594): Link to TTC's own help article once there is one.
    static final String FRE_LEARN_MORE_URL = "https://example.com";

    private final PropertyModel mModel;
    private final WindowAndroid mWindowAndroid;
    private final MonotonicObservableSupplier<Profile> mProfileSupplier;
    private final ActivityLifecycleDispatcher mLifecycleDispatcher;
    // The window's toolbar entry point, kept in sync with the session.
    private final TtcEntryPoint mEntryPoint;
    // Opens the page the first run dialog's "Learn more" link points to.
    private final CustomTabLauncher mCustomTabLauncher;
    // Shows sign-in to a user who starts a session while signed out.
    private final BottomSheetSigninAndHistorySyncCoordinator mSigninCoordinator;
    private final Callback<Profile> mProfileObserver = this::onProfileAvailable;
    private final Handler mHandler = ThreadUtils.getUiThreadHandler();
    private final Runnable mHideAfterErrorTask = this::hideAfterError;
    private final Runnable mClearTranscriptsTask = this::clearTranscripts;
    // The voice plate's debug-only "Save trace" button.
    private final View.OnClickListener mSaveTraceClickListener = this::onSaveTraceClicked;

    // The current profile, or null until one is available, after destroy(), or after its service
    // shut down.
    private @Nullable Profile mProfile;

    // Observes whether TTC is pinned to the toolbar, for the current profile, while sessions can
    // run.
    private @Nullable PrefChangeRegistrar mPinnedToToolbarRegistrar;

    // The service for the current profile, or null when no session can run against it (the
    // feature is off, or the profile has no service / isn't enabled for it).
    private @Nullable TtcKeyedService mService;

    // Whether the sign-in flow is running. It can't be started again until it completes.
    private boolean mSigninFlowActive;

    // Whether the pill is showing an error and should stay visible until the hide task runs,
    // even if the session has already ended.
    private boolean mShowingError;

    // The first run dialog while it is showing, so it can be dismissed if the service goes away
    // or a session starts from another window.
    private @Nullable PropertyModel mFreDialog;

    // Follows the captions pref of the current profile while sessions can run.
    private @Nullable PrefChangeRegistrar mCaptionsPrefRegistrar;

    // Handles TTC's keyboard shortcuts in this window while sessions can run.
    private @Nullable TtcShortcutHandler mShortcutHandler;

    // Whether the hold to speak shortcut unmuted the live session's microphone, so releasing it
    // mutes the microphone again.
    private boolean mHoldingToSpeak;

    /**
     * @param model The pill's model; {@link TtcSessionProperties#VISIBLE} is false until a session
     *     starts.
     * @param windowAndroid The activity's window, used for the first run dialog and the microphone
     *     permission.
     * @param profileSupplier Supplies the profile sessions run against.
     * @param lifecycleDispatcher Used to report this window's visibility to the profile's {@link
     *     TtcSessionWindowTracker}, which ends the session once no window is visible, since
     *     microphone capture can't continue in the background.
     * @param entryPoint The window's toolbar entry point, which this publishes the session state to
     *     and takes clicks from. Whether the toolbar shows it is up to the toolbar.
     * @param customTabLauncher Opens the page the first run dialog's "Learn more" link points to.
     * @param signinCoordinatorFactory Creates the coordinator of the sign-in flow for a user who
     *     starts a session while signed out, given the flow's delegate.
     */
    TtcSessionMediator(
            PropertyModel model,
            WindowAndroid windowAndroid,
            MonotonicObservableSupplier<Profile> profileSupplier,
            ActivityLifecycleDispatcher lifecycleDispatcher,
            TtcEntryPoint entryPoint,
            CustomTabLauncher customTabLauncher,
            Function<
                            BottomSheetSigninAndHistorySyncCoordinator.Delegate,
                            BottomSheetSigninAndHistorySyncCoordinator>
                    signinCoordinatorFactory) {
        mModel = model;
        mWindowAndroid = windowAndroid;
        mProfileSupplier = profileSupplier;
        mLifecycleDispatcher = lifecycleDispatcher;
        mEntryPoint = entryPoint;
        mCustomTabLauncher = customTabLauncher;
        mSigninCoordinator =
                signinCoordinatorFactory.apply(
                        new BottomSheetSigninAndHistorySyncCoordinator.Delegate() {
                            @Override
                            public void onFlowComplete(
                                    SigninAndHistorySyncCoordinator.Result result) {
                                mSigninFlowActive = false;
                                // Carry on with starting the session. Not if one started
                                // meanwhile, e.g. from another window: toggling would end it.
                                if (result.hasSignedIn
                                        && mService != null
                                        && !mService.isSessionActive()) {
                                    toggleSession();
                                }
                            }
                        });
        // Tapping the pill, or the voice plate's menu item, ends the session.
        // TtcKeyedService#endSession() is a no-op when no session is active.
        mModel.set(
                TtcSessionProperties.ON_CLICK_LISTENER,
                v -> {
                    if (mService != null) mService.endSession();
                });
        // The voice plate's pause button. The model follows once the native side reports the
        // change, see onMicMutedChanged().
        mModel.set(
                TtcSessionProperties.ON_PAUSE_CLICK_LISTENER,
                v -> {
                    if (mService == null) return;
                    mService.setMicMuted(!mModel.get(TtcSessionProperties.MIC_MUTED));
                });
        // The voice plate's "Captions" switch. The switch follows once the pref changes, see
        // updateCaptionsEnabled().
        mModel.set(
                TtcSessionProperties.ON_CAPTIONS_CLICK_LISTENER,
                v -> {
                    if (mService == null) return;
                    PrefService prefs = getPrefs();
                    prefs.setBoolean(
                            Pref.TTC_CAPTIONS_ENABLED,
                            !prefs.getBoolean(Pref.TTC_CAPTIONS_ENABLED));
                });
        // There's no toggle: TTC is pinned by choosing it as the toolbar shortcut, in the settings
        // this opens. Follows the choice, including while this window is open, while sessions can
        // run, see onProfileAvailable().
        // Both menu items below open settings. Unless settings open in a tab (SettingsInTab), they
        // open as a SettingsActivity over this window, which stops it, so the window tracker ends
        // the session unless another browser window is visible.
        // TODO(crbug.com/596140652): Keep the session alive while Chrome's settings show.
        mModel.set(
                TtcSessionProperties.ON_PIN_TO_TOOLBAR_CLICK_LISTENER,
                v ->
                        SettingsNavigationFactory.createSettingsNavigation()
                                .startSettings(v.getContext(), SettingsFragment.ADAPTIVE_TOOLBAR));
        mModel.set(
                TtcSessionProperties.ON_SETTINGS_CLICK_LISTENER,
                v ->
                        SettingsNavigationFactory.createSettingsNavigation()
                                .startSettings(v.getContext(), SettingsFragment.TTC));
        // Before observing the profile, so that the entry point's observers hear about the button
        // once, when the service state is known.
        mEntryPoint.setToggleHandler(this::toggleSession);
        mLifecycleDispatcher.register(this);
        mProfileSupplier.addSyncObserverAndCallIfNonNull(mProfileObserver);
    }

    void destroy() {
        mEntryPoint.setToggleHandler(null);
        mLifecycleDispatcher.unregister(this);
        mProfileSupplier.removeObserver(mProfileObserver);
        mSigninCoordinator.destroy();
        // Only ends the session if no other window is still showing it.
        detachFromService();
        mProfile = null;
    }

    private void updatePinnedToToolbar() {
        mModel.set(
                TtcSessionProperties.PINNED_TO_TOOLBAR,
                mProfile != null && TtcToolbarUtils.isPinnedToToolbar(mProfile));
    }

    /**
     * Ends the session if one is active, otherwise starts one. A signed-out user is sent to sign in
     * first. Then this shows the first run dialog if the user hasn't completed it yet, and asks for
     * the microphone permission if it hasn't been granted.
     */
    void toggleSession() {
        if (mService == null) return;
        if (mService.isSessionActive()) {
            mService.endSession();
            return;
        }
        if (!isSignedIn()) {
            startSignin();
            return;
        }
        if (needsFre()) {
            showFreDialog();
            return;
        }
        startSessionWithPermission();
    }

    /** Whether the profile has an account. A session can't start without one. */
    private boolean isSignedIn() {
        IdentityManager identityManager =
                IdentityServicesProvider.get().getIdentityManager(assumeNonNull(mProfile));
        return identityManager != null && identityManager.hasPrimaryAccount();
    }

    /**
     * Shows the sign-in bottom sheet, unless it is showing already. Once the user has signed in,
     * starting the session carries on.
     */
    private void startSignin() {
        // The shortcut can come again while the flow runs, and the flow can't be started twice.
        // TODO(crbug.com/516671304): Ask the sign-in code whether a flow is running, once it can
        // tell, instead of keeping this flag.
        if (mSigninFlowActive) return;
        // If sign-in isn't allowed, the flow only shows an error and doesn't report completion.
        SigninManager signinManager =
                IdentityServicesProvider.get().getSigninManager(assumeNonNull(mProfile));
        mSigninFlowActive = signinManager != null && signinManager.isSigninAllowed();
        Context context = assumeNonNull(mWindowAndroid.getContext().get());
        AccountPickerBottomSheetStrings strings =
                new AccountPickerBottomSheetStrings.Builder(
                                context.getString(
                                        R.string.signin_account_picker_bottom_sheet_title))
                        .build();
        BottomSheetSigninAndHistorySyncConfig config =
                new BottomSheetSigninAndHistorySyncConfig.Builder(
                                strings,
                                NoAccountSigninMode.BOTTOM_SHEET,
                                WithAccountSigninMode.DEFAULT_ACCOUNT_BOTTOM_SHEET,
                                HistorySyncConfig.OptInMode.NONE,
                                context.getString(R.string.history_sync_title),
                                context.getString(R.string.history_sync_subtitle))
                        .build();
        mSigninCoordinator.startSigninFlow(config);
    }

    /**
     * Whether the first run dialog must be shown before a session can start: the FRE is enabled and
     * the user hasn't completed it yet.
     */
    private boolean needsFre() {
        PrefService prefs = getPrefs();
        if (!ChromeFeatureList.isEnabled(ChromeFeatureList.TTC_FRE)) {
            // TODO(crbug.com/575529047): for testing only. Until there is a settings UI to reset
            // the FRE, starting TTC with the FRE disabled resets the pref so that the dialog shows
            // again once the FRE is re-enabled.
            prefs.clearPref(Pref.TTC_FRE_COMPLETED);
            return false;
        }
        return !prefs.getBoolean(Pref.TTC_FRE_COMPLETED);
    }

    private void showFreDialog() {
        if (mFreDialog != null) return;
        // Every Chrome activity has a dialog manager, and the activity (the window's context) is
        // alive while this mediator is, since the coordinator is destroyed with it.
        ModalDialogManager modalDialogManager =
                assumeNonNull(mWindowAndroid.getModalDialogManager());
        Context context = assumeNonNull(mWindowAndroid.getContext().get());
        mFreDialog =
                TtcFreDialog.show(
                        modalDialogManager,
                        context,
                        () -> mCustomTabLauncher.openUrlInCct(context, FRE_LEARN_MORE_URL),
                        this::onFreDialogDismissed);
    }

    private void onFreDialogDismissed(boolean accepted) {
        mFreDialog = null;
        // The dialog is asynchronous. detachFromService() dismisses it if the service goes away,
        // but check anyway so that the FRE is only marked completed for a profile that can use it.
        if (!accepted || mService == null) return;
        getPrefs().setBoolean(Pref.TTC_FRE_COMPLETED, true);
        startSessionWithPermission();
    }

    /**
     * Dismisses the first run dialog if it is showing; {@link #onFreDialogDismissed} sees false.
     */
    private void dismissFreDialog() {
        if (mFreDialog == null) return;
        ModalDialogManager modalDialogManager = mWindowAndroid.getModalDialogManager();
        if (modalDialogManager != null) {
            modalDialogManager.dismissDialog(mFreDialog, DialogDismissalCause.DISMISSED_BY_NATIVE);
        }
        mFreDialog = null;
    }

    /** Returns the current profile's prefs. Only valid while {@link #mService} is non-null. */
    private PrefService getPrefs() {
        // mService is only ever set for a profile that has been supplied to onProfileAvailable().
        assert mProfile != null;
        return UserPrefs.get(mProfile);
    }

    /**
     * Starts a session, prompting for the microphone permission first if it hasn't been granted.
     */
    private void startSessionWithPermission() {
        if (mWindowAndroid.hasPermission(Manifest.permission.RECORD_AUDIO)) {
            startSession();
            return;
        }
        mWindowAndroid.requestPermissions(
                new String[] {Manifest.permission.RECORD_AUDIO},
                (permissions, grantResults) -> {
                    if (grantResults.length > 0
                            && grantResults[0] == PackageManager.PERMISSION_GRANTED) {
                        startSession();
                    }
                });
    }

    // TtcShortcutHandler.Delegate:

    @Override
    public void onKeyboardShortcut() {
        toggleSession();
    }

    /**
     * Push to talk: pressing the shortcut unmutes the live session's microphone right away, and
     * releasing it mutes the microphone right away. Unlike on desktop, there is no hold threshold,
     * so even a brief press unmutes and then mutes the microphone. The shortcut never starts or
     * ends a session, and does nothing unless the session is live.
     */
    @Override
    public void onHoldToSpeakStarted() {
        if (mService == null || mService.getSessionLifecycle() != SessionLifecycle.LIVE) return;
        mHoldingToSpeak = true;
        mService.setMicMuted(false);
    }

    @Override
    public void onHoldToSpeakEnded() {
        if (!mHoldingToSpeak) return;
        mHoldingToSpeak = false;
        // Muting is a no-op if the session ended or stopped being live while the shortcut was held.
        // If the window loses focus while the shortcut is held, the release is reported right away
        // (see TtcShortcutHandlerAndroid::StartHolding()), so the microphone doesn't stay on.
        if (mService != null) mService.setMicMuted(true);
    }

    // StartStopWithNativeObserver:

    @Override
    public void onStartWithNative() {
        if (mService != null) mService.getWindowTracker().addVisibleWindow(mWindowAndroid);
    }

    @Override
    public void onStopWithNative() {
        // Only ends the session if no other window is still showing it. An activity that is being
        // recreated stops before its replacement starts, so the tracker waits for the replacement.
        if (mService == null) return;
        Activity activity = mWindowAndroid.getActivity().get();
        boolean recreating = activity != null && activity.isChangingConfigurations();
        mService.getWindowTracker().removeVisibleWindow(mWindowAndroid, recreating);
    }

    // TtcKeyedService.Observer:

    @Override
    public void onServiceStateChanged(@ServiceState int state) {
        boolean active = state == ServiceState.SESSION_ACTIVE;
        updateEntryPoint(active);
        // The captions show one session's exchanges.
        clearTranscripts();
        if (active) {
            // Each window can show its own first run dialog. A session normally starts only
            // after one of them is accepted, so this window's dialog is no longer needed.
            dismissFreDialog();
            clearError();
            mModel.set(TtcSessionProperties.STATUS_TEXT_RES_ID, getSessionStatusTextResId());
            mModel.set(TtcSessionProperties.AUDIO_LEVEL, 0f);
            // Read from the native session, so that a window that starts showing a session that's
            // already muted shows it as muted.
            mModel.set(TtcSessionProperties.MIC_MUTED, mService != null && mService.isMicMuted());
            mModel.set(
                    TtcSessionProperties.PAUSE_ENABLED,
                    mService != null && mService.getSessionLifecycle() == SessionLifecycle.LIVE);
            mModel.set(
                    TtcSessionProperties.ON_SAVE_TRACE_CLICK_LISTENER,
                    mService != null && mService.canSaveDebugTrace()
                            ? mSaveTraceClickListener
                            : null);
        } else {
            mModel.set(TtcSessionProperties.MIC_MUTED, false);
            mModel.set(TtcSessionProperties.PAUSE_ENABLED, false);
            mModel.set(TtcSessionProperties.ON_SAVE_TRACE_CLICK_LISTENER, null);
            // Leave the error on screen; hideAfterError() hides the pill.
            if (mShowingError) return;
        }
        mModel.set(
                TtcSessionProperties.VISIBLE,
                active && mService != null && mService.shouldShowSessionUi(mWindowAndroid));
        updateWaveformMode();
    }

    @Override
    public void onSessionUiWindowChanged() {
        if (mService == null || !mService.isSessionActive()) return;
        mModel.set(TtcSessionProperties.VISIBLE, mService.shouldShowSessionUi(mWindowAndroid));
        updateWaveformMode();
    }

    @Override
    public void onSessionLifecycleChanged(@SessionLifecycle int lifecycle) {
        // Muting is a no-op until the session is live.
        mModel.set(TtcSessionProperties.PAUSE_ENABLED, lifecycle == SessionLifecycle.LIVE);
        updateWaveformMode();
        // FINISHED is reported just before SESSION_INACTIVE hides the pill; keep the current text
        // (or error) until then rather than flashing "connecting".
        if (mShowingError || lifecycle == SessionLifecycle.FINISHED) return;
        mModel.set(TtcSessionProperties.STATUS_TEXT_RES_ID, getStatusTextResId(lifecycle));
    }

    @Override
    public void onMicMutedChanged(boolean muted) {
        mModel.set(TtcSessionProperties.MIC_MUTED, muted);
        updateWaveformMode();
    }

    @Override
    public void onAudioLevelChanged(float level) {
        mModel.set(TtcSessionProperties.AUDIO_LEVEL, Math.max(0f, Math.min(1f, level)));
    }

    @Override
    public void onTranscriptionsUpdated(String userTranscript, String modelTranscript) {
        if (mService == null || !mService.isSessionActive()) return;
        mModel.set(TtcSessionProperties.USER_TRANSCRIPT, userTranscript);
        mModel.set(TtcSessionProperties.MODEL_TRANSCRIPT, modelTranscript);
        if (mService.getSpeaker() == Speaker.IDLE) {
            scheduleClearTranscripts();
        } else {
            mHandler.removeCallbacks(mClearTranscriptsTask);
        }
    }

    @Override
    public void onSpeakerChanged(@Speaker int speaker) {
        // The captions stay up while anyone speaks, and for a while after, e.g. after the model's
        // reply. The next exchange replaces them.
        if (speaker == Speaker.IDLE) {
            scheduleClearTranscripts();
        } else {
            mHandler.removeCallbacks(mClearTranscriptsTask);
        }
    }

    @Override
    public void onServiceShutdown() {
        // The profile is being destroyed. Let go of it now, while its prefs still exist, so that
        // this mediator doesn't use it afterwards. The window stops offering TTC.
        detachFromService();
        mProfile = null;
        mModel.set(TtcSessionProperties.VISIBLE, false);
        updateEntryPoint(false);
    }

    @Override
    public void onError(int errorCode) {
        mShowingError = true;
        updateWaveformMode();
        mModel.set(TtcSessionProperties.STATUS_TEXT_RES_ID, R.string.ttc_session_error);
        mModel.set(TtcSessionProperties.AUDIO_LEVEL, 0f);
        mHandler.removeCallbacks(mHideAfterErrorTask);
        mHandler.postDelayed(mHideAfterErrorTask, ERROR_DISPLAY_MS);
    }

    private void onProfileAvailable(Profile profile) {
        mProfile = profile;
        TtcKeyedService service = TtcSessionCoordinator.getServiceIfAvailable(profile);
        if (service != mService) {
            // This window stops hosting the previous profile's session. That only ends the session
            // if no other window is still showing it.
            detachFromService();
            mService = service;
            if (mService == null) {
                mModel.set(TtcSessionProperties.VISIBLE, false);
                updateEntryPoint(false);
            } else {
                mShortcutHandler = new TtcShortcutHandler(mWindowAndroid, profile, this);
                mPinnedToToolbarRegistrar =
                        AdaptiveToolbarPrefs.observe(profile, this::updatePinnedToToolbar);
                updatePinnedToToolbar();
                mCaptionsPrefRegistrar = getPrefs().createPrefChangeRegistrar();
                mCaptionsPrefRegistrar.addObserver(
                        Pref.TTC_CAPTIONS_ENABLED, this::updateCaptionsEnabled);
                updateCaptionsEnabled();
                mService.addObserver(this);
                onServiceStateChanged(
                        mService.isSessionActive()
                                ? ServiceState.SESSION_ACTIVE
                                : ServiceState.SESSION_INACTIVE);
                // The window may have started before the profile was available.
                if (isActivityVisible()) {
                    mService.getWindowTracker().addVisibleWindow(mWindowAndroid);
                }
            }
        }
        // This window's native side is up, so no profile's session needs to wait for it any longer,
        // whether it hosts this profile's session (above), is incognito and never will, or belongs
        // to another profile.
        Activity activity = mWindowAndroid.getActivity().get();
        if (activity != null) TtcSessionWindowTracker.onWindowReady(activity);
    }

    /**
     * Stops observing the current service and its profile's prefs, and removes this window from the
     * service's {@link TtcSessionWindowTracker}, which ends the session if no other window is still
     * showing it.
     */
    private void detachFromService() {
        clearError();
        // A pending first run dialog is for the old profile's service.
        dismissFreDialog();
        // Destroying the shortcut handler drops the shortcut's release, so end any hold now.
        // Otherwise a session that outlives this window, e.g. across activity recreation, would
        // keep its microphone unmuted.
        onHoldToSpeakEnded();
        if (mShortcutHandler != null) {
            mShortcutHandler.destroy();
            mShortcutHandler = null;
        }
        if (mCaptionsPrefRegistrar != null) {
            mCaptionsPrefRegistrar.destroy();
            mCaptionsPrefRegistrar = null;
        }
        mModel.set(TtcSessionProperties.CAPTIONS_ENABLED, false);
        if (mPinnedToToolbarRegistrar != null) {
            mPinnedToToolbarRegistrar.destroy();
            mPinnedToToolbarRegistrar = null;
        }
        mModel.set(TtcSessionProperties.PINNED_TO_TOOLBAR, false);
        clearTranscripts();
        if (mService == null) return;
        mService.getWindowTracker().removeVisibleWindow(mWindowAndroid);
        mService.removeObserver(this);
        mService = null;
    }

    /** Shows the toolbar button while sessions can run, and highlights it during a session. */
    private void updateEntryPoint(boolean sessionActive) {
        mEntryPoint.setState(mService != null, sessionActive);
    }

    private void startSession() {
        // Reached from the asynchronous first run and permission prompts; by the time they resolve
        // the mediator may have been destroyed (mService is null) or the activity stopped, in which
        // case a session would run with no UI and nothing to end it.
        if (mService == null || mService.isSessionActive() || !isActivityVisible()) return;
        mService.startSession();
    }

    /**
     * Whether the activity is on screen. A paused activity is still visible, e.g. an unfocused
     * window in multi-window mode or a window behind the microphone permission dialog.
     */
    private boolean isActivityVisible() {
        @ActivityState int state = mLifecycleDispatcher.getCurrentActivityState();
        return state == ActivityState.STARTED_WITH_NATIVE
                || state == ActivityState.RESUMED_WITH_NATIVE
                || state == ActivityState.PAUSED_WITH_NATIVE;
    }

    private void onSaveTraceClicked(View view) {
        if (mService != null) mService.saveDebugTrace();
    }

    private void hideAfterError() {
        assert mService == null || !mService.isSessionActive();
        mShowingError = false;
        mModel.set(TtcSessionProperties.VISIBLE, false);
    }

    /**
     * Returns the status to show for the active session. Read from the native session rather than
     * tracked per window, so that every window agrees, including one that started showing the
     * session after it went live.
     */
    private @StringRes int getSessionStatusTextResId() {
        return getStatusTextResId(
                mService != null ? mService.getSessionLifecycle() : SessionLifecycle.FINISHED);
    }

    private static @StringRes int getStatusTextResId(@SessionLifecycle int lifecycle) {
        return lifecycle == SessionLifecycle.LIVE
                ? R.string.ttc_session_listening
                : R.string.ttc_session_connecting;
    }

    private void updateCaptionsEnabled() {
        mModel.set(
                TtcSessionProperties.CAPTIONS_ENABLED,
                getPrefs().getBoolean(Pref.TTC_CAPTIONS_ENABLED));
    }

    private void scheduleClearTranscripts() {
        mHandler.removeCallbacks(mClearTranscriptsTask);
        mHandler.postDelayed(mClearTranscriptsTask, CAPTIONS_LINGER_MS);
    }

    private void clearTranscripts() {
        mHandler.removeCallbacks(mClearTranscriptsTask);
        mModel.set(TtcSessionProperties.USER_TRANSCRIPT, "");
        mModel.set(TtcSessionProperties.MODEL_TRANSCRIPT, "");
    }

    private void clearError() {
        if (!mShowingError) return;
        mShowingError = false;
        mHandler.removeCallbacks(mHideAfterErrorTask);
        updateWaveformMode();
    }

    /**
     * Shows bars that follow the microphone while the session is listening: shown, live, unmuted
     * and not showing an error. This includes while the model speaks, as on desktop. Resting dots
     * otherwise. The lifecycle is read from the native session, so that a window that starts
     * showing a session shows its current state.
     */
    private void updateWaveformMode() {
        boolean listening =
                mModel.get(TtcSessionProperties.VISIBLE)
                        && !mShowingError
                        && !mModel.get(TtcSessionProperties.MIC_MUTED)
                        && mService != null
                        && mService.getSessionLifecycle() == SessionLifecycle.LIVE;
        mModel.set(
                TtcSessionProperties.WAVEFORM_MODE,
                listening ? TtcWaveformView.Mode.ACTIVE : TtcWaveformView.Mode.IDLE);
    }
}
