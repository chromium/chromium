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
import org.chromium.chrome.browser.profiles.ProfileKeyedMap;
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
    private static final ProfileKeyedMap<NtpCustomizationPromoManager> sProfileMap =
            new ProfileKeyedMap<>(
                    ProfileKeyedMap.ProfileSelection.REDIRECTED_TO_ORIGINAL,
                    ProfileKeyedMap.noRequiredCleanupAction());

    private final Profile mProfile;

    // The number of NTPs that have been opened for this profile, including NTPs opened in its
    // off-the-record profiles.
    private int mNtpOpenedCount;
    private @SnackBarState int mState = SnackBarState.NOT_SET;

    // Caches the task Id of the window (activity) in which the theme tip bottom sheet was shown,
    // and the Snackbar should be shown in the same window.
    private int mTaskIdForRecreate;

    private static boolean sEnableForTesting;

    /** Sets whether to enable the customization bottom sheet for testing. */
    public static void setEnableForTesting(boolean enable) {
        sEnableForTesting = enable;
        ResettersForTesting.register(() -> sEnableForTesting = false);
    }

    /**
     * Returns the {@link NtpCustomizationPromoManager} for {@code profile}. Off-the-record profiles
     * share the instance of their original profile.
     */
    public static NtpCustomizationPromoManager getForProfile(Profile profile) {
        return sProfileMap.getForProfile(profile, NtpCustomizationPromoManager::new);
    }

    private NtpCustomizationPromoManager(Profile profile) {
        mProfile = profile;
    }

    /** Increments the number of NTPs that have been opened for this profile. */
    public void incrementNtpOpenedCount() {
        mNtpOpenedCount++;
    }

    /**
     * Returns whether to trigger the NTP theme tip bottom sheet showing.
     *
     * @param windowAndroid The instance of {@link WindowAndroid}
     * @param isLff Whether the current device is a large form factor (LFF) device.
     */
    public boolean canTriggerCustomizationBottomSheet(WindowAndroid windowAndroid, boolean isLff) {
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
        if (mNtpOpenedCount <= 1 || NtpCustomizationUtils.isThemeTipBottomSheetShown(mProfile)) {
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
    public boolean canShowCustomizationIph(Tab tab, WindowAndroid windowAndroid, boolean isLff) {
        if (!NtpCustomizationUtils.isNtpThemeEditableByUser(windowAndroid, isLff)) {
            return false;
        }

        if (tab.isIncognitoBranded()
                || !UrlUtilities.isNtpUrl(tab.getUrl())
                || NtpCustomizationUtils.getNtpBackgroundType() != NtpBackgroundType.DEFAULT) {
            return false;
        }

        // The IPH follows up on the theme tip bottom sheet and shares its cool down period.
        if (!NtpCustomizationUtils.isThemeTipBottomSheetShown(mProfile)) {
            return false;
        }

        long timestamp = NtpCustomizationUtils.getThemeTipBottomSheetShownTimestamp(mProfile);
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
     */
    public void maybeShowHomepageCustomizationSnackbarOnRecreate(
            Context context, SnackbarManager snackbarManager, int taskId) {
        if (mState != SnackBarState.PENDING_ON_RECREATE || mTaskIdForRecreate != taskId) {
            return;
        }

        showSnackBar(context, snackbarManager);
    }

    /**
     * Shows a homepage customization snackbar if the appearance bottom sheet is closed without
     * applying a new NTP theme.
     *
     * @param context The application context.
     * @param snackbarManager The {@link SnackbarManager} to display the snackbar.
     */
    public void maybeShowHomepageCustomizationSnackbarOnDismiss(
            Context context, SnackbarManager snackbarManager) {
        if (mState != SnackBarState.PROMO_OPEN) return;

        showSnackBar(context, snackbarManager);
    }

    private void showSnackBar(Context context, SnackbarManager snackbarManager) {
        mState = SnackBarState.SHOWN;
        NtpCustomizationUtils.setThemeSnackbarShown(mProfile, true);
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
     * @param newState The new state of the Snakcbar.
     * @param taskId The taskId of the current activity which updates the Snackbar state.
     */
    public void maybeUpdateShowThemeTipSnackbarState(@SnackBarState int newState, int taskId) {
        boolean forceBottomSheetShow =
                ChromeFeatureList.sNewTabPageCustomizationThemeDebugForceShowTipBottomSheet
                        .getValue();
        if ((mState == SnackBarState.SHOWN || NtpCustomizationUtils.isThemeSnackbarShown(mProfile))
                && !forceBottomSheetShow) {
            return;
        }

        if (newState == SnackBarState.PROMO_OPEN) {
            if (mState == SnackBarState.NOT_SET || forceBottomSheetShow) {
                mState = newState;
            }
        } else if (newState == SnackBarState.PENDING_ON_RECREATE) {
            if (mState == SnackBarState.PROMO_OPEN) {
                mState = newState;
                mTaskIdForRecreate = taskId;
            }
        }
    }

    /**
     * Drops all instances now and after the test, so that the next {@link #getForProfile} starts
     * from scratch.
     */
    public static void resetForTesting() {
        sProfileMap.destroy();
        ResettersForTesting.register(sProfileMap::destroy);
    }

    public @SnackBarState int getStateForTesting() {
        return mState;
    }

    public void setStateForTesting(@SnackBarState int state) {
        mState = state;
    }

    public int getTaskIdForRecreateForTesting() {
        return mTaskIdForRecreate;
    }

    public void setTaskIdForRecreateForTesting(int taskId) {
        mTaskIdForRecreate = taskId;
    }

    public void setNtpOpenedCountForTesting(int count) {
        mNtpOpenedCount = count;
    }
}
