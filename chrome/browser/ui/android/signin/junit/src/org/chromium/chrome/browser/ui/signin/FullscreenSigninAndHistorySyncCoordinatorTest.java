// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin;

import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.View;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.Promise;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.privacy.settings.PrivacyPreferencesManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.signin.services.AccountPreviewDataService;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtils;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtilsJni;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.ui.signin.fullscreen_signin.FullscreenSigninLoadPoint;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncHelper;
import org.chromium.chrome.test.util.browser.signin.AccountManagerTestRule;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.components.externalauth.ExternalAuthUtils;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.metrics.SigninFunnelEvent;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.components.sync.SyncService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.google_apis.gaia.GaiaId;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;

/** Unit tests for {@link FullscreenSigninAndHistorySyncCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
// The coordinator and its child coordinators read these flags, and Robolectric has no default for
// them. The tests use the production defaults.
@DisableFeatures({
    SigninFeatures.FORCE_HISTORY_OPT_IN_SCREEN,
    SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS
})
public class FullscreenSigninAndHistorySyncCoordinatorTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public final AccountManagerTestRule mAccountManagerTestRule = new AccountManagerTestRule();

    @Mock private WindowAndroid mWindowAndroidMock;
    @Mock private ModalDialogManager mModalDialogManagerMock;
    @Mock private PrivacyPreferencesManager mPrivacyPreferencesManagerMock;
    @Mock private FullscreenSigninAndHistorySyncCoordinator.Delegate mDelegateMock;
    @Mock private DeviceLockActivityLauncher mDeviceLockActivityLauncherMock;
    @Mock private ProfileProvider mProfileProviderMock;
    @Mock private Profile mProfileMock;
    @Mock private SigninManager mSigninManagerMock;
    @Mock private SigninMetricsUtils.Natives mSigninMetricsUtilsJniMock;
    @Mock private Tracker mTrackerMock;
    @Mock private AccountPreviewDataService mAccountPreviewDataServiceMock;
    @Mock private ExternalAuthUtils mExternalAuthUtilsMock;
    @Mock private PrefService mPrefServiceMock;
    @Mock private SyncService mSyncServiceMock;
    @Mock private HistorySyncHelper mHistorySyncHelperMock;

    private final OneshotSupplierImpl<ProfileProvider> mProfileSupplier =
            new OneshotSupplierImpl<>();
    private final OneshotSupplierImpl<Boolean> mPolicyLoadListener = new OneshotSupplierImpl<>();
    private final SettableMonotonicObservableSupplier<Boolean> mChildAccountStatusSupplier =
            ObservableSuppliers.createMonotonic();
    private final Promise<Void> mNativeInitializationPromise = new Promise<>();

    private Activity mActivity;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);

        SigninMetricsUtilsJni.setInstanceForTesting(mSigninMetricsUtilsJniMock);
        IdentityServicesProvider.setSigninManagerForTesting(mSigninManagerMock);
        when(mSigninManagerMock.getIdentityManager())
                .thenReturn(mAccountManagerTestRule.getIdentityManager());
        HistorySyncHelper.setInstanceForTesting(mHistorySyncHelperMock);
        TrackerFactory.setTrackerForTests(mTrackerMock);

        when(mProfileProviderMock.getOriginalProfile()).thenReturn(mProfileMock);
        mProfileSupplier.set(mProfileProviderMock);

        when(mDelegateMock.getPolicyLoadListener()).thenReturn(mPolicyLoadListener);
        when(mDelegateMock.getChildAccountStatusSupplier()).thenReturn(mChildAccountStatusSupplier);
        when(mDelegateMock.getNativeInitializationPromise())
                .thenReturn(mNativeInitializationPromise);
    }

    @Test
    public void testDestroy_whenShouldCallTrackerDismissed_callsTrackerDismissed() {
        FullscreenSigninAndHistorySyncCoordinator coordinator =
                createCoordinator(/* shouldCallTrackerDismissed= */ true);

        coordinator.destroy();

        verify(mTrackerMock).dismissed(FeatureConstants.FULLSCREEN_SIGNIN_PROMO_FEATURE);
    }

    @Test
    public void testDestroy_whenShouldNotCallTrackerDismissed_doesNotCallTrackerDismissed() {
        FullscreenSigninAndHistorySyncCoordinator coordinator =
                createCoordinator(/* shouldCallTrackerDismissed= */ false);

        coordinator.destroy();

        verify(mTrackerMock, never()).dismissed(FeatureConstants.FULLSCREEN_SIGNIN_PROMO_FEATURE);
    }

    @Test
    public void testDisplayDeviceLockPage_resultCanceled_keepsSigninScreen() {
        FullscreenSigninAndHistorySyncCoordinator coordinator =
                createCoordinator(/* shouldCallTrackerDismissed= */ false);
        // The sign-in screen must be showing, so the result reaches a sign-in coordinator.
        assertNotNull(coordinator.getView().findViewById(R.id.fullscreen_signin));
        CoreAccountId accountId = new CoreAccountId(new GaiaId("gaia-id"));
        coordinator.displayDeviceLockPage(accountId);
        ArgumentCaptor<WindowAndroid.IntentCallback> callbackCaptor =
                ArgumentCaptor.forClass(WindowAndroid.IntentCallback.class);
        verify(mDeviceLockActivityLauncherMock)
                .launchDeviceLockActivity(
                        eq(mActivity),
                        eq(accountId),
                        eq(true),
                        eq(mWindowAndroidMock),
                        callbackCaptor.capture(),
                        eq(DeviceLockActivityLauncher.Source.FULLSCREEN_SIGNIN));

        callbackCaptor.getValue().onIntentCompleted(Activity.RESULT_CANCELED, null);

        verify(mDelegateMock, never()).onFlowComplete(any());
        assertNotNull(coordinator.getView().findViewById(R.id.fullscreen_signin));
    }

    @Test
    @EnableFeatures(SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS)
    public void testOnConfigurationChange_doesNotDuplicateMetrics() {
        setUpSigninScreenDependencies();

        mPolicyLoadListener.set(false);
        mChildAccountStatusSupplier.set(false);
        mNativeInitializationPromise.fulfill(null);

        HistogramWatcher signinStartedWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.SignIn.Started", SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO);

        FullscreenSigninAndHistorySyncCoordinator coordinator =
                createCoordinator(/* shouldCallTrackerDismissed= */ false);
        RobolectricUtil.runAllBackgroundAndUi();
        final View initialSigninView = coordinator.getView().findViewById(R.id.fullscreen_signin);
        assertNotNull(initialSigninView);

        signinStartedWatcher.assertExpected();
        verify(mSigninMetricsUtilsJniMock, times(1))
                .logSigninFunnelEvent(
                        SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO,
                        SigninFunnelEvent.PROMO_SHOWN_NO_ACCOUNT);

        coordinator.onConfigurationChange();
        RobolectricUtil.runAllBackgroundAndUi();

        final View updatedSigninView = coordinator.getView().findViewById(R.id.fullscreen_signin);
        assertNotNull(updatedSigninView);
        assertNotSame(initialSigninView, updatedSigninView);
        signinStartedWatcher.assertExpected();
        // Verify promo shown was not recorded again.
        verify(mSigninMetricsUtilsJniMock, times(1))
                .logSigninFunnelEvent(
                        SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO,
                        SigninFunnelEvent.PROMO_SHOWN_NO_ACCOUNT);
        // Verify the existing sign-in coordinator is bound to the newly inflated view.
        updatedSigninView.findViewById(R.id.signin_fre_dismiss_button).performClick();
        verify(mDelegateMock).onFlowComplete(SigninAndHistorySyncCoordinator.Result.aborted());
    }

    @Test
    public void testOnConfigurationChange_onHistorySyncScreen_rebindsHistorySyncScreen() {
        signIn();
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(true);
        final HistogramWatcher historySyncStartedWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.HistorySyncOptIn.Started",
                        SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO);
        final FullscreenSigninAndHistorySyncCoordinator coordinator =
                createCoordinator(/* shouldCallTrackerDismissed= */ false);
        final View initialHistorySyncView = coordinator.getView().findViewById(R.id.history_sync);
        assertNotNull(initialHistorySyncView);

        coordinator.onConfigurationChange();

        // A new history sync view is inflated and bound to the existing coordinator without
        // recording another start.
        final View updatedHistorySyncView = coordinator.getView().findViewById(R.id.history_sync);
        assertNotNull(updatedHistorySyncView);
        assertNotSame(initialHistorySyncView, updatedHistorySyncView);
        historySyncStartedWatcher.assertExpected();
        verify(mDelegateMock, never()).onFlowComplete(any());

        updatedHistorySyncView.findViewById(R.id.button_primary).performClick();
        verify(mHistorySyncHelperMock).setHistoryAndTabsSync(true);
        verify(mDelegateMock)
                .onFlowComplete(
                        new SigninAndHistorySyncCoordinator.Result(
                                /* hasSignedIn= */ false, /* hasOptedInHistorySync= */ true));
    }

    @Test
    public void testOnConfigurationChange_afterHistorySyncDismissed_doesNotShowHistorySync() {
        signIn();
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(true);
        final HistogramWatcher historySyncStartedWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Signin.HistorySyncOptIn.Started",
                        SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO);
        final FullscreenSigninAndHistorySyncCoordinator coordinator =
                createCoordinator(/* shouldCallTrackerDismissed= */ false);
        coordinator.dismissHistorySync(/* didSignOut= */ false, /* isHistorySyncAccepted= */ true);
        verify(mDelegateMock)
                .onFlowComplete(
                        new SigninAndHistorySyncCoordinator.Result(
                                /* hasSignedIn= */ false, /* hasOptedInHistorySync= */ true));

        // The activity can still get a configuration change while it's finishing.
        coordinator.onConfigurationChange();

        assertNull(coordinator.getView().findViewById(R.id.history_sync));
        historySyncStartedWatcher.assertExpected();
    }

    @Test
    public void testOnConfigurationChange_afterHistorySyncDismissedWithSignOut_doesNotCrash() {
        signIn();
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(true);
        final FullscreenSigninAndHistorySyncCoordinator coordinator =
                createCoordinator(/* shouldCallTrackerDismissed= */ false);
        mAccountManagerTestRule.getIdentityManager().setPrimaryAccount(null);
        coordinator.dismissHistorySync(/* didSignOut= */ true, /* isHistorySyncAccepted= */ false);

        // Recreating HistorySyncCoordinator after sign-out would throw in HistorySyncMediator.
        // The activity can still get a configuration change while it's finishing.
        coordinator.onConfigurationChange();

        assertNull(coordinator.getView().findViewById(R.id.history_sync));
    }

    @Test
    public void testOnConfigurationChange_afterFlowCompletedWithoutUi_doesNotShowSignin() {
        signIn();
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(false);
        final FullscreenSigninAndHistorySyncCoordinator coordinator =
                createCoordinator(/* shouldCallTrackerDismissed= */ false);
        verify(mDelegateMock)
                .onFlowComplete(
                        new SigninAndHistorySyncCoordinator.Result(
                                /* hasSignedIn= */ false, /* hasOptedInHistorySync= */ false));

        // The activity can still get a configuration change while it's finishing.
        coordinator.onConfigurationChange();

        assertNull(coordinator.getView().findViewById(R.id.fullscreen_signin));
    }

    @Test
    public void testHandleBackPress_onHistorySyncScreenAfterSignin_showsSigninScreen() {
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(true);
        final FullscreenSigninAndHistorySyncCoordinator coordinator =
                createCoordinator(/* shouldCallTrackerDismissed= */ false);
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotNull(coordinator.getView().findViewById(R.id.fullscreen_signin));

        // Signing in while the sign-in screen is shown advances to the history sync screen.
        signIn();
        assertNull(coordinator.getView().findViewById(R.id.fullscreen_signin));
        assertNotNull(coordinator.getView().findViewById(R.id.history_sync));

        coordinator.handleBackPress();

        assertNotNull(coordinator.getView().findViewById(R.id.fullscreen_signin));
        assertNull(coordinator.getView().findViewById(R.id.history_sync));
        verify(mDelegateMock, never()).onFlowComplete(any());
    }

    @Test
    public void testHandleBackPress_afterHistorySyncDismissed_doesNotShowSigninScreen() {
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(true);
        final FullscreenSigninAndHistorySyncCoordinator coordinator =
                createCoordinator(/* shouldCallTrackerDismissed= */ false);
        RobolectricUtil.runAllBackgroundAndUi();
        signIn();
        coordinator.dismissHistorySync(/* didSignOut= */ false, /* isHistorySyncAccepted= */ true);
        verify(mDelegateMock)
                .onFlowComplete(
                        new SigninAndHistorySyncCoordinator.Result(
                                /* hasSignedIn= */ true, /* hasOptedInHistorySync= */ true));

        // The activity can still receive a back press while it's finishing.
        coordinator.handleBackPress();

        assertNull(coordinator.getView().findViewById(R.id.fullscreen_signin));
        assertNull(coordinator.getView().findViewById(R.id.history_sync));
        verify(mDelegateMock, times(1)).onFlowComplete(any());
        verify(mSigninManagerMock, never()).signOut(anyInt());
    }

    @Test
    public void testHandleBackPress_afterFlowCompletedWithoutUi_doesNotSignOut() {
        signIn();
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(false);
        final FullscreenSigninAndHistorySyncCoordinator coordinator =
                createCoordinator(/* shouldCallTrackerDismissed= */ false);
        verify(mDelegateMock)
                .onFlowComplete(
                        new SigninAndHistorySyncCoordinator.Result(
                                /* hasSignedIn= */ false, /* hasOptedInHistorySync= */ false));

        // The activity can still receive a back press while it's finishing.
        coordinator.handleBackPress();

        assertNull(coordinator.getView().findViewById(R.id.fullscreen_signin));
        verify(mSigninManagerMock, never()).signOut(anyInt());
        verify(mDelegateMock, times(1)).onFlowComplete(any());
    }

    @Test
    public void testAdvanceToNextPage_afterBackPressFromHistorySync_showsHistorySyncScreen() {
        when(mHistorySyncHelperMock.shouldDisplayHistorySync()).thenReturn(true);
        final FullscreenSigninAndHistorySyncCoordinator coordinator =
                createCoordinator(/* shouldCallTrackerDismissed= */ false);
        RobolectricUtil.runAllBackgroundAndUi();
        signIn();
        coordinator.handleBackPress();
        assertNotNull(coordinator.getView().findViewById(R.id.fullscreen_signin));

        // Advance again, as the sign-in screen does through its delegate.
        coordinator.advanceToNextPage();

        assertNull(coordinator.getView().findViewById(R.id.fullscreen_signin));
        assertNotNull(coordinator.getView().findViewById(R.id.history_sync));
        verify(mDelegateMock, never()).onFlowComplete(any());
    }

    @Test
    public void testInitialLoadCompleted_recordsSlowestLoadPoint() {
        setUpSigninScreenDependencies();

        final HistogramWatcher loadCompletedWatcher =
                HistogramWatcher.newBuilder()
                        .expectAnyRecord("Signin.Timestamps.Android.Fullscreen.LoadCompleted")
                        .expectIntRecord(
                                "Signin.Android.Fullscreen.SlowestLoadPoint",
                                FullscreenSigninLoadPoint.POLICY_LOAD)
                        .build();

        mChildAccountStatusSupplier.set(false);
        mNativeInitializationPromise.fulfill(null);
        createCoordinator(/* shouldCallTrackerDismissed= */ false);
        RobolectricUtil.runAllBackgroundAndUi();

        // Policies are the last input to arrive, so they complete the initial load.
        mPolicyLoadListener.set(false);
        RobolectricUtil.runAllBackgroundAndUi();

        loadCompletedWatcher.assertExpected();
    }

    private void signIn() {
        mAccountManagerTestRule.addAccount(TestAccounts.AADC_ADULT_ACCOUNT);
        mAccountManagerTestRule
                .getIdentityManager()
                .setPrimaryAccount(TestAccounts.AADC_ADULT_ACCOUNT);
    }

    /** Sets up what the sign-in screen needs to finish its initial load. */
    private void setUpSigninScreenDependencies() {
        when(mExternalAuthUtilsMock.canUseGooglePlayServices()).thenReturn(true);
        ExternalAuthUtils.setInstanceForTesting(mExternalAuthUtilsMock);
        when(mSigninManagerMock.isSigninSupported(true)).thenReturn(true);
        UserPrefs.setPrefServiceForTesting(mProfileMock, mPrefServiceMock);
        when(mPrefServiceMock.getBoolean(Pref.SIGNIN_ALLOWED)).thenReturn(true);
        SyncServiceFactory.setInstanceForTesting(mSyncServiceMock);
        IdentityServicesProvider.setAccountPreviewDataServiceForTesting(
                mAccountPreviewDataServiceMock);
    }

    private FullscreenSigninAndHistorySyncCoordinator createCoordinator(
            boolean shouldCallTrackerDismissed) {
        FullscreenSigninAndHistorySyncConfig config =
                FullscreenSigninAndHistorySyncConfig.builder(
                                "title", "subtitle", "dismiss", "historyTitle", "historySubtitle")
                        .shouldCallTrackerDismissed(shouldCallTrackerDismissed)
                        .build();
        return new FullscreenSigninAndHistorySyncCoordinator(
                mWindowAndroidMock,
                mActivity,
                mModalDialogManagerMock,
                mProfileSupplier,
                mPrivacyPreferencesManagerMock,
                config,
                SigninAccessPoint.FULLSCREEN_SIGNIN_PROMO,
                mDelegateMock,
                /* activityStartTime= */ 0L,
                mDeviceLockActivityLauncherMock);
    }
}
