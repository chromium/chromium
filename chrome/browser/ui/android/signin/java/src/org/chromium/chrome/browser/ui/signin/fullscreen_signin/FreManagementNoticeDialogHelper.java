// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin.fullscreen_signin;

import android.content.Context;

import androidx.annotation.IntDef;

import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.signin.services.SigninFlowTimestampsLogger;
import org.chromium.chrome.browser.signin.services.SigninFlowTimestampsLogger.Event;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.chrome.browser.signin.services.SigninManager.SignInCallback;
import org.chromium.chrome.browser.signin.services.SigninMetricsUtils;
import org.chromium.chrome.browser.ui.signin.ConfirmManagedSyncDataDialogCoordinator;
import org.chromium.components.signin.base.CoreAccountInfo;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.signin.metrics.SigninFunnelEvent;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/** Helper for showing management notice dialog and record metrics during the fre sign-in flow. */
@NullMarked
final class FreManagementNoticeDialogHelper {
    private static final String FRE_SIGNIN_EVENTS_NAME = "Signin.Android.FRESigninEvents";

    @IntDef({
        FRESigninEvents.CHECKING_MANAGED_STATUS,
        FRESigninEvents.SIGNING_IN_UNMANAGED,
        FRESigninEvents.SIGNIN_COMPLETE_UNMANAGED,
        FRESigninEvents.ACCEPTING_MANAGEMENT,
        FRESigninEvents.SIGNING_IN_MANAGED,
        FRESigninEvents.SIGNIN_COMPLETE_MANAGED,
        FRESigninEvents.SIGNIN_ABORTED_UNMANAGED,
        FRESigninEvents.SIGNIN_ABORTED_MANAGED,
    })
    @Retention(RetentionPolicy.SOURCE)
    private @interface FRESigninEvents {
        int CHECKING_MANAGED_STATUS = 0;
        int SIGNING_IN_UNMANAGED = 1;
        int SIGNIN_COMPLETE_UNMANAGED = 2;
        int ACCEPTING_MANAGEMENT = 3;
        int SIGNING_IN_MANAGED = 4;
        int SIGNIN_COMPLETE_MANAGED = 5;
        int SIGNIN_ABORTED_UNMANAGED = 6;
        int SIGNIN_ABORTED_MANAGED = 7;
        int NUM_ENTRIES = 8;
    }

    private FreManagementNoticeDialogHelper() {}

    private static class WrappedSigninCallback implements SignInCallback {
        private final @Nullable SignInCallback mWrappedCallback;

        public WrappedSigninCallback(@Nullable SignInCallback callback) {
            mWrappedCallback = callback;
        }

        @Override
        public void onSignInComplete() {
            if (mWrappedCallback != null) mWrappedCallback.onSignInComplete();
        }

        @Override
        public void onPrefsCommitted() {
            if (mWrappedCallback != null) mWrappedCallback.onPrefsCommitted();
        }

        @Override
        public void onSignInAborted() {
            if (mWrappedCallback != null) mWrappedCallback.onSignInAborted();
        }
    }

    /**
     * Performs signin after confirming account management with the user, if necessary. Also records
     * FRE metrics.
     *
     * <p>TODO(crbug.com/349787455): Do not record FRE metrics in the non-FRE fullscreen sign-in
     * flows.
     */
    static void checkAccountManagementAndSignIn(
            CoreAccountInfo coreAccountInfo,
            SigninManager signinManager,
            SigninFlowTimestampsLogger signinFlowLogger,
            @SigninAccessPoint int accessPoint,
            boolean isSigninForced,
            @Nullable SignInCallback callback,
            Context context,
            ModalDialogManager modalDialogManager,
            FullscreenSigninCoordinator.Delegate host) {
        if (signinManager.getUserAcceptedAccountManagement()) {
            SignInCallback wrappedCallback =
                    new WrappedSigninCallback(callback) {
                        @Override
                        public void onSignInComplete() {
                            recordFREEvent(FRESigninEvents.SIGNIN_COMPLETE_UNMANAGED);
                            super.onSignInComplete();
                        }

                        @Override
                        public void onSignInAborted() {
                            recordFREEvent(FRESigninEvents.SIGNIN_ABORTED_UNMANAGED);
                            super.onSignInAborted();
                        }
                    };
            recordFREEvent(FRESigninEvents.SIGNING_IN_UNMANAGED);
            signinManager.signin(
                    coreAccountInfo,
                    getSigninAccessPoint(accessPoint, isSigninForced),
                    wrappedCallback);
            return;
        }
        recordFREEvent(FRESigninEvents.CHECKING_MANAGED_STATUS);
        signinManager.isAccountManaged(
                coreAccountInfo,
                (Boolean isAccountManaged) -> {
                    onIsAccountManaged(
                            isAccountManaged,
                            coreAccountInfo,
                            signinManager,
                            signinFlowLogger,
                            accessPoint,
                            isSigninForced,
                            callback,
                            context,
                            modalDialogManager,
                            host);
                });
    }

