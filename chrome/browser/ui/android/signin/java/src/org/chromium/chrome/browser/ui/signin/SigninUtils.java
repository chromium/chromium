// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.res.Configuration;
import android.net.Uri;
import android.provider.Browser;
import android.provider.Settings;
import android.text.TextUtils;
import android.view.View;

import androidx.browser.customtabs.CustomTabsIntent;

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.CustomTabsUiType;
import org.chromium.chrome.browser.customtabs.CustomTabsIntentUtils;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.signin.services.DisplayableProfileData;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.components.sync.UserActionableError;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.util.ColorUtils;
import org.chromium.ui.widget.Toast;

/** Helper functions for sign-in and accounts. */
@NullMarked
public final class SigninUtils {
    private static final int DUAL_PANES_HORIZONTAL_LAYOUT_MIN_WIDTH = 600;

    private SigninUtils() {}

    /**
     * Opens the device's Settings page with all accounts.
     *
     * @param activity Activity to use when starting the Activity.
     * @return Whether or not Android accepted the Intent.
     */
    public static boolean openDeviceSettingsForAllAccounts(Activity activity) {
        Intent intent = new Intent(Settings.ACTION_SYNC_SETTINGS);
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        return IntentUtils.safeStartActivity(activity, intent);
    }

    /**
     * Return the appropriate string for 'Continue as John Doe' button, given that
     * 'Continue as john.doe@example.com' is used as a fallback and certain accounts cannot have
     * their email address displayed. In such case, use 'Continue' instead.
     *
     * @param context The Android Context used to inflate the View.
     * @param profileData Cached DisplayableProfileData containing the full name and the email
     *         address.
     * @return Appropriate string for continueButton.
     */
    public static String getContinueAsButtonText(
            final Context context, DisplayableProfileData profileData) {
        if (!TextUtils.isEmpty(profileData.getGivenName())) {
            return context.getString(R.string.sync_promo_continue_as, profileData.getGivenName());
        }
        if (!TextUtils.isEmpty(profileData.getFullName())) {
            return context.getString(R.string.sync_promo_continue_as, profileData.getFullName());
        }
        if (!profileData.hasDisplayableEmailAddress()) {
            return context.getString(R.string.sync_promo_continue);
        }
        return context.getString(R.string.sync_promo_continue_as, profileData.getAccountEmail());
    }

    /** Returns the accessibility label for the account picker. */
    public static String getChooseAccountLabel(
            final Context context,
            DisplayableProfileData profileData,
            boolean isCurrentlySelected) {
        if (!isCurrentlySelected) {
            return getAccountLabelForNonSelectedAccount(profileData, context);
        }

        if (profileData.hasDisplayableEmailAddress()) {
            if (TextUtils.isEmpty(profileData.getFullName())) {
                return context.getString(
                        R.string.signin_account_picker_description_with_email,
                        profileData.getAccountEmail());
            }
            return context.getString(
                    R.string.signin_account_picker_description_with_name_and_email,
                    profileData.getFullName(),
                    profileData.getAccountEmail());
        }

        if (TextUtils.isEmpty(profileData.getFullName())) {
            return context.getString(
                    R.string.signin_account_picker_description_without_name_or_email);
        }
        return context.getString(
                R.string.signin_account_picker_description_with_name, profileData.getFullName());
    }

    private static String getAccountLabelForNonSelectedAccount(
            DisplayableProfileData profileData, Context context) {
        String fullName = profileData.getFullName();
        if (!profileData.hasDisplayableEmailAddress()) {
            return TextUtils.isEmpty(fullName) ? "" : fullName;
        }
        if (TextUtils.isEmpty(fullName)) {
            return profileData.getAccountEmail();
        }
        return context.getString(
                R.string.signin_account_label_for_non_selected_account,
                fullName,
                profileData.getAccountEmail());
    }

    public static View wrapInDialogWhenLargeLayout(View promoContentView) {
        return DialogWhenLargeContentLayout.wrapInDialogWhenLargeLayout(promoContentView);
    }

    /**
     * Returns whether dual panes horizontal layout can be used on full screen views (e.g. FRE or
     * Upgrade promo sub-views) given the configuration.
     */
    public static boolean shouldShowDualPanesHorizontalLayout(Context context) {
        Configuration configuration = context.getResources().getConfiguration();

        // Since the landscape view has two panes the minimum screenWidth to show it is set to
        // 600dp for phones.
        return configuration.orientation == Configuration.ORIENTATION_LANDSCAPE
                && configuration.screenWidthDp >= DUAL_PANES_HORIZONTAL_LAYOUT_MIN_WIDTH
                && !DialogWhenLargeContentLayout.shouldShowAsDialog(context);
    }

