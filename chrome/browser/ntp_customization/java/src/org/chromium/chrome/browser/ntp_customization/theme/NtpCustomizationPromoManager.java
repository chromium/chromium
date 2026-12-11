// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization.theme;

import android.content.Context;

import androidx.annotation.IntDef;

import org.chromium.base.CommandLine;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.TimeUtils;
import org.chromium.build.BuildConfig;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationConfigManager;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType;
import org.chromium.chrome.browser.ntp_customization.R;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.ui.base.WindowAndroid;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.time.Duration;

@NullMarked
/** Manager which handles the trigger logic of NTP customization promos, bottom sheet and IPH. */
public class NtpCustomizationPromoManager {
    @IntDef({
        SnackBarState.NOT_SET,
        SnackBarState.PROMO_OPEN,
        SnackBarState.PENDING_ON_RECREATE,
        SnackBarState.SHOWN,
        SnackBarState.NUM_ENTRIES
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface SnackBarState {
        int NOT_SET = 0;
        int PROMO_OPEN = 1;
        int PENDING_ON_RECREATE = 2;
        int SHOWN = 3;
        int NUM_ENTRIES = 4;
    }

    private static final long COOL_DOWN_PERIOD_MS = Duration.ofDays(7).toMillis();
    private static final int DURATION_MS = 5000;
    private static @SnackBarState int sState = SnackBarState.NOT_SET;

    // Caches the task Id of the window (activity) in which the theme tip bottom sheet was shown,
    // and the Snackbar should be shown in the same window.
    private static int sTaskIdForRecreate;

    private static boolean sEnableForTesting;

    /** Sets whether to enable the customization bottom sheet for testing. */
    public static void setEnableForTesting(boolean enable) {
        sEnableForTesting = enable;
        ResettersForTesting.register(() -> sEnableForTesting = false);
    }

    /**
     * Returns whether to trigger the NTP theme tip bottom sheet showing.
     *
     * @param profile The profile of the NTP.
     * @param windowAndroid The instance of {@link WindowAndroid}
     * @param isLff Whether the current device is a large form factor (LFF) device.
     * @param ntpOpenedCount The number of times that a NTP has been opened.
     */
    public static boolean canTriggerCustomizationBottomSheet(
            Profile profile, WindowAndroid windowAndroid, boolean isLff, int ntpOpenedCount) {
        CommandLine commandLine = CommandLine.getInstance();
        if (commandLine.hasSwitch(ChromeSwitches.DISABLE_NTP_THEME_PROMO_BOTTOM_SHEET_FOR_TESTING)
                || commandLine.hasSwitch(ChromeSwitches.NO_FIRST_RUN)) {
            return false;
        }

        if (!NtpCustomizationUtils.isNtpThemeEditableByUser(windowAndroid, isLff)) {
            return false;
        }

        if (BuildConfig.IS_FOR_TEST && !sEnableForTesting) {
            return false;
        }

        if (NtpCustomizationConfigManager.getInstance().getBackgroundType()
                != NtpBackgroundType.DEFAULT) {
            return false;
        }

        if (ChromeFeatureList.sNewTabPageCustomizationThemeDebugForceShowTipBottomSheet
                .getValue()) {
            return true;
        }

        // Triggers the bottom sheet if this bottom sheet hasn't been shown before and this isn't
        // the first time that a NTP is open. The bottom sheet is shown once per lifetime.
        if (ntpOpenedCount <= 1 || NtpCustomizationUtils.isThemeTipBottomSheetShown(profile)) {
            return false;
        }

        long lastApplyTime = NtpCustomizationUtils.getLastApplyThemeTimestampFromSharedPreference();
        if (lastApplyTime > 0
                && (TimeUtils.currentTimeMillis() - lastApplyTime) < COOL_DOWN_PERIOD_MS) {
            return false;
        }

        return true;
    }

    /**
     * Returns whether the theme customization IPH should be shown.
     *
     * @param tab The current {@link Tab}.
     * @param windowAndroid The instance of {@link WindowAndroid}
     * @param isLff Whether the current device is a large form factor (LFF) device.
     */
    public static boolean canShowCustomizationIph(
            Tab tab, WindowAndroid windowAndroid, boolean isLff) {
        if (!NtpCustomizationUtils.isNtpThemeEditableByUser(windowAndroid, isLff)) {
            return false;
        }

        if (tab.isIncognitoBranded()
                || !UrlUtilities.isNtpUrl(tab.getUrl())
                || NtpCustomizationUtils.getNtpBackgroundType() != NtpBackgroundType.DEFAULT) {
            return false;
        }

        // The IPH follows up on the theme tip bottom sheet and shares its cool down period.
        Profile profile = tab.getProfile();
        if (!NtpCustomizationUtils.isThemeTipBottomSheetShown(profile)) {
            return false;
        }

        long timestamp = NtpCustomizationUtils.getThemeTipBottomSheetShownTimestamp(profile);
        if (timestamp > 0 && TimeUtils.currentTimeMillis() - timestamp < COOL_DOWN_PERIOD_MS) {
            return false;
        }

        return true;
    }

    /**
     * Returns whether to trigger the customized NTP theme promo.
     *
     * @param windowAndroid The instance of {@link WindowAndroid}
     * @param isLff Whether the current device is a large form factor (LFF) device.
     */
    public static boolean canTriggerCustomizationPromo(WindowAndroid windowAndroid, boolean isLff) {
        return NtpCustomizationUtils.isNtpThemeEditableByUser(windowAndroid, isLff);
    }

    /**
     * Shows a homepage customization snackbar if a new theme was recently applied due to the theme
     * tip bottom sheet or the promo card has been shown.
     *
     * @param context The context to load the string resource.
     * @param snackbarManager The {@link SnackbarManager} to display the snackbar.
     * @param taskId The taskId of the current activity.
     * @param profile The profile of the current activity.
     */
    public static void maybeShowHomepageCustomizationSnackbarOnRecreate(
            Context context, SnackbarManager snackbarManager, int taskId, Profile profile) {
        if (sState != SnackBarState.PENDING_ON_RECREATE || sTaskIdForRecreate != taskId) {
            return;
        }

        showSnackBar(context, snackbarManager, profile);
    }

    /**
     * Shows a homepage customization snackbar if the appearance bottom sheet is closed without
     * applying a new NTP theme.
     *
     * @param context The application context.
     * @param snackbarManager The {@link SnackbarManager} to display the snackbar.
     * @param profile The profile of the current activity.
     */
    public static void maybeShowHomepageCustomizationSnackbarOnDismiss(
            Context context, SnackbarManager snackbarManager, Profile profile) {
        if (sState != SnackBarState.PROMO_OPEN) return;

        showSnackBar(context, snackbarManager, profile);
    }

    private static void showSnackBar(
            Context context, SnackbarManager snackbarManager, Profile profile) {
        sState = SnackBarState.SHOWN;
        NtpCustomizationUtils.setThemeSnackbarShown(profile, true);
        String messageText = context.getString(R.string.ntp_customization_theme_snackbar_text);
        Snackbar snackbar =
                Snackbar.make(
                                messageText,
                                null,
                                Snackbar.TYPE_NOTIFICATION,
                                Snackbar.UMA_NTP_THEME_TIP)
                        .setTextAppearance(R.style.TextAppearance_TextMedium_Primary)
                        .setDuration(DURATION_MS);
        snackbarManager.showSnackbar(snackbar);
    }

    /**
     * Updates the showing state of the NTP theme tip snackbar. If the snackbar has been shown
     * before, the state won't be changed.
     *
     * @param profile The profile of the current activity.
     * @param newState The new state of the Snakcbar.
     * @param taskId The taskId of the current activity which updates the Snackbar state.
     */
    public static void maybeUpdateShowThemeTipSnackbarState(
            Profile profile, @SnackBarState int newState, int taskId) {
        boolean forceBottomSheetShow =
                ChromeFeatureList.sNewTabPageCustomizationThemeDebugForceShowTipBottomSheet
                        .getValue();
        if ((sState == SnackBarState.SHOWN || NtpCustomizationUtils.isThemeSnackbarShown(profile))
                && !forceBottomSheetShow) {
            return;
        }

        if (newState == SnackBarState.PROMO_OPEN) {
            if (sState == SnackBarState.NOT_SET || forceBottomSheetShow) {
                sState = newState;
            }
        } else if (newState == SnackBarState.PENDING_ON_RECREATE) {
            if (sState == SnackBarState.PROMO_OPEN) {
                sState = newState;
                sTaskIdForRecreate = taskId;
            }
        }
    }

    public static void resetForTesting() {
        sState = SnackBarState.NOT_SET;
        sTaskIdForRecreate = 0;
    }

    public static @SnackBarState int getStateForTesting() {
        return sState;
    }

    public static void setStateForTesting(@SnackBarState int state) {
        @SnackBarState int oldValue = sState;
        sState = state;
        ResettersForTesting.register(() -> sState = oldValue);
    }

    public static int getTaskIdForRecreateForTesting() {
        return sTaskIdForRecreate;
    }

    public static void setTaskIdForRecreateForTesting(int taskId) {
        int oldValue = sTaskIdForRecreate;
        sTaskIdForRecreate = taskId;
        ResettersForTesting.register(() -> sTaskIdForRecreate = oldValue);
    }
}
