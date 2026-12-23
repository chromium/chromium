// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.enterprise.net;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.Callback;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.NoAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.WithAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinatorSupplier;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinatorSupplier.SupplierFlow;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncConfig;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerProvider;
import org.chromium.components.signin.AccountManagerFacade;
import org.chromium.components.signin.AccountManagerFacadeProvider;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.google_apis.gaia.GaiaId;
import org.chromium.ui.base.WindowAndroid;

import java.lang.ref.WeakReference;

/** Unit tests for {@link EnterpriseProxySigninBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
public class EnterpriseProxySigninBridgeTest {
    private static final CoreAccountId ACCOUNT_ID = new CoreAccountId(new GaiaId("test-gaia-id"));

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Tab mTab;
    @Mock private Profile mProfile;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private BottomSheetSigninAndHistorySyncCoordinator mCoordinator;
    @Mock private AccountManagerFacade mAccountManagerFacade;
    @Mock private Callback<Boolean> mCallback;
    @Mock private Callback<Boolean> mSecondCallback;
    @Captor private ArgumentCaptor<Callback<Boolean>> mCallbackCaptor;

    private final UnownedUserDataHost mUserDataHost = new UnownedUserDataHost();
    private final SettableMonotonicObservableSupplier<BottomSheetSigninAndHistorySyncCoordinator>
            mCoordinatorSupplier = ObservableSuppliers.createMonotonic();
    private EnterpriseProxySigninDelegate mDelegate;
    private ActivityController<Activity> mActivityController;
    private Activity mActivity;

    @Before
    public void setUp() {
        AccountManagerFacadeProvider.setInstanceForTests(mAccountManagerFacade);
        mDelegate = new EnterpriseProxySigninDelegate();

        mActivityController = Robolectric.buildActivity(Activity.class).setup();
        mActivity = mActivityController.get();
    }

    @After
    public void tearDown() {
        BottomSheetSigninAndHistorySyncCoordinatorSupplier.destroyForFlow(
                mCoordinatorSupplier, SupplierFlow.ENTERPRISE_PROXY);
        mCoordinatorSupplier.destroy();
        mUserDataHost.destroy();
    }

    private void stubInteractableTab() {
        when(mTab.isUserInteractable()).thenReturn(true);
        when(mTab.getProfile()).thenReturn(mProfile);
        when(mTab.getWindowAndroid()).thenReturn(mWindowAndroid);
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
    }

    private void stubBottomSheetController() {
        BottomSheetControllerProvider.setInstanceForTesting(mBottomSheetController);
    }

    private void attachEnterpriseProxyCoordinator() {
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(mUserDataHost);
        mCoordinatorSupplier.set(mCoordinator);
        BottomSheetSigninAndHistorySyncCoordinatorSupplier.attachForFlow(
                mUserDataHost, mCoordinatorSupplier, SupplierFlow.ENTERPRISE_PROXY);
        when(mCoordinator.getDelegate()).thenReturn(mDelegate);
    }

    @Test
    public void testStartSigninFlow_zeroAccounts_launchesBottomSheetWithoutSelectedAccount() {
        stubInteractableTab();
        stubBottomSheetController();
        attachEnterpriseProxyCoordinator();

        EnterpriseProxySigninBridge.startSigninFlow(mTab, /* selectedAccountId= */ null, mCallback);

        ArgumentCaptor<BottomSheetSigninAndHistorySyncConfig> configCaptor =
                ArgumentCaptor.forClass(BottomSheetSigninAndHistorySyncConfig.class);
        verify(mCoordinator).startSigninFlow(configCaptor.capture());
        BottomSheetSigninAndHistorySyncConfig config = configCaptor.getValue();
        assertEquals(NoAccountSigninMode.BOTTOM_SHEET, config.noAccountSigninMode);
        assertEquals(
                WithAccountSigninMode.DEFAULT_ACCOUNT_BOTTOM_SHEET, config.withAccountSigninMode);
        assertEquals(HistorySyncConfig.OptInMode.NONE, config.historyOptInMode);
        assertNull(config.selectedCoreAccountId);
        assertEquals(
                mActivity.getString(R.string.signin_account_picker_bottom_sheet_title),
                config.bottomSheetStrings.titleString);
        verify(mCallback, never()).onResult(any());

        mDelegate.onFlowComplete(
                new SigninAndHistorySyncCoordinator.Result(
                        /* hasSignedIn= */ true, /* hasOptedInHistorySync= */ false));
        verify(mCallback).onResult(true);
    }

    @Test
    public void testStartSigninFlow_withSelectedAccount_forwardsCoreAccountId() {
        stubInteractableTab();
        stubBottomSheetController();
        attachEnterpriseProxyCoordinator();

        EnterpriseProxySigninBridge.startSigninFlow(mTab, ACCOUNT_ID, mCallback);

        ArgumentCaptor<BottomSheetSigninAndHistorySyncConfig> configCaptor =
                ArgumentCaptor.forClass(BottomSheetSigninAndHistorySyncConfig.class);
        verify(mCoordinator).startSigninFlow(configCaptor.capture());
        assertEquals(ACCOUNT_ID, configCaptor.getValue().selectedCoreAccountId);
    }

    @Test
    public void testStartSigninFlow_dismissed_invokesCallbackWithFalseAndAllowsRetry() {
        stubInteractableTab();
        stubBottomSheetController();
        attachEnterpriseProxyCoordinator();

        EnterpriseProxySigninBridge.startSigninFlow(mTab, ACCOUNT_ID, mCallback);

        mDelegate.onFlowComplete(SigninAndHistorySyncCoordinator.Result.aborted());
        verify(mCallback).onResult(false);

        EnterpriseProxySigninBridge.startSigninFlow(mTab, ACCOUNT_ID, mSecondCallback);
        verify(mCoordinator, times(2)).startSigninFlow(any());
    }

    @Test
    public void testStartSigninFlow_synchronousAbort_invokesCallbackOnceAndAllowsRetry() {
        stubInteractableTab();
        stubBottomSheetController();
        attachEnterpriseProxyCoordinator();
        doAnswer(
                        invocation -> {
                            mDelegate.onFlowComplete(
                                    SigninAndHistorySyncCoordinator.Result.aborted());
                            return null;
                        })
                .when(mCoordinator)
                .startSigninFlow(any());

        EnterpriseProxySigninBridge.startSigninFlow(mTab, ACCOUNT_ID, mCallback);
        verify(mCallback, times(1)).onResult(false);

        EnterpriseProxySigninBridge.startSigninFlow(mTab, ACCOUNT_ID, mSecondCallback);
        verify(mSecondCallback, times(1)).onResult(false);
        verify(mCoordinator, times(2)).startSigninFlow(any());
    }

    @Test
    public void testStartSigninFlow_coordinatorDestroyed_invokesCallbackWithFalse() {
        stubInteractableTab();
        stubBottomSheetController();
        attachEnterpriseProxyCoordinator();

        EnterpriseProxySigninBridge.startSigninFlow(mTab, ACCOUNT_ID, mCallback);

        mDelegate.onSigninCoordinatorDestroyed();
        verify(mCallback).onResult(false);

        EnterpriseProxySigninBridge.startSigninFlow(mTab, ACCOUNT_ID, mSecondCallback);
        verify(mCoordinator, times(2)).startSigninFlow(any());
    }

    @Test
    public void testStartSigninFlow_reentrantWhileFlowInProgress_throwsAssertionError() {
        stubInteractableTab();
        stubBottomSheetController();
        attachEnterpriseProxyCoordinator();

        EnterpriseProxySigninBridge.startSigninFlow(mTab, ACCOUNT_ID, mCallback);
        assertThrows(
                AssertionError.class,
                () ->
                        EnterpriseProxySigninBridge.startSigninFlow(
                                mTab, ACCOUNT_ID, mSecondCallback));

        verify(mCoordinator, times(1)).startSigninFlow(any());
        verify(mCallback, never()).onResult(any());
        verify(mSecondCallback, never()).onResult(any());
    }

    @Test
    public void testStartSigninFlow_missingBottomSheetController_invokesCallbackWithFalse() {
        stubInteractableTab();
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(mUserDataHost);

        EnterpriseProxySigninBridge.startSigninFlow(mTab, ACCOUNT_ID, mCallback);
        verify(mCallback).onResult(false);
        verify(mCoordinator, never()).startSigninFlow(any());
    }

    @Test
    public void testStartSigninFlow_missingCoordinator_invokesCallbackWithFalse() {
        stubInteractableTab();
        stubBottomSheetController();
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(mUserDataHost);

        EnterpriseProxySigninBridge.startSigninFlow(mTab, ACCOUNT_ID, mCallback);
        verify(mCallback).onResult(false);
        verify(mCoordinator, never()).startSigninFlow(any());
    }

    @Test
    public void testStartSigninFlow_unexpectedCoordinatorDelegate_throwsAssertionError() {
        stubInteractableTab();
        stubBottomSheetController();
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(mUserDataHost);
        mCoordinatorSupplier.set(mCoordinator);
        BottomSheetSigninAndHistorySyncCoordinatorSupplier.attachForFlow(
                mUserDataHost, mCoordinatorSupplier, SupplierFlow.ENTERPRISE_PROXY);
        when(mCoordinator.getDelegate())
                .thenReturn(new BottomSheetSigninAndHistorySyncCoordinator.Delegate() {});

        assertThrows(
                AssertionError.class,
                () -> EnterpriseProxySigninBridge.startSigninFlow(mTab, ACCOUNT_ID, mCallback));
        verify(mCoordinator, never()).startSigninFlow(any());
    }

    @Test
    public void testStartSigninFlow_onlyOtherFlowAttached_invokesCallbackWithFalse() {
        stubInteractableTab();
        stubBottomSheetController();
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(mUserDataHost);
        SettableMonotonicObservableSupplier<BottomSheetSigninAndHistorySyncCoordinator>
                webSigninSupplier = ObservableSuppliers.createMonotonic();
        webSigninSupplier.set(mCoordinator);
        BottomSheetSigninAndHistorySyncCoordinatorSupplier.attachForFlow(
                mUserDataHost, webSigninSupplier, SupplierFlow.WEB_SIGNIN);
        try {
            EnterpriseProxySigninBridge.startSigninFlow(mTab, ACCOUNT_ID, mCallback);
            verify(mCallback).onResult(false);
            verify(mCoordinator, never()).startSigninFlow(any());
        } finally {
            BottomSheetSigninAndHistorySyncCoordinatorSupplier.destroyForFlow(
                    webSigninSupplier, SupplierFlow.WEB_SIGNIN);
            webSigninSupplier.destroy();
        }
    }

    @Test
    public void testStartSigninFlow_offTheRecordTab_invokesCallbackWithFalse() {
        when(mTab.isUserInteractable()).thenReturn(true);
        when(mTab.getProfile()).thenReturn(mProfile);
        when(mProfile.isOffTheRecord()).thenReturn(true);

        EnterpriseProxySigninBridge.startSigninFlow(mTab, ACCOUNT_ID, mCallback);

        verify(mCallback).onResult(false);
        verify(mCoordinator, never()).startSigninFlow(any());
    }

    @Test
    public void testStartSigninFlow_invalidTabOrActivity_invokesCallbackWithFalseSafely() {
        EnterpriseProxySigninBridge.startSigninFlow(/* tab= */ null, ACCOUNT_ID, mCallback);

        when(mTab.isUserInteractable()).thenReturn(false);
        EnterpriseProxySigninBridge.startSigninFlow(mTab, ACCOUNT_ID, mCallback);

        when(mTab.isUserInteractable()).thenReturn(true);
        when(mTab.getProfile()).thenReturn(mProfile);
        when(mTab.getWindowAndroid()).thenReturn(null);
        EnterpriseProxySigninBridge.startSigninFlow(mTab, ACCOUNT_ID, mCallback);

        when(mTab.getWindowAndroid()).thenReturn(mWindowAndroid);
        doReturn(new WeakReference<Activity>(null)).when(mWindowAndroid).getActivity();
        EnterpriseProxySigninBridge.startSigninFlow(mTab, ACCOUNT_ID, mCallback);

        verify(mCallback, times(4)).onResult(false);
        verify(mCoordinator, never()).startSigninFlow(any());
    }

    @Test
    public void testStartUpdateCredentialsFlow_forwardsSuccessAndFailureCallbacks() {
        stubInteractableTab();
        EnterpriseProxySigninBridge.startUpdateCredentialsFlow(mTab, ACCOUNT_ID, mCallback);

        verify(mAccountManagerFacade)
                .updateCredentials(eq(ACCOUNT_ID), eq(mActivity), mCallbackCaptor.capture());

        mCallbackCaptor.getValue().onResult(true);
        verify(mCallback).onResult(true);

        mCallbackCaptor.getValue().onResult(false);
        verify(mCallback).onResult(false);
    }

    @Test
    public void testStartUpdateCredentialsFlow_nonInteractableTab_invokesCallbackWithFalse() {
        when(mTab.isUserInteractable()).thenReturn(false);

        EnterpriseProxySigninBridge.startUpdateCredentialsFlow(mTab, ACCOUNT_ID, mCallback);

        verify(mCallback).onResult(false);
        verify(mAccountManagerFacade, never()).updateCredentials(any(), any(), any());
    }

    @Test
    public void testStartUpdateCredentialsFlow_offTheRecordTab_invokesCallbackWithFalse() {
        when(mTab.isUserInteractable()).thenReturn(true);
        when(mTab.getProfile()).thenReturn(mProfile);
        when(mProfile.isOffTheRecord()).thenReturn(true);

        EnterpriseProxySigninBridge.startUpdateCredentialsFlow(mTab, ACCOUNT_ID, mCallback);

        verify(mCallback).onResult(false);
        verify(mAccountManagerFacade, never()).updateCredentials(any(), any(), any());
    }

    @Test
    public void testStartUpdateCredentialsFlow_nullTabOrActivity_invokesCallbackWithFalse() {
        EnterpriseProxySigninBridge.startUpdateCredentialsFlow(
                /* tab= */ null, ACCOUNT_ID, mCallback);

        when(mTab.isUserInteractable()).thenReturn(true);
        when(mTab.getProfile()).thenReturn(mProfile);
        when(mTab.getWindowAndroid()).thenReturn(mWindowAndroid);
        doReturn(new WeakReference<Activity>(null)).when(mWindowAndroid).getActivity();
        EnterpriseProxySigninBridge.startUpdateCredentialsFlow(mTab, ACCOUNT_ID, mCallback);

        verify(mCallback, times(2)).onResult(false);
        verify(mAccountManagerFacade, never()).updateCredentials(any(), any(), any());
    }
}
