// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.Manifest;
import android.app.Activity;
import android.content.Context;
import android.content.pm.PackageManager;
import android.text.Spanned;
import android.text.method.LinkMovementMethod;
import android.view.ContextThemeWrapper;
import android.view.View;
import android.widget.TextView;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.Spy;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.ApplicationStatus;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher.ActivityState;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarButtonVariant;
import org.chromium.chrome.browser.toolbar.adaptive.AdaptiveToolbarPrefs;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncCoordinator;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.settings.SettingsNavigation.SettingsFragment;
import org.chromium.components.browser_ui.util.CustomTabLauncher;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.permissions.PermissionCallback;
import org.chromium.ui.text.ChromeClickableSpan;

import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.TimeUnit;

/** Unit tests for {@link TtcSessionMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(manifest = Config.NONE)
@EnableFeatures(ChromeFeatureList.TTC)
@DisableFeatures(ChromeFeatureList.TTC_FRE)
public class TtcSessionMediatorTest {
    /** An activity that can be made to look like it is being recreated. */
    public static class TestActivity extends Activity {
        boolean mChangingConfigurations;

        @Override
        public boolean isChangingConfigurations() {
            return mChangingConfigurations;
        }
    }

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private TtcKeyedService mService;
    @Mock private Profile mProfile;
    @Mock private Profile mIncognitoProfile;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private WindowAndroid mOtherWindowAndroid;
    @Mock private ActivityLifecycleDispatcher mLifecycleDispatcher;
    @Mock private ActivityLifecycleDispatcher mOtherLifecycleDispatcher;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private SettingsNavigation mSettingsNavigation;
    @Mock private UserPrefs.Natives mUserPrefsJni;
    @Mock private TtcShortcutHandler.Natives mShortcutHandlerJni;
    @Mock private CustomTabLauncher mCustomTabLauncher;
    @Mock private BottomSheetSigninAndHistorySyncCoordinator mSigninCoordinator;
    @Mock private IdentityManager mIdentityManager;
    @Mock private SigninManager mSigninManager;

    @Spy private PrefService mPrefService = AdaptiveToolbarPrefs.createPrefServiceForTesting();

    private PropertyModel mModel;
    private SettableMonotonicObservableSupplier<Profile> mProfileSupplier;
    private TtcEntryPoint mEntryPoint;
    // The delegate that the mediator of createMediator() gave the sign-in flow.
    private BottomSheetSigninAndHistorySyncCoordinator.Delegate mSigninDelegate;
    // Held here because WindowAndroid only keeps a weak reference to its context.
    private Context mContext;

    @Before
    public void setUp() {
        ResettersForTesting.register(TtcSessionWindowTracker::resetForTesting);
        mModel = new PropertyModel(TtcSessionProperties.ALL_KEYS);
        mProfileSupplier = ObservableSuppliers.createMonotonic();
        mEntryPoint = new TtcEntryPoint();
        when(mService.isEnabled()).thenReturn(true);
        // A session that becomes active starts out connecting, as the native one does.
        when(mService.getSessionLifecycle()).thenReturn(SessionLifecycle.INITIALIZING);
        // Matches the real service, which owns one tracker that ends its session.
        TtcSessionWindowTracker windowTracker =
                new TtcSessionWindowTracker(mService::endSession, () -> {});
        when(mService.getWindowTracker()).thenReturn(windowTracker);
        TtcKeyedServiceFactory.setForTesting(mProfile, mService);
        when(mService.shouldShowSessionUi(any())).thenReturn(true);
        when(mLifecycleDispatcher.getCurrentActivityState())
                .thenReturn(ActivityState.RESUMED_WITH_NATIVE);
        when(mOtherLifecycleDispatcher.getCurrentActivityState())
                .thenReturn(ActivityState.RESUMED_WITH_NATIVE);
        // The FRE dialog inflates a layout, which needs a themed context.
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        for (WindowAndroid window : List.of(mWindowAndroid, mOtherWindowAndroid)) {
            when(window.hasPermission(Manifest.permission.RECORD_AUDIO)).thenReturn(true);
            when(window.getModalDialogManager()).thenReturn(mModalDialogManager);
            when(window.getContext()).thenReturn(new WeakReference<>(mContext));
            when(window.getActivity())
                    .thenReturn(
                            new WeakReference<>(Robolectric.buildActivity(Activity.class).get()));
        }
        UserPrefsJni.setInstanceForTesting(mUserPrefsJni);
        TtcShortcutHandlerJni.setInstanceForTesting(mShortcutHandlerJni);
        when(mShortcutHandlerJni.init(any(), any(), any())).thenReturn(1L);
        when(mUserPrefsJni.get(mProfile)).thenReturn(mPrefService);
        IdentityServicesProvider.setIdentityManagerForTesting(mIdentityManager);
        when(mIdentityManager.hasPrimaryAccount()).thenReturn(true);
        IdentityServicesProvider.setSigninManagerForTesting(mSigninManager);
        when(mSigninManager.isSigninAllowed()).thenReturn(true);
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mIncognitoProfile.isOffTheRecord()).thenReturn(true);
        when(mIncognitoProfile.getOriginalProfile()).thenReturn(mProfile);
    }

    /** Creates a mediator and, unless {@code profileAvailable} is false, supplies the profile. */
    private TtcSessionMediator createMediator(boolean profileAvailable) {
        if (profileAvailable) mProfileSupplier.set(mProfile);
        return new TtcSessionMediator(
                mModel,
                mWindowAndroid,
                mProfileSupplier,
                mLifecycleDispatcher,
                mEntryPoint,
                mCustomTabLauncher,
                delegate -> {
                    mSigninDelegate = delegate;
                    return mSigninCoordinator;
                });
    }

    private TtcSessionMediator createMediator() {
        return createMediator(/* profileAvailable= */ true);
    }

    /**
     * Creates the mediator for a second window on the same profile, sharing {@link #mService}. It
     * has its own model and lifecycle, and its profile is supplied by {@code profileSupplier}.
     */
    private TtcSessionMediator createOtherWindowMediator(
            PropertyModel model, SettableMonotonicObservableSupplier<Profile> profileSupplier) {
        if (profileSupplier.get() == null) profileSupplier.set(mProfile);
        return new TtcSessionMediator(
                model,
                mOtherWindowAndroid,
                profileSupplier,
                mOtherLifecycleDispatcher,
                new TtcEntryPoint(),
                mCustomTabLauncher,
                delegate -> mSigninCoordinator);
    }

    private TtcSessionMediator createOtherWindowMediator(
            SettableMonotonicObservableSupplier<Profile> profileSupplier) {
        return createOtherWindowMediator(
                new PropertyModel(TtcSessionProperties.ALL_KEYS), profileSupplier);
    }

    private TtcSessionMediator createOtherWindowMediator() {
        return createOtherWindowMediator(ObservableSuppliers.createMonotonic());
    }

    /**
     * Simulates the native session moving to {@code lifecycle}: the service starts reporting it and
     * notifies {@code mediators}, i.e. the windows observing it.
     */
    private void setSessionLifecycle(
            @SessionLifecycle int lifecycle, TtcSessionMediator... mediators) {
        when(mService.getSessionLifecycle()).thenReturn(lifecycle);
        for (TtcSessionMediator mediator : mediators) {
            mediator.onSessionLifecycleChanged(lifecycle);
        }
    }

    /** Switches the window whose profile is supplied by {@code profileSupplier} to incognito. */
    private void switchToIncognito(SettableMonotonicObservableSupplier<Profile> profileSupplier) {
        profileSupplier.set(mIncognitoProfile);
    }

    // Profile observation.

    @Test
    public void testObservesServiceOnceProfileAvailable() {
        TtcSessionMediator mediator = createMediator(/* profileAvailable= */ false);
        verify(mService, never()).addObserver(any());

        mProfileSupplier.set(mProfile);
        verify(mService).addObserver(mediator);
        verify(mLifecycleDispatcher).register(mediator);
    }

    @Test
    public void testHiddenWhenNoSessionOnCreation() {
        when(mService.isSessionActive()).thenReturn(false);
        TtcSessionMediator mediator = createMediator();

        verify(mService).addObserver(mediator);
        assertFalse(mModel.get(TtcSessionProperties.VISIBLE));
    }

    @Test
    public void testConnectingWhenSessionAlreadyActiveOnCreation() {
        when(mService.isSessionActive()).thenReturn(true);
        createMediator();

        assertTrue(mModel.get(TtcSessionProperties.VISIBLE));
        assertEquals(
                R.string.ttc_session_connecting,
                mModel.get(TtcSessionProperties.STATUS_TEXT_RES_ID));
    }

    @Test
    public void testListeningWhenLiveSessionAlreadyActiveOnCreation() {
        when(mService.isSessionActive()).thenReturn(true);
        setSessionLifecycle(SessionLifecycle.LIVE);
        createMediator();

        assertTrue(mModel.get(TtcSessionProperties.VISIBLE));
        assertEquals(
                R.string.ttc_session_listening,
                mModel.get(TtcSessionProperties.STATUS_TEXT_RES_ID));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.TTC)
    public void testFeatureDisabledIgnoresService() {
        TtcSessionMediator mediator = createMediator();

        verify(mService, never()).addObserver(any());
        mediator.toggleSession();
        verify(mService, never()).startSession();
        assertFalse(mModel.get(TtcSessionProperties.VISIBLE));
    }

    @Test
    public void testServiceNotEnabledIgnoresService() {
        when(mService.isEnabled()).thenReturn(false);
        TtcSessionMediator mediator = createMediator();

        verify(mService, never()).addObserver(any());
        mediator.toggleSession();
        verify(mService, never()).startSession();
    }

    // Session lifecycle.

    @Test
    public void testToggleStartsSessionWhenPermissionGranted() {
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        verify(mService).startSession();
        verify(mWindowAndroid, never()).requestPermissions(any(), any());
    }

    // With the first run dialog still to show, to check that sign-in comes before it.
    @Test
    @EnableFeatures(ChromeFeatureList.TTC_FRE)
    public void testToggleStartsSigninWhenSignedOut() {
        when(mIdentityManager.hasPrimaryAccount()).thenReturn(false);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        verify(mSigninCoordinator).startSigninFlow(any());
        verify(mService, never()).startSession();
        verify(mModalDialogManager, never()).showDialog(any(), anyInt());
    }

    // The shortcut can come again while the sign-in flow runs, which can't be started twice.
    @Test
    public void testToggleDoesNotRestartSigninWhileItRuns() {
        when(mIdentityManager.hasPrimaryAccount()).thenReturn(false);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        mediator.toggleSession();
        verify(mSigninCoordinator).startSigninFlow(any());

        mSigninDelegate.onFlowComplete(SigninAndHistorySyncCoordinator.Result.aborted());
        mediator.toggleSession();
        verify(mSigninCoordinator, times(2)).startSigninFlow(any());
    }

    @Test
    public void testSessionStartsAfterSignin() {
        when(mIdentityManager.hasPrimaryAccount()).thenReturn(false);
        TtcSessionMediator mediator = createMediator();
        mediator.toggleSession();
        verify(mService, never()).startSession();

        when(mIdentityManager.hasPrimaryAccount()).thenReturn(true);
        mSigninDelegate.onFlowComplete(
                new SigninAndHistorySyncCoordinator.Result(
                        /* hasSignedIn= */ true, /* hasOptedInHistorySync= */ false));
        verify(mService).startSession();
    }

    // E.g. one started from another window once the user was signed in. Toggling would end it.
    @Test
    public void testSigninDoesNotEndSessionStartedMeanwhile() {
        when(mIdentityManager.hasPrimaryAccount()).thenReturn(false);
        TtcSessionMediator mediator = createMediator();
        mediator.toggleSession();

        when(mService.isSessionActive()).thenReturn(true);
        mSigninDelegate.onFlowComplete(
                new SigninAndHistorySyncCoordinator.Result(
                        /* hasSignedIn= */ true, /* hasOptedInHistorySync= */ false));
        verify(mService, never()).endSession();
    }

    // The sign-in flow only shows an error then, and doesn't report that it completed.
    @Test
    public void testToggleStartsSigninAgainWhenSigninIsNotAllowed() {
        when(mIdentityManager.hasPrimaryAccount()).thenReturn(false);
        when(mSigninManager.isSigninAllowed()).thenReturn(false);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        mediator.toggleSession();
        verify(mSigninCoordinator, times(2)).startSigninFlow(any());
    }

    @Test
    public void testSignedOutUserCanEndActiveSession() {
        when(mIdentityManager.hasPrimaryAccount()).thenReturn(false);
        when(mService.isSessionActive()).thenReturn(true);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        verify(mService).endSession();
        verify(mSigninCoordinator, never()).startSigninFlow(any());
    }

    @Test
    public void testToggleEndsActiveSession() {
        when(mService.isSessionActive()).thenReturn(true);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        verify(mService).endSession();
        verify(mService, never()).startSession();
    }

    @Test
    public void testShortcutsHandledWhileSessionsCanRun() {
        TtcSessionMediator mediator = createMediator();
        verify(mShortcutHandlerJni).init(any(), eq(mWindowAndroid), eq(mProfile));

        mediator.destroy();
        verify(mShortcutHandlerJni).destroy(1L);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.TTC)
    public void testShortcutsNotHandledWhenTtcIsDisabled() {
        createMediator();
        verify(mShortcutHandlerJni, never()).init(any(), any(), any());
    }

    @Test
    public void testShortcutsNotHandledInIncognito() {
        createMediator();
        switchToIncognito(mProfileSupplier);
        verify(mShortcutHandlerJni).destroy(anyLong());
    }

    @Test
    public void testKeyboardShortcutTogglesSession() {
        TtcSessionMediator mediator = createMediator();

        mediator.onKeyboardShortcut();
        verify(mService).startSession();

        when(mService.isSessionActive()).thenReturn(true);
        mediator.onKeyboardShortcut();
        verify(mService).endSession();
    }

    @Test
    public void testHoldToSpeakWithoutSessionDoesNothing() {
        TtcSessionMediator mediator = createMediator();

        mediator.onHoldToSpeakStarted();
        mediator.onHoldToSpeakEnded();
        verify(mService, never()).startSession();
        verify(mService, never()).endSession();
        verify(mService, never()).setMicMuted(anyBoolean());
    }

    @Test
    public void testHoldToSpeakUnmutesLiveSessionUntilReleased() {
        when(mService.isSessionActive()).thenReturn(true);
        when(mService.getSessionLifecycle()).thenReturn(SessionLifecycle.LIVE);
        TtcSessionMediator mediator = createMediator();

        mediator.onHoldToSpeakStarted();
        verify(mService).setMicMuted(false);
        verify(mService, never()).setMicMuted(true);

        mediator.onHoldToSpeakEnded();
        verify(mService).setMicMuted(true);
        verify(mService, never()).startSession();
        verify(mService, never()).endSession();
    }

    @Test
    public void testHoldToSpeakBeforeSessionIsLiveDoesNothing() {
        when(mService.isSessionActive()).thenReturn(true);
        TtcSessionMediator mediator = createMediator();

        mediator.onHoldToSpeakStarted();
        // The session going live while the shortcut is held doesn't make its release mute it.
        setSessionLifecycle(SessionLifecycle.LIVE, mediator);
        mediator.onHoldToSpeakEnded();
        verify(mService, never()).setMicMuted(anyBoolean());
        verify(mService, never()).endSession();
    }

    @Test
    public void testDestroyWhileHoldingToSpeakMutesMicrophone() {
        when(mService.isSessionActive()).thenReturn(true);
        when(mService.getSessionLifecycle()).thenReturn(SessionLifecycle.LIVE);
        TtcSessionMediator mediator = createMediator();

        mediator.onHoldToSpeakStarted();
        verify(mService).setMicMuted(false);

        // E.g. the activity is recreating, and the session lives on in its replacement.
        mediator.destroy();
        verify(mService).setMicMuted(true);
    }

    @Test
    public void testPillClickEndsSession() {
        when(mService.isSessionActive()).thenReturn(true);
        createMediator();

        mModel.get(TtcSessionProperties.ON_CLICK_LISTENER).onClick(null);
        verify(mService).endSession();
    }

    @Test
    public void testPinToToolbarOpensToolbarShortcutSettings() {
        SettingsNavigationFactory.setInstanceForTesting(mSettingsNavigation);
        createMediator();

        View view = new View(ApplicationProvider.getApplicationContext());
        mModel.get(TtcSessionProperties.ON_PIN_TO_TOOLBAR_CLICK_LISTENER).onClick(view);
        verify(mSettingsNavigation)
                .startSettings(view.getContext(), SettingsFragment.ADAPTIVE_TOOLBAR);
    }

    @Test
    public void testSettingsOpensTtcSettings() {
        SettingsNavigationFactory.setInstanceForTesting(mSettingsNavigation);
        createMediator();

        View view = new View(ApplicationProvider.getApplicationContext());
        mModel.get(TtcSessionProperties.ON_SETTINGS_CLICK_LISTENER).onClick(view);
        verify(mSettingsNavigation).startSettings(view.getContext(), SettingsFragment.TTC);
    }

    @Test
    public void testPinnedToToolbarFollowsToolbarShortcut() {
        TtcSessionMediator mediator = createMediator();
        assertFalse(mModel.get(TtcSessionProperties.PINNED_TO_TOOLBAR));

        // Chosen as the toolbar shortcut in its settings, while the window is open.
        AdaptiveToolbarPrefs.saveToolbarButtonManualOverride(
                mProfile, AdaptiveToolbarButtonVariant.TTC);
        assertTrue(mModel.get(TtcSessionProperties.PINNED_TO_TOOLBAR));

        // The toolbar shortcut is turned off.
        AdaptiveToolbarPrefs.saveToolbarSettingsToggleState(mProfile, false);
        assertFalse(mModel.get(TtcSessionProperties.PINNED_TO_TOOLBAR));

        // A destroyed window stops following it.
        mediator.destroy();
        AdaptiveToolbarPrefs.saveToolbarSettingsToggleState(mProfile, true);
        assertFalse(mModel.get(TtcSessionProperties.PINNED_TO_TOOLBAR));
    }

    @Test
    public void testPillClickWithoutServiceIsNoOp() {
        when(mService.isEnabled()).thenReturn(false);
        createMediator();

        mModel.get(TtcSessionProperties.ON_CLICK_LISTENER).onClick(null);
        verify(mService, never()).endSession();
    }

    @Test
    public void testToggleRequestsPermissionAndStartsWhenGranted() {
        when(mWindowAndroid.hasPermission(Manifest.permission.RECORD_AUDIO)).thenReturn(false);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        verify(mService, never()).startSession();

        resolvePermissionRequest(PackageManager.PERMISSION_GRANTED);
        verify(mService).startSession();
    }

    @Test
    public void testPermissionDeniedDoesNotStartSession() {
        when(mWindowAndroid.hasPermission(Manifest.permission.RECORD_AUDIO)).thenReturn(false);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        resolvePermissionRequest(PackageManager.PERMISSION_DENIED);
        verify(mService, never()).startSession();
    }

    @Test
    public void testPermissionGrantedWhilePausedStartsSession() {
        when(mWindowAndroid.hasPermission(Manifest.permission.RECORD_AUDIO)).thenReturn(false);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        // The permission dialog pauses the activity, which is still visible behind it.
        when(mLifecycleDispatcher.getCurrentActivityState())
                .thenReturn(ActivityState.PAUSED_WITH_NATIVE);
        resolvePermissionRequest(PackageManager.PERMISSION_GRANTED);
        verify(mService).startSession();
    }

    @Test
    public void testPermissionGrantedAfterActivityStoppedDoesNotStartSession() {
        when(mWindowAndroid.hasPermission(Manifest.permission.RECORD_AUDIO)).thenReturn(false);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        when(mLifecycleDispatcher.getCurrentActivityState())
                .thenReturn(ActivityState.STOPPED_WITH_NATIVE);
        resolvePermissionRequest(PackageManager.PERMISSION_GRANTED);
        verify(mService, never()).startSession();
    }

    @Test
    public void testPermissionGrantedAfterDestroyDoesNotStartSession() {
        when(mWindowAndroid.hasPermission(Manifest.permission.RECORD_AUDIO)).thenReturn(false);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        mediator.destroy();
        resolvePermissionRequest(PackageManager.PERMISSION_GRANTED);
        verify(mService, never()).startSession();
    }

    @Test
    public void testStopWithNativeEndsSession() {
        when(mService.isSessionActive()).thenReturn(true);
        TtcSessionMediator mediator = createMediator();

        mediator.onStopWithNative();
        verify(mService).endSession();
    }

    @Test
    public void testDestroyEndsSessionAndUnregisters() {
        when(mService.isSessionActive()).thenReturn(true);
        TtcSessionMediator mediator = createMediator();

        mediator.destroy();
        verify(mService).endSession();
        verify(mService).removeObserver(mediator);
        verify(mLifecycleDispatcher).unregister(mediator);
    }

    @Test
    public void testSwitchingToIncognitoInOnlyWindowEndsSession() {
        when(mService.isSessionActive()).thenReturn(true);
        createMediator();

        switchToIncognito(mProfileSupplier);
        verify(mService).endSession();
        assertFalse(mModel.get(TtcSessionProperties.VISIBLE));
    }

    @Test
    public void testSameServiceAgainDoesNotEndSession() {
        when(mService.isSessionActive()).thenReturn(true);
        createMediator();

        // A different profile object that maps to the same service.
        Profile otherProfile = mock(Profile.class);
        when(otherProfile.getOriginalProfile()).thenReturn(mProfile);
        TtcKeyedServiceFactory.setForTesting(otherProfile, mService);
        mProfileSupplier.set(otherProfile);
        verify(mService, never()).endSession();
        assertTrue(mModel.get(TtcSessionProperties.VISIBLE));
    }

    // Service shutdown.

    /** Makes {@link #mPrefService} hand out mock registrars. Returns the list they are added to. */
    private List<PrefChangeRegistrar> recordPrefChangeRegistrars() {
        List<PrefChangeRegistrar> registrars = new ArrayList<>();
        doAnswer(
                        invocation -> {
                            PrefChangeRegistrar registrar = mock(PrefChangeRegistrar.class);
                            registrars.add(registrar);
                            return registrar;
                        })
                .when(mPrefService)
                .createPrefChangeRegistrar();
        return registrars;
    }

    @Test
    public void testServiceShutdownLetsGoOfProfile() {
        List<PrefChangeRegistrar> registrars = recordPrefChangeRegistrars();
        AdaptiveToolbarPrefs.saveToolbarButtonManualOverride(
                mProfile, AdaptiveToolbarButtonVariant.TTC);
        TtcSessionMediator mediator = createMediator();
        // One follows the toolbar shortcut, the other the captions pref.
        assertEquals(2, registrars.size());
        assertTrue(mModel.get(TtcSessionProperties.PINNED_TO_TOOLBAR));
        assertTrue(mEntryPoint.shouldShow());
        // A session that ended with an error, which the pill is still showing.
        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);
        mediator.onError(/* errorCode= */ 0);
        mediator.onServiceStateChanged(ServiceState.SESSION_INACTIVE);
        assertTrue(mModel.get(TtcSessionProperties.VISIBLE));

        mediator.onServiceShutdown();

        verify(mShortcutHandlerJni).destroy(1L);
        for (PrefChangeRegistrar registrar : registrars) {
            verify(registrar).destroy();
        }
        verify(mService).removeObserver(mediator);
        assertFalse(mModel.get(TtcSessionProperties.PINNED_TO_TOOLBAR));
        assertFalse(mModel.get(TtcSessionProperties.VISIBLE));
        assertFalse(mEntryPoint.shouldShow());
    }

    @Test
    public void testPrefsNotObservedInIncognito() {
        List<PrefChangeRegistrar> registrars = recordPrefChangeRegistrars();
        createMediator();
        assertEquals(2, registrars.size());

        // An incognito window has no service that could report the profile going away, so it must
        // not observe the prefs, which belong to the regular profile.
        switchToIncognito(mProfileSupplier);
        assertEquals(2, registrars.size());
        for (PrefChangeRegistrar registrar : registrars) {
            verify(registrar).destroy();
        }
    }

    @Test
    public void testNoSessionStartsAfterServiceShutdown() {
        setSessionLifecycle(SessionLifecycle.LIVE);
        TtcSessionMediator mediator = createMediator();
        mediator.onServiceShutdown();

        mEntryPoint.toggleSession();
        mediator.onKeyboardShortcut();
        mediator.onHoldToSpeakStarted();
        verify(mService, never()).startSession();
        verify(mService, never()).setMicMuted(anyBoolean());

        // The window is destroyed later. Nothing is destroyed twice.
        mediator.destroy();
        verify(mShortcutHandlerJni).destroy(1L);
    }

    @Test
    public void testServiceShutdownDetachesOnlyThatProfilesWindow() {
        // Real services, so that the shutdown reaches the windows as it does from native.
        TtcKeyedService.Natives natives = mock(TtcKeyedService.Natives.class);
        TtcKeyedServiceJni.setInstanceForTesting(natives);
        when(natives.isEnabled(anyLong())).thenReturn(true);
        TtcKeyedService service = TtcKeyedService.create(1L);
        TtcKeyedServiceFactory.setForTesting(mProfile, service);
        Profile otherProfile = mock(Profile.class);
        when(otherProfile.getOriginalProfile()).thenReturn(otherProfile);
        when(mUserPrefsJni.get(otherProfile)).thenReturn(mPrefService);
        TtcKeyedServiceFactory.setForTesting(otherProfile, TtcKeyedService.create(2L));
        createMediator();
        SettableMonotonicObservableSupplier<Profile> otherProfileSupplier =
                ObservableSuppliers.createMonotonic();
        otherProfileSupplier.set(otherProfile);
        TtcSessionMediator otherMediator = createOtherWindowMediator(otherProfileSupplier);
        assertTrue(mEntryPoint.shouldShow());

        service.clearNativePtr();

        assertFalse(mEntryPoint.shouldShow());
        mEntryPoint.toggleSession();
        verify(natives, never()).startSession(1L);
        otherMediator.toggleSession();
        verify(natives).startSession(2L);
    }

    // First run experience.

    /** Returns the model of the FRE dialog shown via {@link #mModalDialogManager}. */
    private PropertyModel getShownFreDialog() {
        ArgumentCaptor<PropertyModel> captor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mModalDialogManager)
                .showDialog(captor.capture(), eq(ModalDialogManager.ModalDialogType.APP));
        return captor.getValue();
    }

    /**
     * Returns the models of the FRE dialogs shown in two windows, in the order they were shown.
     * Both windows share {@link #mModalDialogManager}.
     */
    private List<PropertyModel> getShownFreDialogsInTwoWindows() {
        ArgumentCaptor<PropertyModel> captor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mModalDialogManager, times(2))
                .showDialog(captor.capture(), eq(ModalDialogManager.ModalDialogType.APP));
        return captor.getAllValues();
    }

    /** Simulates the user tapping {@code buttonType} on {@code dialog}, which dismisses it. */
    private void clickFreDialogButton(
            PropertyModel dialog, @ModalDialogProperties.ButtonType int buttonType) {
        ModalDialogProperties.Controller controller = dialog.get(ModalDialogProperties.CONTROLLER);
        @DialogDismissalCause
        int cause =
                buttonType == ModalDialogProperties.ButtonType.POSITIVE
                        ? DialogDismissalCause.POSITIVE_BUTTON_CLICKED
                        : DialogDismissalCause.NEGATIVE_BUTTON_CLICKED;
        controller.onClick(dialog, buttonType);
        verify(mModalDialogManager).dismissDialog(dialog, cause);
        controller.onDismiss(dialog, cause);
    }

    /** Returns the text of the view with {@code id} in the FRE dialog's {@code content}. */
    private static String getFreDialogText(View content, int id) {
        return ((TextView) content.findViewById(id)).getText().toString();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TTC_FRE)
    public void testFreDialogShownWhenFreNotCompleted() {
        when(mPrefService.getBoolean(Pref.TTC_FRE_COMPLETED)).thenReturn(false);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        verify(mService, never()).startSession();
        PropertyModel dialog = getShownFreDialog();
        View content = dialog.get(ModalDialogProperties.CUSTOM_VIEW);
        // The custom view's title stands in for the dialog's own, so it is the heading.
        assertTrue(content.findViewById(R.id.ttc_fre_dialog_title).isAccessibilityHeading());
        assertEquals("[Placeholder]", getFreDialogText(content, R.id.ttc_fre_dialog_title));
        assertEquals("[Placeholder]", getFreDialogText(content, R.id.ttc_fre_dialog_actions));
        assertEquals("[Placeholder]", getFreDialogText(content, R.id.ttc_fre_dialog_data_sharing));
        assertEquals("[Placeholder]", getFreDialogText(content, R.id.ttc_fre_dialog_microphone));
        assertEquals(
                "[Placeholder] Learn more",
                getFreDialogText(content, R.id.ttc_fre_dialog_disclaimer));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TTC_FRE)
    public void testFreDialogLearnMoreOpensHelpPageAndKeepsDialog() {
        when(mPrefService.getBoolean(Pref.TTC_FRE_COMPLETED)).thenReturn(false);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        View content = getShownFreDialog().get(ModalDialogProperties.CUSTOM_VIEW);
        TextView disclaimer = content.findViewById(R.id.ttc_fre_dialog_disclaimer);
        Spanned text = (Spanned) disclaimer.getText();
        ChromeClickableSpan[] links = text.getSpans(0, text.length(), ChromeClickableSpan.class);
        assertEquals(1, links.length);
        assertEquals(
                "Learn more",
                text.subSequence(text.getSpanStart(links[0]), text.getSpanEnd(links[0]))
                        .toString());
        // Without a movement method the link would not respond to touch.
        assertTrue(disclaimer.getMovementMethod() instanceof LinkMovementMethod);

        links[0].onClick(disclaimer);
        verify(mCustomTabLauncher).openUrlInCct(mContext, TtcSessionMediator.FRE_LEARN_MORE_URL);
        // The dialog stays up, still waiting for an answer.
        verify(mModalDialogManager, never()).dismissDialog(any(), anyInt());
        verify(mPrefService, never()).setBoolean(eq(Pref.TTC_FRE_COMPLETED), anyBoolean());
        verify(mService, never()).startSession();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TTC_FRE)
    public void testFreDialogAcceptedMarksFreCompletedAndStartsSession() {
        when(mPrefService.getBoolean(Pref.TTC_FRE_COMPLETED)).thenReturn(false);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        clickFreDialogButton(getShownFreDialog(), ModalDialogProperties.ButtonType.POSITIVE);
        verify(mPrefService).setBoolean(Pref.TTC_FRE_COMPLETED, true);
        verify(mService).startSession();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TTC_FRE)
    public void testFreDialogAcceptedRequestsPermissionBeforeStarting() {
        when(mPrefService.getBoolean(Pref.TTC_FRE_COMPLETED)).thenReturn(false);
        when(mWindowAndroid.hasPermission(Manifest.permission.RECORD_AUDIO)).thenReturn(false);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        clickFreDialogButton(getShownFreDialog(), ModalDialogProperties.ButtonType.POSITIVE);
        verify(mPrefService).setBoolean(Pref.TTC_FRE_COMPLETED, true);
        verify(mService, never()).startSession();

        resolvePermissionRequest(PackageManager.PERMISSION_GRANTED);
        verify(mService).startSession();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TTC_FRE)
    public void testFreDialogCancelledLeavesFreIncompleteAndDoesNotStart() {
        when(mPrefService.getBoolean(Pref.TTC_FRE_COMPLETED)).thenReturn(false);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        clickFreDialogButton(getShownFreDialog(), ModalDialogProperties.ButtonType.NEGATIVE);
        verify(mPrefService, never()).setBoolean(eq(Pref.TTC_FRE_COMPLETED), anyBoolean());
        // The permission is already granted in setUp(), so a session would have started if the
        // dialog had been skipped or accepted.
        verify(mWindowAndroid, never()).requestPermissions(any(), any());
        verify(mService, never()).startSession();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TTC_FRE)
    public void testFreDialogDismissedLeavesFreIncompleteAndDoesNotStart() {
        when(mPrefService.getBoolean(Pref.TTC_FRE_COMPLETED)).thenReturn(false);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        PropertyModel dialog = getShownFreDialog();
        dialog.get(ModalDialogProperties.CONTROLLER)
                .onDismiss(dialog, DialogDismissalCause.NAVIGATE_BACK_OR_TOUCH_OUTSIDE);
        verify(mPrefService, never()).setBoolean(eq(Pref.TTC_FRE_COMPLETED), anyBoolean());
        // The permission is already granted in setUp(), so a session would have started if the
        // dialog had been skipped or accepted.
        verify(mWindowAndroid, never()).requestPermissions(any(), any());
        verify(mService, never()).startSession();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TTC_FRE)
    public void testFreDialogAcceptedWhileActivityStoppedDoesNotStartSession() {
        when(mPrefService.getBoolean(Pref.TTC_FRE_COMPLETED)).thenReturn(false);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        when(mLifecycleDispatcher.getCurrentActivityState())
                .thenReturn(ActivityState.STOPPED_WITH_NATIVE);
        clickFreDialogButton(getShownFreDialog(), ModalDialogProperties.ButtonType.POSITIVE);
        // The FRE is still marked completed; only the session start is skipped.
        verify(mPrefService).setBoolean(Pref.TTC_FRE_COMPLETED, true);
        verify(mService, never()).startSession();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TTC_FRE)
    public void testDestroyDismissesFreDialog() {
        when(mPrefService.getBoolean(Pref.TTC_FRE_COMPLETED)).thenReturn(false);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        PropertyModel dialog = getShownFreDialog();
        mediator.destroy();
        verify(mModalDialogManager).dismissDialog(dialog, DialogDismissalCause.DISMISSED_BY_NATIVE);

        // The presenter reports the dismissal back; nothing is recorded or started.
        dialog.get(ModalDialogProperties.CONTROLLER)
                .onDismiss(dialog, DialogDismissalCause.DISMISSED_BY_NATIVE);
        verify(mPrefService, never()).setBoolean(eq(Pref.TTC_FRE_COMPLETED), anyBoolean());
        verify(mService, never()).startSession();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TTC_FRE)
    public void testSwitchingToIncognitoDismissesFreDialog() {
        when(mPrefService.getBoolean(Pref.TTC_FRE_COMPLETED)).thenReturn(false);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        PropertyModel dialog = getShownFreDialog();
        switchToIncognito(mProfileSupplier);
        verify(mModalDialogManager).dismissDialog(dialog, DialogDismissalCause.DISMISSED_BY_NATIVE);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TTC_FRE)
    public void testFreDialogAcceptedAfterProfileSwitchDoesNotMarkFreCompleted() {
        when(mPrefService.getBoolean(Pref.TTC_FRE_COMPLETED)).thenReturn(false);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        PropertyModel dialog = getShownFreDialog();
        switchToIncognito(mProfileSupplier);
        // Even if the dialog somehow outlived the switch, accepting it must not mark the FRE
        // completed for the new profile.
        clickFreDialogButton(dialog, ModalDialogProperties.ButtonType.POSITIVE);
        verify(mPrefService, never()).setBoolean(eq(Pref.TTC_FRE_COMPLETED), anyBoolean());
        verify(mUserPrefsJni, never()).get(mIncognitoProfile);
        verify(mService, never()).startSession();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TTC_FRE)
    public void testToggleWhileFreDialogShowingDoesNotShowAnother() {
        when(mPrefService.getBoolean(Pref.TTC_FRE_COMPLETED)).thenReturn(false);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        mediator.toggleSession();
        verify(mModalDialogManager).showDialog(any(), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TTC_FRE)
    public void testFreDialogNotShownWhenFreCompleted() {
        when(mPrefService.getBoolean(Pref.TTC_FRE_COMPLETED)).thenReturn(true);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        verify(mModalDialogManager, never()).showDialog(any(), anyInt());
        verify(mService).startSession();
    }

    @Test
    public void testFreDisabledSkipsDialogAndResetsFreCompleted() {
        when(mPrefService.getBoolean(Pref.TTC_FRE_COMPLETED)).thenReturn(true);
        TtcSessionMediator mediator = createMediator();

        mediator.toggleSession();
        verify(mModalDialogManager, never()).showDialog(any(), anyInt());
        verify(mService).startSession();
        // Testing stopgap until there is a settings UI: lets the dialog show again when the FRE
        // is re-enabled.
        verify(mPrefService).clearPref(Pref.TTC_FRE_COMPLETED);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TTC_FRE)
    public void testSessionStartDismissesFreDialogInOtherWindow() {
        when(mPrefService.getBoolean(Pref.TTC_FRE_COMPLETED)).thenReturn(false);
        TtcSessionMediator mediator = createMediator();
        TtcSessionMediator otherMediator = createOtherWindowMediator();

        // Each window may show its own dialog.
        mediator.toggleSession();
        otherMediator.toggleSession();
        List<PropertyModel> dialogs = getShownFreDialogsInTwoWindows();
        PropertyModel dialog = dialogs.get(0);
        PropertyModel otherDialog = dialogs.get(1);

        // Accepting the dialog in one window completes the FRE and starts the session, which
        // both windows hear about.
        clickFreDialogButton(otherDialog, ModalDialogProperties.ButtonType.POSITIVE);
        verify(mPrefService).setBoolean(Pref.TTC_FRE_COMPLETED, true);
        verify(mService).startSession();
        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);
        otherMediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);

        // The dialog in the window that didn't answer goes away.
        verify(mModalDialogManager).dismissDialog(dialog, DialogDismissalCause.DISMISSED_BY_NATIVE);
        dialog.get(ModalDialogProperties.CONTROLLER)
                .onDismiss(dialog, DialogDismissalCause.DISMISSED_BY_NATIVE);

        // The FRE stays completed and no second session starts.
        verify(mPrefService).setBoolean(eq(Pref.TTC_FRE_COMPLETED), anyBoolean());
        verify(mPrefService, never()).clearPref(Pref.TTC_FRE_COMPLETED);
        verify(mService).startSession();
    }

    // Multiple windows sharing the profile's session.

    @Test
    public void testStopInOneWindowKeepsSessionWhileAnotherIsVisible() {
        when(mService.isSessionActive()).thenReturn(true);
        TtcSessionMediator mediator = createMediator();
        TtcSessionMediator otherMediator = createOtherWindowMediator();

        otherMediator.onStopWithNative();
        verify(mService, never()).endSession();

        mediator.onStopWithNative();
        verify(mService).endSession();
    }

    @Test
    public void testDestroyInOneWindowKeepsSessionWhileAnotherIsVisible() {
        when(mService.isSessionActive()).thenReturn(true);
        TtcSessionMediator mediator = createMediator();
        TtcSessionMediator otherMediator = createOtherWindowMediator();

        // Closing a window stops it and then destroys it.
        otherMediator.onStopWithNative();
        otherMediator.destroy();
        verify(mService, never()).endSession();
        assertTrue(mModel.get(TtcSessionProperties.VISIBLE));

        mediator.onStopWithNative();
        verify(mService).endSession();
    }

    @Test
    public void testSwitchingToIncognitoInOneWindowKeepsSessionWhileAnotherIsVisible() {
        when(mService.isSessionActive()).thenReturn(true);
        TtcSessionMediator mediator = createMediator();
        SettableMonotonicObservableSupplier<Profile> otherProfileSupplier =
                ObservableSuppliers.createMonotonic();
        createOtherWindowMediator(otherProfileSupplier);

        switchToIncognito(otherProfileSupplier);
        verify(mService, never()).endSession();
        assertTrue(mModel.get(TtcSessionProperties.VISIBLE));

        mediator.onStopWithNative();
        verify(mService).endSession();
    }

    // An incognito window never hosts the session, but once it is up it mustn't be mistaken for a
    // browser window that is still starting, which would keep the session alive while it shows.
    @Test
    public void testIncognitoWindowDoesNotKeepSessionAlive() {
        when(mService.isSessionActive()).thenReturn(true);
        TtcSessionMediator mediator = createMediator();
        Activity incognitoActivity = Robolectric.buildActivity(Activity.class).create().get();
        ApplicationStatus.onStateChangeForTesting(
                incognitoActivity, org.chromium.base.ActivityState.RESUMED);
        WindowAndroid incognitoWindowAndroid = mock(WindowAndroid.class);
        when(incognitoWindowAndroid.getActivity())
                .thenReturn(new WeakReference<>(incognitoActivity));
        SettableMonotonicObservableSupplier<Profile> incognitoProfileSupplier =
                ObservableSuppliers.createMonotonic();
        incognitoProfileSupplier.set(mIncognitoProfile);
        new TtcSessionMediator(
                new PropertyModel(TtcSessionProperties.ALL_KEYS),
                incognitoWindowAndroid,
                incognitoProfileSupplier,
                mOtherLifecycleDispatcher,
                new TtcEntryPoint(),
                mCustomTabLauncher,
                delegate -> mSigninCoordinator);

        mediator.onStopWithNative();
        verify(mService).endSession();
    }

    // Nor does a window that has no session to host because TTC isn't available in it, as it may
    // not be in a window of another profile.
    @Test
    public void testWindowWithoutServiceDoesNotKeepSessionAlive() {
        when(mService.isSessionActive()).thenReturn(true);
        TtcSessionMediator mediator = createMediator();
        // TTC isn't available to the window that opens next.
        when(mService.isEnabled()).thenReturn(false);
        Activity otherActivity = Robolectric.buildActivity(Activity.class).create().get();
        ApplicationStatus.onStateChangeForTesting(
                otherActivity, org.chromium.base.ActivityState.RESUMED);
        WindowAndroid otherWindowAndroid = mock(WindowAndroid.class);
        when(otherWindowAndroid.getActivity()).thenReturn(new WeakReference<>(otherActivity));
        SettableMonotonicObservableSupplier<Profile> otherProfileSupplier =
                ObservableSuppliers.createMonotonic();
        otherProfileSupplier.set(mProfile);
        new TtcSessionMediator(
                new PropertyModel(TtcSessionProperties.ALL_KEYS),
                otherWindowAndroid,
                otherProfileSupplier,
                mOtherLifecycleDispatcher,
                new TtcEntryPoint(),
                mCustomTabLauncher,
                delegate -> mSigninCoordinator);

        mediator.onStopWithNative();
        verify(mService).endSession();
    }

    @Test
    public void testShowsSessionOnlyInWindowsTheServiceSays() {
        when(mService.isSessionActive()).thenReturn(true);
        when(mService.shouldShowSessionUi(mOtherWindowAndroid)).thenReturn(false);
        TtcSessionMediator mediator = createMediator();
        PropertyModel otherModel = new PropertyModel(TtcSessionProperties.ALL_KEYS);
        TtcSessionMediator otherMediator =
                createOtherWindowMediator(otherModel, ObservableSuppliers.createMonotonic());
        assertTrue(mModel.get(TtcSessionProperties.VISIBLE));
        assertFalse(otherModel.get(TtcSessionProperties.VISIBLE));

        when(mService.shouldShowSessionUi(mWindowAndroid)).thenReturn(false);
        when(mService.shouldShowSessionUi(mOtherWindowAndroid)).thenReturn(true);
        mediator.onSessionUiWindowChanged();
        otherMediator.onSessionUiWindowChanged();
        assertFalse(mModel.get(TtcSessionProperties.VISIBLE));
        assertTrue(otherModel.get(TtcSessionProperties.VISIBLE));
    }

    @Test
    public void testRestartedWindowKeepsSessionAlive() {
        when(mService.isSessionActive()).thenReturn(true);
        TtcSessionMediator mediator = createMediator();
        TtcSessionMediator otherMediator = createOtherWindowMediator();

        mediator.onStopWithNative();
        mediator.onStartWithNative();
        otherMediator.onStopWithNative();
        verify(mService, never()).endSession();

        mediator.onStopWithNative();
        verify(mService).endSession();
    }

    @Test
    public void testWindowStartedBeforeProfileAvailableKeepsSessionAlive() {
        when(mService.isSessionActive()).thenReturn(true);
        // The window is already resumed when its profile becomes available.
        TtcSessionMediator mediator = createMediator(/* profileAvailable= */ false);
        mProfileSupplier.set(mProfile);
        TtcSessionMediator otherMediator = createOtherWindowMediator();

        otherMediator.onStopWithNative();
        verify(mService, never()).endSession();

        mediator.onStopWithNative();
        verify(mService).endSession();
    }

    @Test
    public void testPausedWindowKeepsSessionAlive() {
        when(mService.isSessionActive()).thenReturn(true);
        // A paused window, e.g. an unfocused one in multi-window mode, is still visible.
        when(mOtherLifecycleDispatcher.getCurrentActivityState())
                .thenReturn(ActivityState.PAUSED_WITH_NATIVE);
        TtcSessionMediator mediator = createMediator();
        TtcSessionMediator otherMediator = createOtherWindowMediator();

        mediator.onStopWithNative();
        verify(mService, never()).endSession();

        otherMediator.onStopWithNative();
        verify(mService).endSession();
    }

    @Test
    public void testStoppedWindowDoesNotKeepSessionAlive() {
        when(mService.isSessionActive()).thenReturn(true);
        when(mOtherLifecycleDispatcher.getCurrentActivityState())
                .thenReturn(ActivityState.STOPPED_WITH_NATIVE);
        TtcSessionMediator mediator = createMediator();
        createOtherWindowMediator();

        mediator.onStopWithNative();
        verify(mService).endSession();
    }

    /** Creates a mediator whose activity is being recreated, then stops and destroys it. */
    private void createAndRecreateWindow() {
        TestActivity activity = Robolectric.buildActivity(TestActivity.class).get();
        activity.mChangingConfigurations = true;
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(activity));
        TtcSessionMediator mediator = createMediator();
        mediator.onStopWithNative();
        mediator.destroy();
    }

    /** Shows the replacement activity, which recreation does in the same message. */
    private void showReplacementActivity() {
        TestActivity replacement = Robolectric.buildActivity(TestActivity.class).create().get();
        ApplicationStatus.onStateChangeForTesting(
                replacement, org.chromium.base.ActivityState.RESUMED);
        when(mOtherWindowAndroid.getActivity()).thenReturn(new WeakReference<>(replacement));
        ShadowLooper.idleMainLooper();
    }

    @Test
    public void testRecreatedWindowKeepsSessionAlive() {
        when(mService.isSessionActive()).thenReturn(true);
        createAndRecreateWindow();
        showReplacementActivity();
        verify(mService, never()).endSession();

        TtcSessionMediator replacement = createOtherWindowMediator();
        verify(mService, never()).endSession();

        replacement.onStopWithNative();
        verify(mService).endSession();
    }

    @Test
    public void testRecreatedWindowEndsSessionWithoutReplacement() {
        when(mService.isSessionActive()).thenReturn(true);
        createAndRecreateWindow();
        verify(mService, never()).endSession();

        ShadowLooper.idleMainLooper();
        verify(mService).endSession();
    }

    @Test
    public void testRecreatedWindowEndsSessionIfReplacementIsIncognito() {
        when(mService.isSessionActive()).thenReturn(true);
        createAndRecreateWindow();
        showReplacementActivity();
        verify(mService, never()).endSession();

        SettableMonotonicObservableSupplier<Profile> incognitoProfileSupplier =
                ObservableSuppliers.createMonotonic();
        incognitoProfileSupplier.set(mIncognitoProfile);
        createOtherWindowMediator(incognitoProfileSupplier);
        verify(mService).endSession();
    }

    @Test
    public void testWindowOpenedAfterSessionLiveShowsListening() {
        when(mService.isSessionActive()).thenReturn(true);
        TtcSessionMediator mediator = createMediator();
        setSessionLifecycle(SessionLifecycle.LIVE, mediator);

        // A window opened once the session is live must not show "connecting".
        PropertyModel otherModel = new PropertyModel(TtcSessionProperties.ALL_KEYS);
        createOtherWindowMediator(otherModel, ObservableSuppliers.createMonotonic());

        assertTrue(otherModel.get(TtcSessionProperties.VISIBLE));
        assertEquals(
                R.string.ttc_session_listening,
                otherModel.get(TtcSessionProperties.STATUS_TEXT_RES_ID));
        assertEquals(
                R.string.ttc_session_listening,
                mModel.get(TtcSessionProperties.STATUS_TEXT_RES_ID));
    }

    @Test
    public void testWindowSwitchingToSessionProfileAfterLiveShowsListening() {
        when(mService.isSessionActive()).thenReturn(true);
        TtcSessionMediator mediator = createMediator();
        PropertyModel otherModel = new PropertyModel(TtcSessionProperties.ALL_KEYS);
        SettableMonotonicObservableSupplier<Profile> otherProfileSupplier =
                ObservableSuppliers.createMonotonic();
        createOtherWindowMediator(otherModel, otherProfileSupplier);
        switchToIncognito(otherProfileSupplier);
        assertFalse(otherModel.get(TtcSessionProperties.VISIBLE));

        // The session goes live while the other window isn't observing it.
        setSessionLifecycle(SessionLifecycle.LIVE, mediator);

        when(mService.isEnabled()).thenReturn(true);
        otherProfileSupplier.set(mProfile);
        assertTrue(otherModel.get(TtcSessionProperties.VISIBLE));
        assertEquals(
                R.string.ttc_session_listening,
                otherModel.get(TtcSessionProperties.STATUS_TEXT_RES_ID));
    }

    // Model updates from the service.

    @Test
    public void testSessionActiveShowsConnectingThenListening() {
        TtcSessionMediator mediator = createMediator();

        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);
        assertTrue(mModel.get(TtcSessionProperties.VISIBLE));
        assertEquals(
                R.string.ttc_session_connecting,
                mModel.get(TtcSessionProperties.STATUS_TEXT_RES_ID));
        assertEquals(0f, mModel.get(TtcSessionProperties.AUDIO_LEVEL), 0f);

        setSessionLifecycle(SessionLifecycle.LIVE, mediator);
        assertEquals(
                R.string.ttc_session_listening,
                mModel.get(TtcSessionProperties.STATUS_TEXT_RES_ID));
    }

    @Test
    public void testFinishedKeepsStatusUntilSessionEnds() {
        TtcSessionMediator mediator = createMediator();
        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);
        setSessionLifecycle(SessionLifecycle.LIVE, mediator);

        // The session finishes a task before the service reports it inactive.
        setSessionLifecycle(SessionLifecycle.FINISHED, mediator);
        assertTrue(mModel.get(TtcSessionProperties.VISIBLE));
        assertEquals(
                R.string.ttc_session_listening,
                mModel.get(TtcSessionProperties.STATUS_TEXT_RES_ID));

        mediator.onServiceStateChanged(ServiceState.SESSION_INACTIVE);
        assertFalse(mModel.get(TtcSessionProperties.VISIBLE));
    }

    @Test
    public void testLifecycleChangeDoesNotReplaceError() {
        TtcSessionMediator mediator = createMediator();
        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);

        mediator.onError(/* errorCode= */ 0);
        setSessionLifecycle(SessionLifecycle.LIVE, mediator);
        assertEquals(
                R.string.ttc_session_error, mModel.get(TtcSessionProperties.STATUS_TEXT_RES_ID));
    }

    @Test
    public void testSessionInactiveHidesAndResetsForNextSession() {
        TtcSessionMediator mediator = createMediator();
        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);
        setSessionLifecycle(SessionLifecycle.LIVE, mediator);

        setSessionLifecycle(SessionLifecycle.FINISHED, mediator);
        mediator.onServiceStateChanged(ServiceState.SESSION_INACTIVE);
        assertFalse(mModel.get(TtcSessionProperties.VISIBLE));

        // A new session starts over at "connecting".
        setSessionLifecycle(SessionLifecycle.INITIALIZING, mediator);
        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);
        assertEquals(
                R.string.ttc_session_connecting,
                mModel.get(TtcSessionProperties.STATUS_TEXT_RES_ID));
    }

    @Test
    public void testProfileIneligibleHides() {
        TtcSessionMediator mediator = createMediator();
        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);

        mediator.onServiceStateChanged(ServiceState.PROFILE_INELIGIBLE);
        assertFalse(mModel.get(TtcSessionProperties.VISIBLE));
    }

    @Test
    public void testAudioLevelIsClamped() {
        TtcSessionMediator mediator = createMediator();

        mediator.onAudioLevelChanged(0.5f);
        assertEquals(0.5f, mModel.get(TtcSessionProperties.AUDIO_LEVEL), 0f);
        mediator.onAudioLevelChanged(1.7f);
        assertEquals(1f, mModel.get(TtcSessionProperties.AUDIO_LEVEL), 0f);
        mediator.onAudioLevelChanged(-0.2f);
        assertEquals(0f, mModel.get(TtcSessionProperties.AUDIO_LEVEL), 0f);
    }

    @Test
    public void testErrorStaysVisibleAfterSessionEnds() {
        TtcSessionMediator mediator = createMediator();
        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);

        // The native side ends the session right after reporting an error.
        mediator.onError(/* errorCode= */ 0);
        mediator.onServiceStateChanged(ServiceState.SESSION_INACTIVE);
        assertTrue(mModel.get(TtcSessionProperties.VISIBLE));
        assertEquals(
                R.string.ttc_session_error, mModel.get(TtcSessionProperties.STATUS_TEXT_RES_ID));

        ShadowLooper.idleMainLooper(TtcSessionMediator.ERROR_DISPLAY_MS, TimeUnit.MILLISECONDS);
        assertFalse(mModel.get(TtcSessionProperties.VISIBLE));
    }

    @Test
    public void testNewSessionClearsError() {
        TtcSessionMediator mediator = createMediator();
        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);
        mediator.onError(/* errorCode= */ 0);
        mediator.onServiceStateChanged(ServiceState.SESSION_INACTIVE);

        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);
        assertEquals(
                R.string.ttc_session_connecting,
                mModel.get(TtcSessionProperties.STATUS_TEXT_RES_ID));

        // The pending hide must not fire against the new session.
        ShadowLooper.idleMainLooper(TtcSessionMediator.ERROR_DISPLAY_MS, TimeUnit.MILLISECONDS);
        assertTrue(mModel.get(TtcSessionProperties.VISIBLE));
    }

    @Test
    public void testDestroyCancelsPendingErrorHide() {
        TtcSessionMediator mediator = createMediator();
        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);
        mediator.onError(/* errorCode= */ 0);

        mediator.destroy();
        verify(mService).removeObserver(mediator);
        // Nothing should touch the model once destroyed.
        ShadowLooper.idleMainLooper(TtcSessionMediator.ERROR_DISPLAY_MS, TimeUnit.MILLISECONDS);
        assertTrue(mModel.get(TtcSessionProperties.VISIBLE));
    }

    // Captions.

    @Test
    public void testCaptionsFollowThePref() {
        mPrefService.setBoolean(Pref.TTC_CAPTIONS_ENABLED, true);
        TtcSessionMediator mediator = createMediator();
        assertTrue(mModel.get(TtcSessionProperties.CAPTIONS_ENABLED));

        mPrefService.setBoolean(Pref.TTC_CAPTIONS_ENABLED, false);
        assertFalse(mModel.get(TtcSessionProperties.CAPTIONS_ENABLED));

        // Not followed anymore once destroyed.
        mediator.destroy();
        mPrefService.setBoolean(Pref.TTC_CAPTIONS_ENABLED, true);
        assertFalse(mModel.get(TtcSessionProperties.CAPTIONS_ENABLED));
    }

    @Test
    public void testCaptionsSwitchTogglesThePref() {
        createMediator();
        View view = new View(mContext);
        mModel.get(TtcSessionProperties.ON_CAPTIONS_CLICK_LISTENER).onClick(view);
        assertTrue(mPrefService.getBoolean(Pref.TTC_CAPTIONS_ENABLED));
        assertTrue(mModel.get(TtcSessionProperties.CAPTIONS_ENABLED));

        mModel.get(TtcSessionProperties.ON_CAPTIONS_CLICK_LISTENER).onClick(view);
        assertFalse(mPrefService.getBoolean(Pref.TTC_CAPTIONS_ENABLED));
        assertFalse(mModel.get(TtcSessionProperties.CAPTIONS_ENABLED));
    }

    @Test
    public void testCaptionsSwitchWithoutServiceIsNoOp() {
        when(mService.isEnabled()).thenReturn(false);
        createMediator();

        mModel.get(TtcSessionProperties.ON_CAPTIONS_CLICK_LISTENER).onClick(new View(mContext));
        verify(mPrefService, never()).setBoolean(eq(Pref.TTC_CAPTIONS_ENABLED), anyBoolean());
    }

    @Test
    public void testTranscriptsClearedAWhileAfterNobodySpeaks() {
        when(mService.isSessionActive()).thenReturn(true);
        TtcSessionMediator mediator = createMediator();
        // The model's text can come ahead of its audio, while nobody speaks.
        when(mService.getSpeaker()).thenReturn(Speaker.IDLE);
        mediator.onTranscriptionsUpdated("Hello!", "Hey");
        when(mService.getSpeaker()).thenReturn(Speaker.MODEL);
        mediator.onSpeakerChanged(Speaker.MODEL);
        mediator.onTranscriptionsUpdated("Hello!", "Hey there!");

        // They stay up while the model speaks, and for a while after.
        ShadowLooper.idleMainLooper(TtcSessionMediator.CAPTIONS_LINGER_MS, TimeUnit.MILLISECONDS);
        assertTranscripts("Hello!", "Hey there!");
        when(mService.getSpeaker()).thenReturn(Speaker.IDLE);
        mediator.onSpeakerChanged(Speaker.IDLE);
        ShadowLooper.idleMainLooper(
                TtcSessionMediator.CAPTIONS_LINGER_MS - 1, TimeUnit.MILLISECONDS);
        assertTranscripts("Hello!", "Hey there!");

        ShadowLooper.idleMainLooper(1, TimeUnit.MILLISECONDS);
        assertTranscripts("", "");
    }

    @Test
    public void testLateTranscriptsKeepThemUp() {
        when(mService.isSessionActive()).thenReturn(true);
        when(mService.getSpeaker()).thenReturn(Speaker.IDLE);
        TtcSessionMediator mediator = createMediator();
        mediator.onTranscriptionsUpdated("Hello", "");

        ShadowLooper.idleMainLooper(
                TtcSessionMediator.CAPTIONS_LINGER_MS - 1, TimeUnit.MILLISECONDS);
        mediator.onTranscriptionsUpdated("Hello there", "");
        ShadowLooper.idleMainLooper(
                TtcSessionMediator.CAPTIONS_LINGER_MS - 1, TimeUnit.MILLISECONDS);
        assertTranscripts("Hello there", "");

        ShadowLooper.idleMainLooper(1, TimeUnit.MILLISECONDS);
        assertTranscripts("", "");
    }

    @Test
    public void testSpeakingAgainKeepsTranscripts() {
        when(mService.isSessionActive()).thenReturn(true);
        when(mService.getSpeaker()).thenReturn(Speaker.IDLE);
        TtcSessionMediator mediator = createMediator();
        mediator.onTranscriptionsUpdated("Hello!", "Hey there!");

        // E.g. the user interrupting the model.
        mediator.onSpeakerChanged(Speaker.USER);
        ShadowLooper.idleMainLooper(TtcSessionMediator.CAPTIONS_LINGER_MS, TimeUnit.MILLISECONDS);
        assertTranscripts("Hello!", "Hey there!");
    }

    @Test
    public void testLeavingTheProfileTurnsCaptionsOff() {
        mPrefService.setBoolean(Pref.TTC_CAPTIONS_ENABLED, true);
        when(mService.isSessionActive()).thenReturn(true);
        TtcSessionMediator mediator = createMediator();
        mediator.onTranscriptionsUpdated("Hello!", "Hey there!");

        switchToIncognito(mProfileSupplier);
        assertFalse(mModel.get(TtcSessionProperties.CAPTIONS_ENABLED));
        assertTranscripts("", "");
        // The pref isn't followed anymore.
        mPrefService.setBoolean(Pref.TTC_CAPTIONS_ENABLED, false);
        mPrefService.setBoolean(Pref.TTC_CAPTIONS_ENABLED, true);
        assertFalse(mModel.get(TtcSessionProperties.CAPTIONS_ENABLED));
    }

    @Test
    public void testSessionEndClearsTranscripts() {
        when(mService.isSessionActive()).thenReturn(true);
        TtcSessionMediator mediator = createMediator();
        mediator.onTranscriptionsUpdated("Hello!", "Hey there!");

        when(mService.isSessionActive()).thenReturn(false);
        mediator.onServiceStateChanged(ServiceState.SESSION_INACTIVE);
        assertTranscripts("", "");
        // Late transcripts of the ended session aren't shown.
        mediator.onTranscriptionsUpdated("Hello!", "Hey there!");
        assertTranscripts("", "");
    }

    private void assertTranscripts(String user, String model) {
        assertEquals(user, mModel.get(TtcSessionProperties.USER_TRANSCRIPT));
        assertEquals(model, mModel.get(TtcSessionProperties.MODEL_TRANSCRIPT));
    }

    // Toolbar entry point.

    @Test
    public void testEntryPointShownAndHighlightedDuringSession() {
        TtcSessionMediator mediator = createMediator();
        assertTrue(mEntryPoint.shouldShow());
        assertFalse(mEntryPoint.isActive());

        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);
        assertTrue(mEntryPoint.shouldShow());
        assertTrue(mEntryPoint.isActive());

        mediator.onServiceStateChanged(ServiceState.SESSION_INACTIVE);
        assertTrue(mEntryPoint.shouldShow());
        assertFalse(mEntryPoint.isActive());
    }

    @Test
    public void testEntryPointHighlightedWhenSessionAlreadyActiveOnCreation() {
        when(mService.isSessionActive()).thenReturn(true);
        createMediator();

        assertTrue(mEntryPoint.shouldShow());
        assertTrue(mEntryPoint.isActive());
    }

    @Test
    public void testEntryPointNotHighlightedWhileErrorShows() {
        TtcSessionMediator mediator = createMediator();
        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);

        // The pill keeps showing the error, but the session is over.
        mediator.onError(/* errorCode= */ 0);
        mediator.onServiceStateChanged(ServiceState.SESSION_INACTIVE);
        assertTrue(mModel.get(TtcSessionProperties.VISIBLE));
        assertFalse(mEntryPoint.isActive());
    }

    @Test
    public void testEntryPointTogglesSession() {
        TtcSessionMediator mediator = createMediator();

        mEntryPoint.toggleSession();
        verify(mService).startSession();

        // Without a mediator the entry point is hidden and inert.
        mediator.destroy();
        assertFalse(mEntryPoint.shouldShow());
        mEntryPoint.toggleSession();
        verify(mService).startSession();
    }

    @Test
    public void testEntryPointHiddenWithoutService() {
        when(mService.isEnabled()).thenReturn(false);
        createMediator();
        assertFalse(mEntryPoint.shouldShow());
    }

    @Test
    public void testEntryPointHiddenAfterSwitchingToIncognito() {
        createMediator();
        assertTrue(mEntryPoint.shouldShow());

        switchToIncognito(mProfileSupplier);
        assertFalse(mEntryPoint.shouldShow());
        assertFalse(mEntryPoint.isActive());
    }

    @Test
    public void testEntryPointNotifiesObservers() {
        TtcEntryPoint.Observer observer = mock(TtcEntryPoint.Observer.class);
        mEntryPoint.addObserver(observer);
        TtcSessionMediator mediator = createMediator();
        verify(observer).onEntryPointStateChanged();

        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);
        verify(observer, times(2)).onEntryPointStateChanged();

        // No change, no notification.
        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);
        verify(observer, times(2)).onEntryPointStateChanged();

        mediator.destroy();
        verify(observer, times(3)).onEntryPointStateChanged();
    }

    @Test
    public void testMicMutedFollowsService() {
        TtcSessionMediator mediator = createMediator();
        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);
        assertFalse(mModel.get(TtcSessionProperties.MIC_MUTED));

        mediator.onMicMutedChanged(true);
        assertTrue(mModel.get(TtcSessionProperties.MIC_MUTED));

        // An ended session isn't muted.
        mediator.onServiceStateChanged(ServiceState.SESSION_INACTIVE);
        assertFalse(mModel.get(TtcSessionProperties.MIC_MUTED));
    }

    @Test
    public void testMutedSessionAlreadyActiveOnCreation() {
        when(mService.isSessionActive()).thenReturn(true);
        when(mService.isMicMuted()).thenReturn(true);
        createMediator();

        assertTrue(mModel.get(TtcSessionProperties.MIC_MUTED));
    }

    @Test
    public void testPauseEnabledOnlyWhileLive() {
        TtcSessionMediator mediator = createMediator();
        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);
        // Connecting: muting would be a no-op.
        assertFalse(mModel.get(TtcSessionProperties.PAUSE_ENABLED));

        mediator.onSessionLifecycleChanged(SessionLifecycle.LIVE);
        assertTrue(mModel.get(TtcSessionProperties.PAUSE_ENABLED));

        mediator.onServiceStateChanged(ServiceState.SESSION_INACTIVE);
        assertFalse(mModel.get(TtcSessionProperties.PAUSE_ENABLED));
    }

    @Test
    public void testSaveTraceOnlyWhileTraceCanBeSaved() {
        TtcSessionMediator mediator = createMediator();
        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);
        assertNull(mModel.get(TtcSessionProperties.ON_SAVE_TRACE_CLICK_LISTENER));

        when(mService.canSaveDebugTrace()).thenReturn(true);
        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);
        assertNotNull(mModel.get(TtcSessionProperties.ON_SAVE_TRACE_CLICK_LISTENER));

        mediator.onServiceStateChanged(ServiceState.SESSION_INACTIVE);
        assertNull(mModel.get(TtcSessionProperties.ON_SAVE_TRACE_CLICK_LISTENER));
    }

    @Test
    public void testPauseEnabledForSessionAlreadyLiveOnCreation() {
        when(mService.isSessionActive()).thenReturn(true);
        when(mService.getSessionLifecycle()).thenReturn(SessionLifecycle.LIVE);
        createMediator();

        assertTrue(mModel.get(TtcSessionProperties.PAUSE_ENABLED));
    }

    @Test
    public void testPauseClickTogglesMute() {
        TtcSessionMediator mediator = createMediator();
        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);

        mModel.get(TtcSessionProperties.ON_PAUSE_CLICK_LISTENER).onClick(null);
        verify(mService).setMicMuted(true);
        // The model only changes once the native side reports it.
        assertFalse(mModel.get(TtcSessionProperties.MIC_MUTED));

        mediator.onMicMutedChanged(true);
        mModel.get(TtcSessionProperties.ON_PAUSE_CLICK_LISTENER).onClick(null);
        verify(mService).setMicMuted(false);
    }

    @Test
    public void testWaveformFollowsListening() {
        TtcSessionMediator mediator = createMediator();
        mediator.onServiceStateChanged(ServiceState.SESSION_ACTIVE);
        // Connecting.
        assertEquals(
                TtcWaveformView.Mode.IDLE, (int) mModel.get(TtcSessionProperties.WAVEFORM_MODE));

        setSessionLifecycle(SessionLifecycle.LIVE, mediator);
        assertEquals(
                TtcWaveformView.Mode.ACTIVE, (int) mModel.get(TtcSessionProperties.WAVEFORM_MODE));

        mediator.onMicMutedChanged(true);
        assertEquals(
                TtcWaveformView.Mode.IDLE, (int) mModel.get(TtcSessionProperties.WAVEFORM_MODE));
        mediator.onMicMutedChanged(false);
        assertEquals(
                TtcWaveformView.Mode.ACTIVE, (int) mModel.get(TtcSessionProperties.WAVEFORM_MODE));

        mediator.onError(0);
        assertEquals(
                TtcWaveformView.Mode.IDLE, (int) mModel.get(TtcSessionProperties.WAVEFORM_MODE));
    }

    @Test
    public void testWaveformListeningWhenLiveSessionAlreadyActiveOnCreation() {
        when(mService.isSessionActive()).thenReturn(true);
        setSessionLifecycle(SessionLifecycle.LIVE);
        createMediator();

        assertEquals(
                TtcWaveformView.Mode.ACTIVE, (int) mModel.get(TtcSessionProperties.WAVEFORM_MODE));
    }

    private void resolvePermissionRequest(int grantResult) {
        ArgumentCaptor<PermissionCallback> captor =
                ArgumentCaptor.forClass(PermissionCallback.class);
        verify(mWindowAndroid)
                .requestPermissions(
                        eq(new String[] {Manifest.permission.RECORD_AUDIO}), captor.capture());
        captor.getValue()
                .onRequestPermissionsResult(
                        new String[] {Manifest.permission.RECORD_AUDIO}, new int[] {grantResult});
    }
}
