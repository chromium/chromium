// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;

import androidx.annotation.MainThread;

import org.chromium.base.ResettersForTesting;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.ThreadUtils;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.ServiceImpl;
import org.chromium.chrome.browser.customtabs.CustomTabLauncherImpl;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncCoordinator;
import org.chromium.chrome.browser.ui.signin.FullscreenSigninAndHistorySyncConfig;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncCoordinator;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;

import java.util.function.Supplier;

/**
 * SigninAndHistorySyncActivityLauncherImpl creates the proper intent and then launches the {@link
 * SigninAndHistorySyncActivity} in different scenarios.
 */
@NullMarked
@ServiceImpl(SigninAndHistorySyncActivityLauncher.class)
public final class SigninAndHistorySyncActivityLauncherImpl
        implements SigninAndHistorySyncActivityLauncher {
    private static final String MY_ACCOUNT_URL = "https://myaccount.google.com/smartlink/home";

    private static @Nullable SigninAndHistorySyncActivityLauncher sLauncher;

    /** Singleton instance getter */
    @MainThread
    public static SigninAndHistorySyncActivityLauncher get() {
        ThreadUtils.assertOnUiThread();
        if (sLauncher == null) {
            sLauncher = new SigninAndHistorySyncActivityLauncherImpl();
        }
        return sLauncher;
    }

    public static void setLauncherForTest(SigninAndHistorySyncActivityLauncher launcher) {
        @Nullable SigninAndHistorySyncActivityLauncher oldValue = sLauncher;
        sLauncher = launcher;
        ServiceLoaderUtil.setInstanceForTesting(
                SigninAndHistorySyncActivityLauncher.class, launcher);
        ResettersForTesting.register(() -> sLauncher = oldValue);
    }

    public SigninAndHistorySyncActivityLauncherImpl() {}

    @Deprecated
    @Override
    public @Nullable Intent createBottomSheetSigninIntentOrShowErrorLegacy(
            Context context,
            Profile profile,
            BottomSheetSigninAndHistorySyncConfig config,
            @AccessPoint int accessPoint) {

        if (SigninAndHistorySyncCoordinator.canStartSigninAndHistorySyncOrShowError(
                context,
                profile,
                config.historyOptInMode,
                accessPoint,
                null,
                SigninAndHistorySyncCoordinator.SigninFlow.DEFAULT_SIGNIN)) {
            return SigninAndHistorySyncActivity.createIntent(context, config, accessPoint);
        }

        return null;
    }

    @MainThread
    @Override
    public BottomSheetSigninAndHistorySyncCoordinator
            createBottomSheetSigninCoordinatorAndObserveAddAccountResult(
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
        return BottomSheetSigninAndHistorySyncCoordinator.createAndObserveAddAccountResult(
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

    @Override
    public @Nullable Intent createFullscreenSigninIntent(
            Context context,
            Profile profile,
            FullscreenSigninAndHistorySyncConfig config,
            @SigninAccessPoint int signinAccessPoint) {
        if (SigninAndHistorySyncCoordinator.willShowSigninUi(
                        profile,
                        config.signinConfig.signinFlow,
                        config.signinConfig.selectedAccountEmail)
                || SigninAndHistorySyncCoordinator.willShowHistorySyncUi(
                        profile,
                        config.historyOptInMode,
                        config.signinConfig.signinFlow,
                        config.signinConfig.selectedAccountEmail)) {
            return SigninAndHistorySyncActivity.createIntentForFullscreenSignin(
                    context, config, signinAccessPoint);
        }
        return null;
    }

    @Override
    public @Nullable Intent createFullscreenSigninIntentOrShowError(
            Context context,
            Profile profile,
            FullscreenSigninAndHistorySyncConfig config,
            @SigninAccessPoint int signinAccessPoint) {
        if (SigninAndHistorySyncCoordinator.canStartSigninAndHistorySyncOrShowError(
                context,
                profile,
                config.historyOptInMode,
                signinAccessPoint,
                config.signinConfig.selectedAccountEmail,
                config.signinConfig.signinFlow)) {
            return SigninAndHistorySyncActivity.createIntentForFullscreenSignin(
                    context, config, signinAccessPoint);
        }
        return null;
    }

    @MainThread
    @Override
    public void openManageGoogleAccount(Context context) {
        new CustomTabLauncherImpl().openUrlInCct(context, MY_ACCOUNT_URL);
    }
}