    /**
     * Returns the access point to pass to {@link SigninManager#signin}. Forced sign-in is recorded
     * as {@link SigninAccessPoint#FORCED_SIGNIN} in `Signin.SignIn.Completed`, while funnel metrics
     * keep the original access point.
     *
     * <p>TODO(crbug.com/586803472): Stop overriding the access point to FORCED_SIGNIN in FRE.
     */
    private static @SigninAccessPoint int getSigninAccessPoint(
            @SigninAccessPoint int accessPoint, boolean isSigninForced) {
        return isSigninForced ? SigninAccessPoint.FORCED_SIGNIN : accessPoint;
    }

    private static void onIsAccountManaged(
            Boolean isAccountManaged,
            CoreAccountInfo coreAccountInfo,
            SigninManager signinManager,
            SigninFlowTimestampsLogger signinFlowLogger,
            @SigninAccessPoint int accessPoint,
            boolean isSigninForced,
            @Nullable SignInCallback callback,
            Context context,
            ModalDialogManager modalDialogManager,
            FullscreenSigninCoordinator.Delegate host) {
        final @SigninAccessPoint int signinAccessPoint =
                getSigninAccessPoint(accessPoint, isSigninForced);
        signinFlowLogger.recordTimestamp(Event.MANAGEMENT_STATUS_LOADED);
        if (!isAccountManaged) {
            SignInCallback wrappedCallback =
                    new WrappedSigninCallback(callback) {
                        @Override
                        public void onSignInComplete() {
                            recordFREEvent(FRESigninEvents.SIGNIN_COMPLETE_UNMANAGED);
                            super.onSignInComplete();
                        }

                        @Override
                        public void onSignInAborted() {
                            recordFREEvent(FRESigninEvents.SIGNIN_ABORTED_UNMANAGED);
                            super.onSignInAborted();
                        }
                    };
            recordFREEvent(FRESigninEvents.SIGNING_IN_UNMANAGED);
            signinManager.signin(coreAccountInfo, signinAccessPoint, wrappedCallback);
            return;
        }

        SignInCallback wrappedCallback =
                new WrappedSigninCallback(callback) {
                    @Override
                    public void onSignInAborted() {
                        recordFREEvent(FRESigninEvents.SIGNIN_ABORTED_MANAGED);
                        // If signin is aborted, we need to clear the account management acceptance,
                        // unless another account was signed in meanwhile, since the acceptance may
                        // now be that account's.
                        if (!signinManager.getIdentityManager().hasPrimaryAccount()) {
                            signinManager.setUserAcceptedAccountManagement(false);
                        }
                        super.onSignInAborted();
                    }

                    @Override
                    public void onSignInComplete() {
                        recordFREEvent(FRESigninEvents.SIGNIN_COMPLETE_MANAGED);
                        super.onSignInComplete();
                    }
                };

        boolean useNewNotice =
                ChromeFeatureList.isEnabled(ChromeFeatureList.ANDROID_NEW_MANAGEMENT_NOTICE);
        ConfirmManagedSyncDataDialogCoordinator.Listener listener =
                new ConfirmManagedSyncDataDialogCoordinator.Listener() {
                    @Override
                    public void onConfirm() {
                        SigninMetricsUtils.logSigninFunnelEvent(
                                accessPoint, SigninFunnelEvent.MANAGEMENT_NOTICE_ACCEPTED);
                        signinFlowLogger.onManagementNoticeAccepted();
                        signinManager.setUserAcceptedAccountManagement(true);
                        recordFREEvent(FRESigninEvents.SIGNING_IN_MANAGED);
                        signinManager.signin(coreAccountInfo, signinAccessPoint, wrappedCallback);
                    }

                    @Override
                    public void onCancel() {
                        SigninMetricsUtils.logSigninFunnelEvent(
                                accessPoint, SigninFunnelEvent.MANAGEMENT_NOTICE_DECLINED);
                        if (callback != null) callback.onSignInAborted();
                    }
                };

        recordFREEvent(FRESigninEvents.ACCEPTING_MANAGEMENT);
        if (useNewNotice) {
            host.displayManagementNotice(coreAccountInfo.getId(), listener);
        } else {
            new ConfirmManagedSyncDataDialogCoordinator(
                    context,
                    modalDialogManager,
                    listener,
                    signinManager.extractDomainName(coreAccountInfo.getEmail()));
        }
        signinFlowLogger.onManagementNoticeShown();
        SigninMetricsUtils.logSigninFunnelEvent(
                accessPoint, SigninFunnelEvent.MANAGEMENT_NOTICE_SHOWN);
    }

    private static void recordFREEvent(@FRESigninEvents int event) {
        RecordHistogram.recordEnumeratedHistogram(
                FRE_SIGNIN_EVENTS_NAME, event, FRESigninEvents.NUM_ENTRIES);
    }
}
