// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin.fullscreen_signin;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.notNull;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.signin.services.SigninFlowTimestampsLogger;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.signin.services.SigninManager.SignInCallback;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtils;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtilsJni;
import org.chromium.chrome.browser.ui.signin.ConfirmManagedSyncDataDialogCoordinator;
import org.chromium.components.signin.base.CoreAccountInfo;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.metrics.SigninFunnelEvent;
import org.chromium.google_apis.gaia.GaiaId;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modaldialog.ModalDialogProperties.Controller;
import org.chromium.ui.modelutil.PropertyModel;

/** Tests for {@link FreManagementNoticeDialogHelper}. */
@RunWith(BaseRobolectricTestRunner.class)
public class FreManagementNoticeDialogHelperTest {

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.LENIENT);

    @Mock private SigninManager mSigninManager;
    @Mock private IdentityManager mIdentityManager;
    @Mock private SigninFlowTimestampsLogger mTimestampLogger;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private FullscreenSigninCoordinator.Delegate mHost;
    @Mock private SigninMetricsUtils.Natives mSigninMetricsUtilsJniMock;
    @Mock private Context mContext;

    private final CoreAccountInfo mCoreAccountInfo =
            CoreAccountInfo.createFromEmailAndGaiaId("email@domain.com", new GaiaId("gaia-id"));
    private SignInCallback mCallback;
    private boolean mSignInCompleted;
    private boolean mSignInAborted;
    private boolean mIsAccountManaged;

    @Before
    public void setUp() {
        SigninMetricsUtilsJni.setInstanceForTesting(mSigninMetricsUtilsJniMock);
        when(mSigninManager.getIdentityManager()).thenReturn(mIdentityManager);
        when(mSigninManager.extractDomainName(mCoreAccountInfo.getEmail()))
                .thenReturn("domain.com");

        mCallback =
                new SignInCallback() {
                    @Override
                    public void onSignInComplete() {
                        mSignInCompleted = true;
                    }

                    @Override
                    public void onSignInAborted() {
                        mSignInAborted = true;
                    }
                };

        doAnswer(
                        (args) -> {
                            Callback<Boolean> cb = args.getArgument(1);
                            cb.onResult(mIsAccountManaged);
                            return null;
                        })
                .when(mSigninManager)
                .isAccountManaged(eq(mCoreAccountInfo), any());
    }

    private void checkAccountManagementAndSignIn() {
        checkAccountManagementAndSignIn(/* isSigninForced= */ false);
    }

    private void checkAccountManagementAndSignIn(boolean isSigninForced) {
        FreManagementNoticeDialogHelper.checkAccountManagementAndSignIn(
                mCoreAccountInfo,
                mSigninManager,
                mTimestampLogger,
                SigninAccessPoint.START_PAGE,
                isSigninForced,
                mCallback,
                mContext,
                mModalDialogManager,
                mHost);
    }

    /** Makes the notice displayed by the host get accepted or rejected as soon as it's shown. */
    private void respondToHostNotice(boolean accept) {
        doAnswer(
                        (args) -> {
                            ConfirmManagedSyncDataDialogCoordinator.Listener listener =
                                    args.getArgument(1);
                            if (accept) {
                                listener.onConfirm();
                            } else {
                                listener.onCancel();
                            }
                            return null;
                        })
                .when(mHost)
                .displayManagementNotice(eq(mCoreAccountInfo.getId()), any());
    }

    /** Makes {@link SigninManager#signin} complete or abort immediately. */
    private void respondToSignin(boolean succeed) {
        doAnswer(
                        (args) -> {
                            SignInCallback callback = args.getArgument(2);
                            if (succeed) {
                                callback.onSignInComplete();
                            } else {
                                callback.onSignInAborted();
                            }
                            return null;
                        })
                .when(mSigninManager)
                .signin(eq(mCoreAccountInfo), eq(SigninAccessPoint.START_PAGE), notNull());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_NEW_MANAGEMENT_NOTICE)
    public void testAccountManagementAccepted_SigninSucceeded() {
        mIsAccountManaged = true;
        @SigninAccessPoint int accessPoint = SigninAccessPoint.START_PAGE;
        doAnswer(
                        (args) -> {
                            PropertyModel propertyModel = args.getArgument(0);
                            Controller controller =
                                    propertyModel.get(ModalDialogProperties.CONTROLLER);
                            controller.onClick(
                                    propertyModel, ModalDialogProperties.ButtonType.POSITIVE);
                            return null;
                        })
                .when(mModalDialogManager)
                .showDialog(any(), anyInt());

        doAnswer(
                        (args) -> {
                            SignInCallback callback = args.getArgument(2);
                            callback.onSignInComplete();
                            return null;
                        })
                .when(mSigninManager)
                .signin(eq(mCoreAccountInfo), eq(accessPoint), notNull());

        FreManagementNoticeDialogHelper.checkAccountManagementAndSignIn(
                mCoreAccountInfo,
                mSigninManager,
                mTimestampLogger,
                accessPoint,
                /* isSigninForced= */ false,
                mCallback,
                mContext,
                mModalDialogManager,
                mHost);
        assertTrue(mSignInCompleted);
        assertFalse(mSignInAborted);
        verify(mSigninManager).setUserAcceptedAccountManagement(true);
        verify(mSigninMetricsUtilsJniMock)
                .logSigninFunnelEvent(accessPoint, SigninFunnelEvent.MANAGEMENT_NOTICE_SHOWN);
        verify(mSigninMetricsUtilsJniMock)
                .logSigninFunnelEvent(accessPoint, SigninFunnelEvent.MANAGEMENT_NOTICE_ACCEPTED);
        verify(mSigninMetricsUtilsJniMock, never())
                .logSigninFunnelEvent(accessPoint, SigninFunnelEvent.MANAGEMENT_NOTICE_DECLINED);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_NEW_MANAGEMENT_NOTICE)
    public void testAccountManagementAccepted_SigninAborted() {
        mIsAccountManaged = true;
        InOrder inOrder = inOrder(mSigninManager);
        @SigninAccessPoint int accessPoint = SigninAccessPoint.START_PAGE;
        doAnswer(
                        (args) -> {
                            PropertyModel propertyModel = args.getArgument(0);
                            Controller controller =
                                    propertyModel.get(ModalDialogProperties.CONTROLLER);
                            controller.onClick(
                                    propertyModel, ModalDialogProperties.ButtonType.POSITIVE);
                            return null;
                        })
                .when(mModalDialogManager)
                .showDialog(any(), anyInt());

        doAnswer(
                        (args) -> {
                            SignInCallback callback = args.getArgument(2);
                            callback.onSignInAborted();
                            return null;
                        })
                .when(mSigninManager)
                .signin(eq(mCoreAccountInfo), eq(accessPoint), notNull());

        FreManagementNoticeDialogHelper.checkAccountManagementAndSignIn(
                mCoreAccountInfo,
                mSigninManager,
                mTimestampLogger,
                accessPoint,
                /* isSigninForced= */ false,
                mCallback,
                mContext,
                mModalDialogManager,
                mHost);
        assertFalse(mSignInCompleted);
        assertTrue(mSignInAborted);
        inOrder.verify(mSigninManager).setUserAcceptedAccountManagement(true);
        inOrder.verify(mSigninManager).setUserAcceptedAccountManagement(false);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_NEW_MANAGEMENT_NOTICE)
    public void testAccountManagementRejected() {
        mIsAccountManaged = true;
        @SigninAccessPoint int accessPoint = SigninAccessPoint.START_PAGE;
        doAnswer(
                        (args) -> {
                            PropertyModel propertyModel = args.getArgument(0);
                            Controller controller =
                                    propertyModel.get(ModalDialogProperties.CONTROLLER);
                            controller.onDismiss(
                                    propertyModel, DialogDismissalCause.NEGATIVE_BUTTON_CLICKED);
                            return null;
                        })
                .when(mModalDialogManager)
                .showDialog(any(), anyInt());

        FreManagementNoticeDialogHelper.checkAccountManagementAndSignIn(
                mCoreAccountInfo,
                mSigninManager,
                mTimestampLogger,
                accessPoint,
                /* isSigninForced= */ false,
                mCallback,
                mContext,
                mModalDialogManager,
                mHost);
        assertFalse(mSignInCompleted);
        assertTrue(mSignInAborted);
        verify(mSigninManager, never()).setUserAcceptedAccountManagement(true);
        verify(mSigninManager, never()).signin(any(), anyInt(), any());
        verify(mSigninMetricsUtilsJniMock)
                .logSigninFunnelEvent(accessPoint, SigninFunnelEvent.MANAGEMENT_NOTICE_SHOWN);
        verify(mSigninMetricsUtilsJniMock)
                .logSigninFunnelEvent(accessPoint, SigninFunnelEvent.MANAGEMENT_NOTICE_DECLINED);
        verify(mSigninMetricsUtilsJniMock, never())
                .logSigninFunnelEvent(accessPoint, SigninFunnelEvent.MANAGEMENT_NOTICE_ACCEPTED);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_NEW_MANAGEMENT_NOTICE)
    public void testAccountNotManaged() {
        mIsAccountManaged = false;
        @SigninAccessPoint int accessPoint = SigninAccessPoint.START_PAGE;

        FreManagementNoticeDialogHelper.checkAccountManagementAndSignIn(
                mCoreAccountInfo,
                mSigninManager,
                mTimestampLogger,
                accessPoint,
                /* isSigninForced= */ false,
                mCallback,
                mContext,
                mModalDialogManager,
                mHost);
        verify(mSigninManager).signin(eq(mCoreAccountInfo), eq(accessPoint), notNull());
        verify(mSigninManager, never()).setUserAcceptedAccountManagement(anyBoolean());
        verify(mModalDialogManager, never()).showDialog(any(), anyInt());
        verify(mSigninMetricsUtilsJniMock, never()).logSigninFunnelEvent(anyInt(), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_NEW_MANAGEMENT_NOTICE)
    public void testNewNotice_AccountManagementAccepted_SigninSucceeded() {
        mIsAccountManaged = true;
        respondToHostNotice(/* accept= */ true);
        respondToSignin(/* succeed= */ true);

        checkAccountManagementAndSignIn();

        assertTrue(mSignInCompleted);
        assertFalse(mSignInAborted);
        verify(mSigninManager).setUserAcceptedAccountManagement(true);
        verify(mModalDialogManager, never()).showDialog(any(), anyInt());
        verify(mSigninMetricsUtilsJniMock)
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE, SigninFunnelEvent.MANAGEMENT_NOTICE_SHOWN);
        verify(mSigninMetricsUtilsJniMock)
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE, SigninFunnelEvent.MANAGEMENT_NOTICE_ACCEPTED);
        verify(mSigninMetricsUtilsJniMock, never())
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE, SigninFunnelEvent.MANAGEMENT_NOTICE_DECLINED);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_NEW_MANAGEMENT_NOTICE)
    public void testNewNotice_AccountManagementAccepted_SigninForced() {
        mIsAccountManaged = true;
        respondToHostNotice(/* accept= */ true);

        checkAccountManagementAndSignIn(/* isSigninForced= */ true);

        verify(mSigninManager)
                .signin(eq(mCoreAccountInfo), eq(SigninAccessPoint.FORCED_SIGNIN), notNull());
        verify(mSigninMetricsUtilsJniMock)
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE, SigninFunnelEvent.MANAGEMENT_NOTICE_SHOWN);
        verify(mSigninMetricsUtilsJniMock)
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE, SigninFunnelEvent.MANAGEMENT_NOTICE_ACCEPTED);
        verify(mSigninMetricsUtilsJniMock, never())
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE, SigninFunnelEvent.MANAGEMENT_NOTICE_DECLINED);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_NEW_MANAGEMENT_NOTICE)
    public void testNewNotice_AccountManagementAccepted_SigninAborted() {
        mIsAccountManaged = true;
        InOrder inOrder = inOrder(mSigninManager);
        respondToHostNotice(/* accept= */ true);
        respondToSignin(/* succeed= */ false);

        checkAccountManagementAndSignIn();

        assertFalse(mSignInCompleted);
        assertTrue(mSignInAborted);
        inOrder.verify(mSigninManager).setUserAcceptedAccountManagement(true);
        inOrder.verify(mSigninManager).setUserAcceptedAccountManagement(false);
        verify(mModalDialogManager, never()).showDialog(any(), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_NEW_MANAGEMENT_NOTICE)
    public void testNewNotice_SigninAbortedWithAnotherAccountSignedIn_KeepsAcceptance() {
        mIsAccountManaged = true;
        when(mIdentityManager.hasPrimaryAccount()).thenReturn(true);
        respondToHostNotice(/* accept= */ true);
        respondToSignin(/* succeed= */ false);

        checkAccountManagementAndSignIn();

        assertFalse(mSignInCompleted);
        assertTrue(mSignInAborted);
        verify(mSigninManager).setUserAcceptedAccountManagement(true);
        verify(mSigninManager, never()).setUserAcceptedAccountManagement(false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_NEW_MANAGEMENT_NOTICE)
    public void testNewNotice_AccountManagementRejected() {
        mIsAccountManaged = true;
        respondToHostNotice(/* accept= */ false);

        checkAccountManagementAndSignIn();

        assertFalse(mSignInCompleted);
        assertTrue(mSignInAborted);
        verify(mSigninManager, never()).setUserAcceptedAccountManagement(true);
        verify(mSigninManager, never()).signin(any(), anyInt(), any());
        verify(mModalDialogManager, never()).showDialog(any(), anyInt());
        verify(mSigninMetricsUtilsJniMock)
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE, SigninFunnelEvent.MANAGEMENT_NOTICE_SHOWN);
        verify(mSigninMetricsUtilsJniMock)
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE, SigninFunnelEvent.MANAGEMENT_NOTICE_DECLINED);
        verify(mSigninMetricsUtilsJniMock, never())
                .logSigninFunnelEvent(
                        SigninAccessPoint.START_PAGE, SigninFunnelEvent.MANAGEMENT_NOTICE_ACCEPTED);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_NEW_MANAGEMENT_NOTICE)
    public void testNewNotice_AccountNotManaged() {
        mIsAccountManaged = false;

        checkAccountManagementAndSignIn();

        verify(mSigninManager)
                .signin(eq(mCoreAccountInfo), eq(SigninAccessPoint.START_PAGE), notNull());
        verify(mSigninManager, never()).setUserAcceptedAccountManagement(anyBoolean());
        verify(mHost, never()).displayManagementNotice(any(), any());
        verify(mModalDialogManager, never()).showDialog(any(), anyInt());
        verify(mSigninMetricsUtilsJniMock, never()).logSigninFunnelEvent(anyInt(), anyInt());
    }
}
