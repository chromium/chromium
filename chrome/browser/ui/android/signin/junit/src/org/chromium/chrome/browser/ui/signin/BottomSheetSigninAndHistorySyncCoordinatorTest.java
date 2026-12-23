// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.content.Intent;
import android.provider.Settings;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowToast;

import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.signin.services.AccountPreviewDataService;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtils;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtils.State;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtilsJni;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.NoAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.WithAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncCoordinator.Result;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerBottomSheetStrings;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncConfig;
import org.chromium.chrome.test.util.browser.signin.AccountManagerTestRule;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.widget.ToastManager;

import java.lang.ref.WeakReference;

/** Unit tests for {@link BottomSheetSigninAndHistorySyncCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
// The coordinator and the sign-in bottom sheet read these flags, and Robolectric has no default
// for them. The tests use the production defaults.
@DisableFeatures({
    SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS,
    SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2
})
public class BottomSheetSigninAndHistorySyncCoordinatorTest {
    private static final @SigninAccessPoint int ACCESS_POINT =
            SigninAccessPoint.SEND_TAB_TO_SELF_PROMO;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule
    public final AccountManagerTestRule mAccountManagerTestRule = new AccountManagerTestRule();

    @Mock private WindowAndroid mWindowAndroidMock;
    @Mock private ActivityResultTracker mActivityResultTrackerMock;
    @Mock private BottomSheetSigninAndHistorySyncCoordinator.ActivityDelegate mActivityDelegateMock;
    @Mock private BottomSheetSigninAndHistorySyncCoordinator.Delegate mDelegateMock;
    @Mock private DeviceLockActivityLauncher mDeviceLockActivityLauncherMock;
    @Mock private ProfileProvider mProfileProviderMock;
    @Mock private Profile mProfileMock;
    @Mock private BottomSheetController mBottomSheetControllerMock;
    @Mock private ModalDialogManager mModalDialogManagerMock;
    @Mock private SigninManager mSigninManagerMock;
    @Mock private AccountPreviewDataService mAccountPreviewDataServiceMock;
    @Mock private SigninMetricsUtils.Natives mSigninMetricsUtilsJniMock;

    private Activity mActivity;
    private BottomSheetSigninAndHistorySyncCoordinator mCoordinator;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);

        SigninMetricsUtilsJni.setInstanceForTesting(mSigninMetricsUtilsJniMock);
        IdentityServicesProvider.setSigninManagerForTesting(mSigninManagerMock);
        IdentityServicesProvider.setAccountPreviewDataServiceForTesting(
                mAccountPreviewDataServiceMock);
        // The coordinator takes the IdentityManager from the SigninManager.
        when(mSigninManagerMock.getIdentityManager())
                .thenReturn(mAccountManagerTestRule.getIdentityManager());
    }

    @After
    public void tearDown() {
        if (mCoordinator != null) {
            mCoordinator.destroy();
        }
        ShadowToast.reset();
        ToastManager.resetForTesting();
    }

    @Test
    public void testStartSigninFlow_noAccounts_addingAllowed_showsBottomSheet() {
        stubBottomSheetDependencies();
        final HistogramWatcher signinStartedWatcher =
                HistogramWatcher.newSingleRecordWatcher("Signin.SignIn.Started", ACCESS_POINT);

        startActivitylessSigninFlow();

        verify(mBottomSheetControllerMock).requestShowContent(any(), eq(true));
        verify(mDelegateMock, never()).onFlowComplete(any());
        assertFalse(wasCantAddAccountToastShown());
        signinStartedWatcher.assertExpected();
    }

    @Test
    public void testStartSigninFlow_noAccounts_addingBlocked_showsToastAndAborts() {
        when(mSigninManagerMock.canAddAccount()).thenReturn(false);
        final HistogramWatcher signinStartedWatcher =
                HistogramWatcher.newBuilder().expectNoRecords("Signin.SignIn.Started").build();

        startActivitylessSigninFlow();

        assertTrue(wasCantAddAccountToastShown());
        verify(mDelegateMock).onFlowComplete(Result.aborted());
        verify(mBottomSheetControllerMock, never()).requestShowContent(any(), anyBoolean());
        signinStartedWatcher.assertExpected();
    }

    @Test
    public void testLegacyFlow_noAccounts_addingAllowed_showsBottomSheet() {
        stubBottomSheetDependencies();
        final HistogramWatcher signinStartedWatcher =
                HistogramWatcher.newSingleRecordWatcher("Signin.SignIn.Started", ACCESS_POINT);

        startLegacySigninFlow();

        verify(mBottomSheetControllerMock).requestShowContent(any(), eq(true));
        verify(mDelegateMock, never()).onFlowComplete(any());
        assertFalse(wasCantAddAccountToastShown());
        signinStartedWatcher.assertExpected();
    }

    @Test
    public void testLegacyFlow_noAccounts_addingBlocked_showsToastAndAborts() {
        when(mSigninManagerMock.canAddAccount()).thenReturn(false);
        final HistogramWatcher signinStartedWatcher =
                HistogramWatcher.newBuilder().expectNoRecords("Signin.SignIn.Started").build();

        startLegacySigninFlow();

        assertTrue(wasCantAddAccountToastShown());
        verify(mDelegateMock).onFlowComplete(Result.aborted());
        verify(mBottomSheetControllerMock, never()).requestShowContent(any(), anyBoolean());
        signinStartedWatcher.assertExpected();
    }

    @Test
    public void testStartSigninFlow_noAccounts_noSigninMode_abortsWithoutToast() {
        startActivitylessSigninFlow(NoAccountSigninMode.NO_SIGNIN);

        verify(mDelegateMock).onFlowComplete(Result.aborted());
        // This mode doesn't read canAddAccount(), which would enroll the device in the field trial.
        verify(mSigninManagerMock, never()).canAddAccount();
        assertFalse(wasCantAddAccountToastShown());
    }

    @Test
    public void testStartSigninFlow_signinDisallowed_abortsAndAllowsRetry() {
        when(mSigninManagerMock.isSigninAllowed()).thenReturn(false);
        when(mSigninManagerMock.isSigninSupported(/* requireUpdatedPlayServices= */ false))
                .thenReturn(true);
        IdentityServicesProvider.setIdentityManagerForTesting(
                mAccountManagerTestRule.getIdentityManager());
        UserPrefs.setPrefServiceForTesting(mProfileMock, PrefService.createForTesting());
        final OneshotSupplierImpl<Profile> profileSupplier = new OneshotSupplierImpl<>();
        profileSupplier.set(mProfileMock);
        mCoordinator =
                BottomSheetSigninAndHistorySyncCoordinator.createAndObserveAddAccountResult(
                        mWindowAndroidMock,
                        mActivity,
                        mActivityResultTrackerMock,
                        mDelegateMock,
                        mDeviceLockActivityLauncherMock,
                        profileSupplier,
                        () -> mBottomSheetControllerMock,
                        () -> mModalDialogManagerMock,
                        () -> null,
                        ACCESS_POINT);

        BottomSheetSigninAndHistorySyncConfig disallowedConfig =
                new BottomSheetSigninAndHistorySyncConfig.Builder(
                                new AccountPickerBottomSheetStrings.Builder("Title").build(),
                                NoAccountSigninMode.BOTTOM_SHEET,
                                WithAccountSigninMode.DEFAULT_ACCOUNT_BOTTOM_SHEET,
                                HistorySyncConfig.OptInMode.NONE,
                                "History sync title",
                                "History sync subtitle")
                        .shouldShowSigninSnackbar(true)
                        .build();
        mCoordinator.startSigninFlow(disallowedConfig);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mDelegateMock).onFlowComplete(Result.aborted());
        verify(mBottomSheetControllerMock, never()).requestShowContent(any(), anyBoolean());

        // Coordinator state is reset so a later allowed flow can start cleanly.
        when(mSigninManagerMock.isSigninAllowed()).thenReturn(true);
        stubBottomSheetDependencies();
        mCoordinator.startSigninFlow(createConfig(NoAccountSigninMode.BOTTOM_SHEET));
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mBottomSheetControllerMock).requestShowContent(any(), eq(true));
    }

    @Test
    public void testAddAccount_noIntent_addAccountNotDisabled_opensSettings() {
        stubBottomSheetDependencies();
        startActivitylessSigninFlow();
        // canAddAccount() returns true, as with the DisableAddAccountWhenRestricted flag off.
        mAccountManagerTestRule.getAccountManagerFacade().setAddingAccountsAllowed(false);

        mCoordinator.addAccount();

        final Intent intent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(intent);
        assertEquals(Settings.ACTION_SYNC_SETTINGS, intent.getAction());
    }

    @Test
    public void testAddAccount_noIntent_addAccountDisabled_doesNotOpenSettings() {
        stubBottomSheetDependencies();
        startActivitylessSigninFlow();
        mAccountManagerTestRule.getAccountManagerFacade().setAddingAccountsAllowed(false);
        // With the DisableAddAccountWhenRestricted flag on, the restriction counts.
        when(mSigninManagerMock.canAddAccount()).thenReturn(false);
        final HistogramWatcher addAccountStateWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords("Signin.AddAccountState", State.REQUESTED, State.FAILED)
                        .build();

        mCoordinator.addAccount();

        assertNull(shadowOf(mActivity).getNextStartedActivity());
        addAccountStateWatcher.assertExpected();
    }

    /** Stubs what the coordinator needs to show the sign-in bottom sheet. */
    private void stubBottomSheetDependencies() {
        when(mWindowAndroidMock.getActivity()).thenReturn(new WeakReference<>(mActivity));
        when(mSigninManagerMock.canAddAccount()).thenReturn(true);
    }

    /** Starts the flow hosted by the access point's activity, with no account on the device. */
    private void startActivitylessSigninFlow() {
        startActivitylessSigninFlow(NoAccountSigninMode.BOTTOM_SHEET);
    }

    private void startActivitylessSigninFlow(@NoAccountSigninMode int noAccountSigninMode) {
        when(mSigninManagerMock.isSigninAllowed()).thenReturn(true);
        final OneshotSupplierImpl<Profile> profileSupplier = new OneshotSupplierImpl<>();
        profileSupplier.set(mProfileMock);
        mCoordinator =
                BottomSheetSigninAndHistorySyncCoordinator.createAndObserveAddAccountResult(
                        mWindowAndroidMock,
                        mActivity,
                        mActivityResultTrackerMock,
                        mDelegateMock,
                        mDeviceLockActivityLauncherMock,
                        profileSupplier,
                        () -> mBottomSheetControllerMock,
                        () -> mModalDialogManagerMock,
                        () -> null,
                        ACCESS_POINT);
        mCoordinator.startSigninFlow(createConfig(noAccountSigninMode));
        RobolectricUtil.runAllBackgroundAndUi();
    }

    /** Starts the flow hosted by the sign-in activity, with no account on the device. */
    private void startLegacySigninFlow() {
        when(mProfileProviderMock.getOriginalProfile()).thenReturn(mProfileMock);
        final OneshotSupplierImpl<ProfileProvider> profileProviderSupplier =
                new OneshotSupplierImpl<>();
        profileProviderSupplier.set(mProfileProviderMock);
        mCoordinator =
                new BottomSheetSigninAndHistorySyncCoordinator(
                        mWindowAndroidMock,
                        mActivity,
                        mActivityResultTrackerMock,
                        mActivityDelegateMock,
                        mDelegateMock,
                        mDeviceLockActivityLauncherMock,
                        profileProviderSupplier,
                        mBottomSheetControllerMock,
                        () -> mModalDialogManagerMock,
                        createConfig(NoAccountSigninMode.BOTTOM_SHEET),
                        ACCESS_POINT);
        RobolectricUtil.runAllBackgroundAndUi();
    }

    private static BottomSheetSigninAndHistorySyncConfig createConfig(
            @NoAccountSigninMode int noAccountSigninMode) {
        return new BottomSheetSigninAndHistorySyncConfig.Builder(
                        new AccountPickerBottomSheetStrings.Builder("Title").build(),
                        noAccountSigninMode,
                        WithAccountSigninMode.DEFAULT_ACCOUNT_BOTTOM_SHEET,
                        HistorySyncConfig.OptInMode.NONE,
                        "History sync title",
                        "History sync subtitle")
                .build();
    }

    private boolean wasCantAddAccountToastShown() {
        return ShadowToast.showedCustomToast(
                mActivity.getString(R.string.signin_cant_add_account_toast_message),
                R.id.toast_text);
    }
}