    public static String getContentDescriptionForIdentityDisc(
            Context context,
            @Nullable DisplayableProfileData profileData,
            @UserActionableError int identityError) {
        if (profileData == null) {
            return context.getString(R.string.accessibility_toolbar_btn_signed_out_identity_disc);
        }

        String userName = profileData.getFullNameOrFallbackName(context);
        if (profileData.hasDisplayableEmailAddress()) {
            String email = profileData.getAccountEmail();
            if (identityError != UserActionableError.NONE) {
                return context.getString(
                        R.string.accessibility_toolbar_btn_identity_disc_error_with_name_and_email,
                        userName,
                        email);
            }
            if (profileData.hasAiTierRing()) {
                return context.getString(
                        R.string
                                .accessibility_toolbar_btn_identity_disc_with_name_and_email_ai_tier,
                        userName,
                        email);
            }
            return context.getString(
                    R.string.accessibility_toolbar_btn_identity_disc_with_name_and_email,
                    userName,
                    email);
        }
        if (identityError != UserActionableError.NONE) {
            return context.getString(
                    R.string.accessibility_toolbar_btn_identity_disc_error_with_name, userName);
        }
        if (profileData.hasAiTierRing()) {
            return context.getString(
                    R.string.accessibility_toolbar_btn_identity_disc_with_name_ai_tier, userName);
        }
        return context.getString(
                R.string.accessibility_toolbar_btn_identity_disc_with_name, userName);
    }

    /**
     * Returns whether the account picker should be presented as a modal dialog rather than a bottom
     * sheet.
     *
     * @param context The context used to determine device form factor.
     */
    public static boolean shouldShowAccountPickerDialog(Context context) {
        return ChromeFeatureList.sAccountPickerDialog.isEnabled()
                && DeviceFormFactor.isNonMultiDisplayContextOnTablet(context);
    }

    /**
     * Opens an informational web page in a Chrome custom tab on top of the sign-in UI, so that the
     * user can return to the sign-in flow (e.g. the management notice) after reading it.
     *
     * <p>Unlike CustomTabActivity#showInfoPage(), which lives in the main Chrome target, this
     * routes through ChromeLauncherActivity and must only be called after First Run completes.
     *
     * @param context The context used to launch the custom tab.
     * @param url The URL of the web page. It must be a trusted, app-controlled URL starting with
     *     "https://". It is opened as-is.
     */
    public static void showInfoPage(Context context, String url) {
        assert url.startsWith("https://") : "URL must start with https://";
        CustomTabsIntent customTabsIntent =
                new CustomTabsIntent.Builder()
                        .setShowTitle(true)
                        .setColorScheme(
                                ColorUtils.inNightMode(context)
                                        ? CustomTabsIntent.COLOR_SCHEME_DARK
                                        : CustomTabsIntent.COLOR_SCHEME_LIGHT)
                        .build();
        Intent intent = customTabsIntent.intent;
        intent.setData(Uri.parse(url));
        intent.setPackage(context.getPackageName());
        intent.putExtra(CustomTabsIntentUtils.EXTRA_UI_TYPE, CustomTabsUiType.INFO_PAGE);
        intent.putExtra(Browser.EXTRA_APPLICATION_ID, context.getPackageName());
        if (ContextUtils.activityFromContext(context) == null) {
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        }
        IntentUtils.addTrustedIntentExtras(intent);
        IntentUtils.safeStartActivity(context, intent);
    }

    /**
     * Shows the toast that tells the user that the device doesn't allow adding accounts.
     *
     * @param context Context to use when showing the toast.
     */
    public static void showCantAddAccountToast(Context context) {
        Toast.makeText(context, R.string.signin_cant_add_account_toast_message, Toast.LENGTH_LONG)
                .show();
    }

    /**
     * Opens the device's Settings page with all accounts, unless adding accounts is disabled (see
     * {@link SigninManager#canAddAccount()}).
     *
     * @param activity Activity to use when starting the Activity.
     * @param signinManager The {@link SigninManager} that tells whether adding is blocked.
     */
    public static void openDeviceSettingsForAllAccountsUnlessBlocked(
            Activity activity, SigninManager signinManager) {
        if (!signinManager.canAddAccount()) {
            return;
        }
        openDeviceSettingsForAllAccounts(activity);
    }
}
