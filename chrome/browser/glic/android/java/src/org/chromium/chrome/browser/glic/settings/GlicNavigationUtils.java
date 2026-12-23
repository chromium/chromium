// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.glic.settings;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.os.Bundle;
import android.text.TextUtils;

import androidx.fragment.app.Fragment;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;

import org.chromium.base.ApplicationStatus;
import org.chromium.base.ContextUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.glic.R;
import org.chromium.chrome.browser.glic.actor_login.GlicActorLoginPermissionsFragment;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.NoAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig.WithAccountSigninMode;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerBottomSheetStrings;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncConfig;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.util.CustomTabLauncher;
import org.chromium.components.signin.AccountManagerFacadeProvider;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.content_public.browser.WebContents;

import java.util.function.Supplier;

/** Bridge between Java and native GLIC code to launch GLIC settings. */
@NullMarked
public class GlicNavigationUtils {
    public static final String EXTRA_HIGHLIGHT_FIELD =
            "org.chromium.chrome.browser.glic.highlight_field";
    public static final String FIELD_LOCATION_PERMISSION = "location_permission";
    public static final String FIELD_MICROPHONE_PERMISSION = "microphone_permission";
    public static final String FIELD_CAMERA_PERMISSION = "camera_permission";
    private static @Nullable Supplier<SigninAndHistorySyncActivityLauncher> sLauncherSupplier;
    private static @Nullable Supplier<CustomTabLauncher> sCustomTabLauncherSupplier;

    /**
     * Sets the launcher supplier used to trigger the bottom sheet sign-in and history sync flow.
     *
     * @param launcherSupplier The supplier for {@link SigninAndHistorySyncActivityLauncher}.
     */
    public static void setLauncher(
            Supplier<SigninAndHistorySyncActivityLauncher> launcherSupplier) {
        sLauncherSupplier = launcherSupplier;
    }

    private static @Nullable SigninAndHistorySyncActivityLauncher getLauncher() {
        return sLauncherSupplier != null ? sLauncherSupplier.get() : null;
    }

    /** Sets the supplier for the {@link CustomTabLauncher} used by the native FRE. */
    public static void setCustomTabLauncher(Supplier<CustomTabLauncher> customTabLauncherSupplier) {
        sCustomTabLauncherSupplier = customTabLauncherSupplier;
    }

    /** Sets the {@link CustomTabLauncher} supplier for testing. */
    public static void setCustomTabLauncherForTesting(
            @Nullable Supplier<CustomTabLauncher> customTabLauncherSupplier) {
        var oldValue = sCustomTabLauncherSupplier;
        sCustomTabLauncherSupplier = customTabLauncherSupplier;
        ResettersForTesting.register(() -> sCustomTabLauncherSupplier = oldValue);
    }

    /** Returns the {@link CustomTabLauncher} for the native FRE, if set. */
    public static @Nullable CustomTabLauncher getCustomTabLauncher() {
        return sCustomTabLauncherSupplier != null ? sCustomTabLauncherSupplier.get() : null;
    }

    /** Opens the GLIC settings page. */
    @CalledByNative
    static void showGlicSettings(
            @GlicSettingsPage int settingsPage, @JniType("std::string") String highlightField) {
        showGlicSettings(ContextUtils.getApplicationContext(), settingsPage, highlightField);
    }

    /**
     * Opens the GLIC settings page.
     *
     * @param context The {@link Context} used to start the settings activity.
     * @param settingsPage The GLIC settings page to open.
     * @param highlightField The preference to scroll to and highlight, or an empty string for none.
     */
    public static void showGlicSettings(
            Context context, @GlicSettingsPage int settingsPage, String highlightField) {
        SettingsNavigation settingsNavigation =
                SettingsNavigationFactory.createSettingsNavigation();
        Class<? extends Fragment> fragmentClass;
        switch (settingsPage) {
            case GlicSettingsPage.ACTOR_LOGIN_PERMISSIONS:
                fragmentClass = GlicActorLoginPermissionsFragment.class;
                break;
            case GlicSettingsPage.MAIN:
            default:
                fragmentClass = GlicSettings.class;
                break;
        }
        Bundle args = new Bundle();
        // An empty value names nothing and cannot be carried by a settings URL, which would force
        // the navigation off the URL path and leave the tab's URL stale.
        if (!TextUtils.isEmpty(highlightField)) {
            args.putString(EXTRA_HIGHLIGHT_FIELD, highlightField);
        }
        settingsNavigation.startSettings(context, fragmentClass, args);
    }

    /**
     * Opens the GLIC sign in bottomsheet.
     *
     * @param profile The current user Profile.
     * @param webContents The WebContents of the page that triggered the sign-in, if any.
     */
    @CalledByNative
    static void showSignIn(
            @JniType("Profile*") Profile profile,
            @JniType("content::WebContents*") @Nullable WebContents webContents) {
        Activity activity = null;
        if (webContents != null && webContents.getTopLevelNativeWindow() != null) {
            activity = webContents.getTopLevelNativeWindow().getActivity().get();
        }
        if (activity == null) {
            activity = ApplicationStatus.getLastTrackedFocusedActivity();
        }
        if (activity == null) {
            return;
        }

        IdentityManager identityManager =
                IdentityServicesProvider.get().getIdentityManager(profile);
        AccountInfo primaryAccount =
                identityManager != null ? identityManager.getPrimaryAccountInfo() : null;

        if (primaryAccount != null) {
            AccountManagerFacadeProvider.getInstance()
                    .updateCredentials(primaryAccount.getId(), activity, null);
            return;
        }

        SigninAndHistorySyncActivityLauncher launcher = getLauncher();
        if (launcher == null) {
            return;
        }

        String title =
                activity.getResources()
                        .getString(R.string.signin_account_picker_bottom_sheet_title);
        String subtitle =
                activity.getResources()
                        .getString(R.string.signin_account_picker_bottom_sheet_benefits_subtitle);
        AccountPickerBottomSheetStrings strings =
                new AccountPickerBottomSheetStrings.Builder(title)
                        .setSubtitleString(subtitle)
                        .build();

        String syncTitle = activity.getResources().getString(R.string.history_sync_title);
        String syncSubtitle = activity.getResources().getString(R.string.history_sync_subtitle);
        BottomSheetSigninAndHistorySyncConfig config =
                new BottomSheetSigninAndHistorySyncConfig.Builder(
                                strings,
                                NoAccountSigninMode.BOTTOM_SHEET,
                                WithAccountSigninMode.DEFAULT_ACCOUNT_BOTTOM_SHEET,
                                HistorySyncConfig.OptInMode.NONE,
                                syncTitle,
                                syncSubtitle)
                        .build();

        Intent intent =
                launcher.createBottomSheetSigninIntentOrShowErrorLegacy(
                        activity, profile, config, SigninAccessPoint.GLIC_LAUNCH_BUTTON);
        if (intent != null) {
            activity.startActivity(intent);
        }
    }
}
