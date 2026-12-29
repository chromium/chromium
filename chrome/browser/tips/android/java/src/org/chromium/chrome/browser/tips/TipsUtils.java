// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tips;

import android.app.Activity;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.content.Context;
import android.content.Intent;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.provider.Settings;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ImageView;

import androidx.annotation.DrawableRes;
import androidx.annotation.IdRes;
import androidx.annotation.IntDef;
import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.ThreadUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProviderSupplier;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.notifications.channels.ChromeChannelDefinitions;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.tips.TipsPromoProperties.FeatureTipPromoData;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager.SnackbarController;
import org.chromium.chrome.browser.ui.signin.BottomSheetSigninAndHistorySyncConfig;
import org.chromium.chrome.browser.ui.signin.account_picker.AccountPickerBottomSheetStrings;
import org.chromium.chrome.browser.ui.signin.history_sync.HistorySyncConfig;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxyFactory;
import org.chromium.components.browser_ui.notifications.NotificationProxyUtils;
import org.chromium.components.browser_ui.notifications.channels.ChannelsInitializer;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.FeatureProperties;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.feature_engagement.UiFormat;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.base.WindowAndroid;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.TimeUnit;

/** Static utilities for Tips Notifications. */
@NullMarked
public class TipsUtils {
    /** The ratio of the logo image width to the screen width. */
    @VisibleForTesting public static final float LOGO_IMAGE_MAX_WIDTH_RATIO = 0.45f;

    /** The minimum number of hours the app must be backgrounded before showing the promo. */
    @VisibleForTesting public static final int APP_BACKGROUNDED_HOURS_FOR_PROMO = 4;

    /**
     * Prefix of the histogram recording the outcome of each foreground evaluation of the Tips
     * opt-in promo. Suffixed with {@link #TRIGGER_OUTCOME_COLD_START_SUFFIX} or {@link
     * #TRIGGER_OUTCOME_WARM_START_SUFFIX}.
     */
    @VisibleForTesting
    public static final String TRIGGER_OUTCOME_HISTOGRAM_PREFIX =
            "Notifications.Tips.OptInPromo.TriggerOutcome";

    @VisibleForTesting public static final String TRIGGER_OUTCOME_COLD_START_SUFFIX = ".ColdStart";
    @VisibleForTesting public static final String TRIGGER_OUTCOME_WARM_START_SUFFIX = ".WarmStart";

    /**
     * Why a foreground evaluation of the Tips opt-in promo did or did not request the sheet.
     * Recorded once per evaluation.
     *
     * <p>These values are persisted to logs. Entries should not be renumbered and numeric values
     * should never be reused.
     */
    // LINT.IfChange(TipsOptInPromoTriggerOutcome)
    @IntDef({
        TipsOptInPromoTriggerOutcome.SHOWN,
        TipsOptInPromoTriggerOutcome.SKIPPED_FOR_GLIC_PROMO,
        TipsOptInPromoTriggerOutcome.SKIPPED_FEATURE_DISABLED,
        TipsOptInPromoTriggerOutcome.SKIPPED_UNSUPPORTED_DEVICE,
        TipsOptInPromoTriggerOutcome.SKIPPED_APP_NOTIFICATIONS_DISABLED,
        TipsOptInPromoTriggerOutcome.SKIPPED_CHANNEL_ALREADY_CREATED,
        TipsOptInPromoTriggerOutcome.SKIPPED_ALREADY_ACCEPTED,
        TipsOptInPromoTriggerOutcome.SKIPPED_BACKGROUND_TIME_UNKNOWN,
        TipsOptInPromoTriggerOutcome.SKIPPED_BACKGROUND_TIME_TOO_SHORT,
        TipsOptInPromoTriggerOutcome.SKIPPED_SHOW_CAP_REACHED,
        TipsOptInPromoTriggerOutcome.SKIPPED_COOLDOWN_NOT_PASSED,
        TipsOptInPromoTriggerOutcome.SKIPPED_ACTIVITY_INVALID,
        TipsOptInPromoTriggerOutcome.SKIPPED_NULL_PROFILE,
        TipsOptInPromoTriggerOutcome.SKIPPED_BY_FEATURE_ENGAGEMENT,
        TipsOptInPromoTriggerOutcome.BOTTOM_SHEET_SUPPRESSED,
        TipsOptInPromoTriggerOutcome.SKIPPED_EXTERNAL_INTENT_LAUNCH,
        TipsOptInPromoTriggerOutcome.SKIPPED_PROFILE_SHUTDOWN,
        TipsOptInPromoTriggerOutcome.NUM_ENTRIES
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface TipsOptInPromoTriggerOutcome {
        int SHOWN = 0;
        int SKIPPED_FOR_GLIC_PROMO = 1;
        int SKIPPED_FEATURE_DISABLED = 2;
        int SKIPPED_UNSUPPORTED_DEVICE = 3;
        int SKIPPED_APP_NOTIFICATIONS_DISABLED = 4;
        int SKIPPED_CHANNEL_ALREADY_CREATED = 5;
        int SKIPPED_ALREADY_ACCEPTED = 6;
        int SKIPPED_BACKGROUND_TIME_UNKNOWN = 7;
        int SKIPPED_BACKGROUND_TIME_TOO_SHORT = 8;
        int SKIPPED_SHOW_CAP_REACHED = 9;
        int SKIPPED_COOLDOWN_NOT_PASSED = 10;
        int SKIPPED_ACTIVITY_INVALID = 11;
        int SKIPPED_NULL_PROFILE = 12;
        int SKIPPED_BY_FEATURE_ENGAGEMENT = 13;
        int BOTTOM_SHEET_SUPPRESSED = 14;
        int SKIPPED_EXTERNAL_INTENT_LAUNCH = 15;
        int SKIPPED_PROFILE_SHUTDOWN = 16;

        // Be sure to also update enums.xml when updating these values.
        int NUM_ENTRIES = 17;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/notifications/enums.xml:TipsNotificationsOptInPromoTriggerOutcome)

    // LINT.IfChange(TipsShownPrefs)
    public static final String ENHANCED_SAFE_BROWSING_SHOWN =
            "android.tips.notifications.esb_shown";
    public static final String QUICK_DELETE_SHOWN = "android.tips.notifications.quick_delete_shown";
    public static final String GOOGLE_LENS_SHOWN = "android.tips.notifications.lens_shown";
    public static final String BOTTOM_OMNIBOX_SHOWN =
            "android.tips.notifications.bottom_omnibox_shown";
    public static final String PASSWORD_AUTOFILL_SHOWN =
            "android.tips.notifications.password_autofill_shown";
    public static final String SIGNIN_SHOWN = "android.tips.notifications.signin_shown";
    public static final String CREATE_TAB_GROUP_SHOWN =
            "android.tips.notifications.create_tab_group_shown";
    public static final String CUSTOMIZE_MVT_SHOWN =
            "android.tips.notifications.customize_mvt_shown";
    public static final String RECENT_TABS_SHOWN = "android.tips.notifications.recent_tabs_shown";

    // LINT.ThenChange(//chrome/browser/tips/core/tips_prefs.cc:TipsShownPrefs)

    // Bumped on each eligibility clear/refresh so stale async lookups are discarded.
    private static int sOptInEligibilityVersion;

    /**
     * Assembles a {@link FeatureTipPromoData} object containing required UI and callback
     * information for the respective {@link TipsNotificationsFeatureType}'s promo'.
     *
     * @param context The Android {@link Context}.
     * @param featureType The {@link TipsNotificationsFeatureType} to show a promo for.
     * @param isUserSignedIn Whether the user is signed in, used for the Sign-in feature promo.
     */
    public static FeatureTipPromoData getFeatureTipPromoDataForType(
            Context context,
            @TipsNotificationsFeatureType int featureType,
            boolean isUserSignedIn) {
        final @StringRes int positiveButtonTextRes;
        final @StringRes int mainPageTitleRes;
        final @StringRes int mainPageDescriptionRes;
        final int mainPageLogoViewRes;
        final @StringRes int detailPageTitleRes;
        final List<String> detailPageSteps = new ArrayList<>();

        switch (featureType) {
            case TipsNotificationsFeatureType.ENHANCED_SAFE_BROWSING:
                positiveButtonTextRes = R.string.tips_promo_bottom_sheet_positive_button_text;
                mainPageTitleRes = R.string.tips_promo_bottom_sheet_title_esb;
                mainPageDescriptionRes = R.string.tips_promo_bottom_sheet_description_esb;
                mainPageLogoViewRes = R.drawable.tips_promo_esb_logo;
                detailPageTitleRes = R.string.tips_promo_bottom_sheet_title_esb;
                detailPageSteps.add(
                        context.getString(R.string.tips_promo_bottom_sheet_first_step_esb));
                detailPageSteps.add(
                        context.getString(R.string.tips_promo_bottom_sheet_second_step_esb));
                detailPageSteps.add(
                        context.getString(R.string.tips_promo_bottom_sheet_third_step_esb));
                break;
            case TipsNotificationsFeatureType.QUICK_DELETE:
                positiveButtonTextRes = R.string.tips_promo_bottom_sheet_positive_button_text;
                mainPageTitleRes = R.string.tips_promo_bottom_sheet_title_quick_delete;
                mainPageDescriptionRes = R.string.tips_promo_bottom_sheet_description_quick_delete;
                mainPageLogoViewRes = R.raw.tips_notifications_quick_delete_logo_anim;
                detailPageTitleRes = R.string.tips_promo_bottom_sheet_title_quick_delete_short;
                detailPageSteps.add(
                        context.getString(
                                R.string.tips_promo_bottom_sheet_first_step_quick_delete));
                detailPageSteps.add(
                        context.getString(
                                R.string.tips_promo_bottom_sheet_second_step_quick_delete));
                detailPageSteps.add(
                        context.getString(
                                R.string.tips_promo_bottom_sheet_third_step_quick_delete));
                break;
            case TipsNotificationsFeatureType.GOOGLE_LENS:
                positiveButtonTextRes = R.string.tips_promo_bottom_sheet_positive_button_text_lens;
                mainPageTitleRes = R.string.tips_promo_bottom_sheet_title_lens;
                mainPageDescriptionRes = R.string.tips_promo_bottom_sheet_description_lens;
                mainPageLogoViewRes = R.drawable.tips_promo_lens_logo;
                detailPageTitleRes = R.string.tips_promo_bottom_sheet_title_lens;
                detailPageSteps.add(
                        context.getString(R.string.tips_promo_bottom_sheet_first_step_lens));
                detailPageSteps.add(
                        context.getString(R.string.tips_promo_bottom_sheet_second_step_lens));
                detailPageSteps.add(
                        context.getString(R.string.tips_promo_bottom_sheet_third_step_lens));
                break;
            case TipsNotificationsFeatureType.BOTTOM_OMNIBOX:
                positiveButtonTextRes = R.string.tips_promo_bottom_sheet_positive_button_text;
                mainPageTitleRes = R.string.tips_promo_bottom_sheet_title_bottom_omnibox;
                mainPageDescriptionRes =
                        R.string.tips_promo_bottom_sheet_description_bottom_omnibox;
                mainPageLogoViewRes = R.drawable.tips_promo_bottom_omnibox_logo;
                detailPageTitleRes = R.string.tips_promo_bottom_sheet_title_bottom_omnibox_short;
                detailPageSteps.add(
                        context.getString(
                                R.string.tips_promo_bottom_sheet_first_step_bottom_omnibox));
                detailPageSteps.add(
                        context.getString(
                                R.string.tips_promo_bottom_sheet_second_step_bottom_omnibox));
                detailPageSteps.add(
                        context.getString(
                                R.string.tips_promo_bottom_sheet_third_step_bottom_omnibox));
                break;
            case TipsNotificationsFeatureType.PASSWORD_AUTOFILL:
                positiveButtonTextRes = R.string.tips_promo_bottom_sheet_positive_button_text_noop;
                mainPageTitleRes = R.string.tips_promo_bottom_sheet_title_password_autofill;
                mainPageDescriptionRes =
                        R.string.tips_promo_bottom_sheet_description_password_autofill;
                mainPageLogoViewRes = R.drawable.tips_promo_password_autofill_logo;
                detailPageTitleRes = R.string.tips_promo_bottom_sheet_title_password_autofill;
                detailPageSteps.add(
                        context.getString(
                                R.string.tips_promo_bottom_sheet_first_step_password_autofill));
                detailPageSteps.add(
                        context.getString(
                                R.string.tips_promo_bottom_sheet_second_step_password_autofill));
                detailPageSteps.add(
                        context.getString(
                                R.string.tips_promo_bottom_sheet_third_step_password_autofill));
                break;
            case TipsNotificationsFeatureType.SIGNIN:
                positiveButtonTextRes =
                        isUserSignedIn
                                ? R.string.tips_promo_bottom_sheet_positive_button_text_noop
                                : R.string.signin_promo_signin;
                mainPageTitleRes =
                        isUserSignedIn
                                ? R.string.tips_promo_bottom_sheet_title_signin_signed_in
                                : R.string.educational_tip_sign_in_promo_title;
                mainPageDescriptionRes = R.string.educational_tip_sign_in_promo_description;
                mainPageLogoViewRes = R.drawable.tips_promo_signin_logo;
                detailPageTitleRes = R.string.sign_in_to_chrome;
                detailPageSteps.add(
                        context.getString(R.string.tips_promo_bottom_sheet_first_step_signin));
                detailPageSteps.add(
                        context.getString(R.string.tips_promo_bottom_sheet_second_step_signin));
                detailPageSteps.add(
                        context.getString(R.string.tips_promo_bottom_sheet_third_step_signin));
                break;
            case TipsNotificationsFeatureType.CREATE_TAB_GROUPS:
                positiveButtonTextRes =
                        R.string.tips_promo_bottom_sheet_positive_button_text_try_now;
                mainPageTitleRes = R.string.educational_tip_tab_group_title;
                mainPageDescriptionRes = R.string.educational_tip_tab_group_description;
                mainPageLogoViewRes = R.drawable.tips_promo_create_tab_groups_logo;
                detailPageTitleRes = R.string.educational_tip_tab_group_title;
                detailPageSteps.add(
                        context.getString(
                                R.string.tips_promo_bottom_sheet_first_step_create_tab_groups));
                detailPageSteps.add(
                        context.getString(
                                R.string.tips_promo_bottom_sheet_second_step_create_tab_groups));
                detailPageSteps.add(
                        context.getString(
                                R.string.tips_promo_bottom_sheet_third_step_create_tab_groups));
                break;
            case TipsNotificationsFeatureType.CUSTOMIZE_MVT:
                positiveButtonTextRes = R.string.tips_promo_bottom_sheet_positive_button_text_noop;
                mainPageTitleRes = R.string.tips_promo_bottom_sheet_title_customize_mvt;
                mainPageDescriptionRes = R.string.tips_promo_bottom_sheet_description_customize_mvt;
                mainPageLogoViewRes = R.drawable.tips_promo_customize_mvt_logo;
                detailPageTitleRes = R.string.tips_promo_bottom_sheet_title_customize_mvt;
                detailPageSteps.add(
                        context.getString(
                                R.string.tips_promo_bottom_sheet_first_step_customize_mvt));
                detailPageSteps.add(
                        context.getString(
                                R.string.tips_promo_bottom_sheet_second_step_customize_mvt));
                detailPageSteps.add(
                        context.getString(
                                R.string.tips_promo_bottom_sheet_third_step_customize_mvt));
                break;
            case TipsNotificationsFeatureType.RECENT_TABS:
                positiveButtonTextRes =
                        R.string.tips_promo_bottom_sheet_positive_button_text_recent_tabs;
                mainPageTitleRes = R.string.tips_promo_bottom_sheet_title_recent_tabs;
                mainPageDescriptionRes = R.string.tips_promo_bottom_sheet_description_recent_tabs;
                mainPageLogoViewRes = R.drawable.tips_promo_recent_tabs_logo;
                detailPageTitleRes = R.string.tips_promo_bottom_sheet_title_recent_tabs;
                detailPageSteps.add(
                        context.getString(R.string.tips_promo_bottom_sheet_first_step_recent_tabs));
                detailPageSteps.add(
                        context.getString(
                                R.string.tips_promo_bottom_sheet_second_step_recent_tabs));
                detailPageSteps.add(
                        context.getString(R.string.tips_promo_bottom_sheet_third_step_recent_tabs));
                break;
            default:
                assert false : "Invalid feature type: " + featureType;

                positiveButtonTextRes = Resources.ID_NULL;
                mainPageTitleRes = Resources.ID_NULL;
                mainPageDescriptionRes = Resources.ID_NULL;
                mainPageLogoViewRes = Resources.ID_NULL;
                detailPageTitleRes = Resources.ID_NULL;
        }

        return new FeatureTipPromoData(
                context.getString(positiveButtonTextRes),
                context.getString(mainPageTitleRes),
                context.getString(mainPageDescriptionRes),
                mainPageLogoViewRes,
                context.getString(detailPageTitleRes),
                detailPageSteps);
    }

    /**
     * Entry point for tips notifications. Call once per tabbed browser window during deferred
     * startup.
     *
     * <p>Tips notifications are posted by the native notification scheduler a few hours after they
     * are scheduled. Once the profile is available, this keeps the pending notification in sync
     * with the current state:
     *
     * <ul>
     *   <li>If tips notifications are enabled and supported on this device, schedules (or
     *       reschedules) a notification for the best eligible tip, then repeats every hour while
     *       the window is alive, so the notification keeps being pushed back while the user is
     *       still active in Chrome.
     *   <li>Otherwise, cancels any pending tips notification, e.g. after the feature was disabled.
     * </ul>
     *
     * <p>Each call starts its own hourly rescheduling loop for the given window, so avoid calling
     * it more than once per window.
     *
     * @param profileProviderSupplier The supplier for the current {@link ProfileProvider}.
     * @param windowAndroid The window whose lifetime bounds the hourly rescheduling, and from which
     *     Java-only eligibility signals are read.
     */
    public static void scheduleOrCancelTipsNotification(
            OneshotSupplier<ProfileProvider> profileProviderSupplier, WindowAndroid windowAndroid) {
        profileProviderSupplier.onAvailable(
                (provider) -> {
                    Profile profile = provider.getOriginalProfile();
                    if (profile.shutdownStarted()) return;

                    if (!isTipsNotificationsFeatureAvailable()) {
                        TipsSchedulerBridge.removePendingNotifications(profile);
                        return;
                    }

                    if (ChromeFeatureList.sTipsSelfServiceResetFeatureTipShown.getValue()) {
                        clearFeatureTipShownPrefs(profile);
                    }
                    maybeScheduleTipsNotification(profile, windowAndroid);
                });
    }

    /** Returns whether tips notifications are enabled and supported on this device. */
    private static boolean isTipsNotificationsFeatureAvailable() {
        return ChromeFeatures.AndroidTipsNotifications.isEnabled() && isSupportedDeviceType();
    }

    private static void maybeScheduleTipsNotification(
            Profile profile, WindowAndroid windowAndroid) {
        // This may run from the delayed reschedule task below, by which point the profile may
        // have started shutting down. Avoid passing it across JNI in that case.
        if (profile.shutdownStarted() || windowAndroid.isDestroyed()) return;

        // Once every tip has been shown there is nothing left to schedule, so stop here. This also
        // ends the hourly rescheduling loop below for this window.
        if (!TipsSchedulerBridge.hasRemainingTips(profile)) return;

        Map<String, Float> customSignals = collectCustomSignals(windowAndroid);

        areTipsNotificationsEnabled(
                (enabled) -> {
                    // Only (re)schedule if the notification channel is enabled. The check above is
                    // asynchronous, so the profile or window may have gone away in the meantime.
                    if (!enabled || profile.shutdownStarted() || windowAndroid.isDestroyed()) {
                        return;
                    }

                    // This function includes rescheduling a notification if one is pending.
                    TipsSchedulerBridge.maybeScheduleNotification(profile, customSignals);
                    // Run this current function again in 1 hour since the scheduler will schedule
                    // a notification 4 hours out, so if the user is still active on Chrome then
                    // reschedule it. The remove call earlier in this function will remove all
                    // pending notifications and the new scheduling call acts as a reschedule. If
                    // the app is closed (user offline) with a post delayed task it will be torn
                    // down. Note that it is possible that when the notification is rescheduled,
                    // the usage criteria may have changed such that the user is no longer
                    // eligible to receive a notification.
                    WeakReference<WindowAndroid> windowAndroidRef =
                            new WeakReference<>(windowAndroid);
                    PostTask.postDelayedTask(
                            TaskTraits.UI_DEFAULT,
                            () -> {
                                WindowAndroid window = windowAndroidRef.get();
                                if (window != null && !window.isDestroyed()) {
                                    maybeScheduleTipsNotification(profile, window);
                                }
                            },
                            TimeUnit.HOURS.toMillis(1));
                });
    }

    /**
     * Gathers the Java-only runtime signals to pass across JNI. Self-service handlers contribute
     * their own signals via {@link TipsPromoHandler#getCustomSignals(WindowAndroid)}.
     */
    @VisibleForTesting
    static Map<String, Float> collectCustomSignals(WindowAndroid windowAndroid) {
        Map<String, Float> customSignals = new HashMap<>();
        // TODO(crbug.com/568415688): This seed exists only because the legacy (non self-service)
        // ranker path still requires the bottom omnibox status. With self-service enabled, the
        // bottom omnibox tip supplies this signal from BottomOmniboxTipsPromoHandler, and
        // handler-provided values below take precedence over this seed. Remove this seed and
        // isBottomOmniboxActive() once the legacy path is removed.
        customSignals.put(
                TipsSignalKeys.BOTTOM_OMNIBOX_STATUS,
                isBottomOmniboxActive(windowAndroid) ? 1.0f : 0.0f);
        customSignals.putAll(TipsPromoHandlerFactory.collectCustomSignals(windowAndroid));
        return customSignals;
    }

    /**
     * Returns whether the browser controls are bottom-anchored, defaulting to false (top) when no
     * {@link BrowserControlsStateProvider} is available.
     */
    private static boolean isBottomOmniboxActive(WindowAndroid windowAndroid) {
        BrowserControlsStateProvider provider =
                BrowserControlsStateProviderSupplier.getValueOrNullFrom(windowAndroid);
        return provider != null && provider.getControlsPosition() == ControlsPosition.BOTTOM;
    }

    /**
     * Clears the cached Magic Stack Tips opt-in eligibility pref synchronously without querying the
     * notification channel or native feature flags.
     */
    static void clearTipsNotificationsOptInEligibilityPref(
            SharedPreferencesManager sharedPreferences) {
        ThreadUtils.assertOnUiThread();
        sOptInEligibilityVersion++;
        writeOptInEligibilityPrefIfChanged(sharedPreferences, false);
    }

    /**
     * Refreshes the cached answer to whether the Magic Stack Tips notifications opt-in card can be
     * shown. Magic Stack ranking needs the answer synchronously, but the channel lookup is async.
     *
     * <p>Users who declined the opt-in sheet stay eligible, since a blocked channel still counts as
     * not enabled: the card is passive and is the only in-app way back after a decline. Users with
     * app notifications off are not eligible.
     *
     * @param sharedPreferences The {@link SharedPreferencesManager} to write the cached state to.
     */
    public static void updateTipsNotificationsOptInEligibilityPref(
            SharedPreferencesManager sharedPreferences) {
        ThreadUtils.assertOnUiThread();
        int version = ++sOptInEligibilityVersion;
        if (!isTipsNotificationsFeatureAvailable()) {
            writeOptInEligibilityPrefIfChanged(sharedPreferences, false);
            return;
        }

        // Accepting is permanent and acceptOptIn() already cleared the pref, so there is nothing
        // left to refresh.
        if (sharedPreferences.readBoolean(
                ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_PROMO_ACCEPTED, false)) {
            return;
        }

        if (!areAppNotificationsEnabled()) {
            writeOptInEligibilityPrefIfChanged(sharedPreferences, false);
            return;
        }

        areTipsNotificationsEnabled(
                (enabled) -> {
                    if (version != sOptInEligibilityVersion) return;
                    // Read again, since the user may have accepted during the lookup.
                    boolean accepted =
                            sharedPreferences.readBoolean(
                                    ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_PROMO_ACCEPTED,
                                    false);
                    writeOptInEligibilityPrefIfChanged(
                            sharedPreferences,
                            areAppNotificationsEnabled() && !enabled && !accepted);
                });
    }

    private static void writeOptInEligibilityPrefIfChanged(
            SharedPreferencesManager sharedPreferences, boolean eligible) {
        if (sharedPreferences.readBoolean(
                        ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, false)
                != eligible) {
            sharedPreferences.writeBoolean(
                    ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, eligible);
        }
    }

    /**
     * Check if both app-level and tips notifications are enabled.
     *
     * @param callback Callback to return the result.
     */
    public static void areTipsNotificationsEnabled(Callback<Boolean> callback) {
        if (!NotificationProxyUtils.areNotificationsEnabled()) {
            callback.onResult(false);
            return;
        }
        BaseNotificationManagerProxyFactory.create()
                .getNotificationChannel(
                        ChromeChannelDefinitions.ChannelId.TIPS_V2,
                        (channel) -> {
                            if (channel != null
                                    && channel.getImportance()
                                            != NotificationManager.IMPORTANCE_NONE) {
                                callback.onResult(true);
                            } else {
                                callback.onResult(false);
                            }
                        });
    }

    /**
     * Checks if the Tips notification channel has been created.
     *
     * @param callback Callback to return true if the channel exists, false otherwise.
     */
    public static void isTipsChannelCreated(Callback<Boolean> callback) {
        BaseNotificationManagerProxyFactory.create()
                .getNotificationChannel(
                        ChromeChannelDefinitions.ChannelId.TIPS_V2,
                        (NotificationChannel channel) -> callback.onResult(channel != null));
    }

    /**
     * Opts the user in to Tips notifications. Records the acceptance and creates the notification
     * channel if it doesn't exist. Notifications may still not be fully on afterwards, e.g. because
     * app-level notifications are off; callers should then send the user to the notification
     * settings with {@link #launchTipsNotificationsSettings(Context)} if their UI is still around.
     *
     * @param context The current context.
     * @param sharedPreferences The {@link SharedPreferencesManager} to record the acceptance in.
     * @param onComplete Called with whether Tips notifications are enabled once the opt-in is done.
     */
    public static void acceptOptIn(
            Context context,
            SharedPreferencesManager sharedPreferences,
            Callback<Boolean> onComplete) {
        sharedPreferences.writeBoolean(
                ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_PROMO_ACCEPTED, true);
        // Accepting opt-in immediately disqualifies the Magic Stack card.
        sharedPreferences.writeBoolean(
                ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, false);
        isTipsChannelCreated(
                channelExists -> {
                    if (!channelExists) {
                        // For first time opt-in, initialize the notification channel as enabled.
                        createNotificationChannel(context);
                    }

                    // Verify if notifications are fully enabled (both app-level and channel).
                    areTipsNotificationsEnabled(onComplete);
                });
    }

    /**
     * Shows the snackbar confirming that Tips notifications are on, with an action to manage them.
     *
     * @param context The current context.
     * @param snackbarManager The {@link SnackbarManager} to show the snackbar with.
     */
    public static void showOptInSnackbar(Context context, SnackbarManager snackbarManager) {
        snackbarManager.showSnackbar(
                Snackbar.make(
                                context.getString(R.string.tips_opt_in_snackbar_message),
                                new SnackbarController() {
                                    @Override
                                    public void onAction(@Nullable Object actionData) {
                                        launchTipsNotificationsSettings(context);
                                    }
                                },
                                Snackbar.TYPE_NOTIFICATION,
                                Snackbar.UMA_TIPS_OPT_IN)
                        .setAction(
                                context.getString(R.string.tips_opt_in_snackbar_action_text),
                                /* actionData= */ null));
    }

    /**
     * Launch the settings page for the Tips Notifications channel.
     *
     * @param context The current context.
     */
    public static void launchTipsNotificationsSettings(Context context) {
        // Make sure the channel is initialized before sending users to the settings.
        createNotificationChannel(context);
        context.startActivity(getNotificationSettingsIntent(context));
    }

    private static Intent getNotificationSettingsIntent(Context context) {
        Intent intent = new Intent();
        if (areAppNotificationsEnabled()) {
            intent.setAction(Settings.ACTION_CHANNEL_NOTIFICATION_SETTINGS);
            intent.putExtra(Settings.EXTRA_APP_PACKAGE, context.getPackageName());
            intent.putExtra(Settings.EXTRA_CHANNEL_ID, ChromeChannelDefinitions.ChannelId.TIPS_V2);
        } else {
            intent.setAction(Settings.ACTION_APP_NOTIFICATION_SETTINGS);
            intent.putExtra(Settings.EXTRA_APP_PACKAGE, context.getPackageName());
        }
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        return intent;
    }

    private static boolean areAppNotificationsEnabled() {
        return NotificationProxyUtils.areNotificationsEnabled();
    }

    private static void createNotificationChannel(Context context) {
        new ChannelsInitializer(
                        BaseNotificationManagerProxyFactory.create(),
                        ChromeChannelDefinitions.getInstance(),
                        context.getResources())
                .ensureInitialized(ChromeChannelDefinitions.ChannelId.TIPS_V2);
    }

    /**
     * @return Whether the opt-in promo should be always shown for testing tips.
     */
    public static boolean shouldAlwaysShowOptInPromo() {
        return ChromeFeatureList.sTipsSelfServiceAlwaysShowOptInPromo.getValue();
    }

    /**
     * Clears the "shown" prefs for every feature tip so each tip becomes eligible again.
     *
     * @param profile The current profile.
     */
    public static void clearFeatureTipShownPrefs(Profile profile) {
        UserPrefs.get(profile).setBoolean(ENHANCED_SAFE_BROWSING_SHOWN, false);
        UserPrefs.get(profile).setBoolean(QUICK_DELETE_SHOWN, false);
        UserPrefs.get(profile).setBoolean(GOOGLE_LENS_SHOWN, false);
        UserPrefs.get(profile).setBoolean(BOTTOM_OMNIBOX_SHOWN, false);
        UserPrefs.get(profile).setBoolean(PASSWORD_AUTOFILL_SHOWN, false);
        UserPrefs.get(profile).setBoolean(SIGNIN_SHOWN, false);
        UserPrefs.get(profile).setBoolean(CREATE_TAB_GROUP_SHOWN, false);
        UserPrefs.get(profile).setBoolean(CUSTOMIZE_MVT_SHOWN, false);
        UserPrefs.get(profile).setBoolean(RECENT_TABS_SHOWN, false);
    }

    /**
     * Scale the image logo for the bottom sheet by width based on orientation. The bottom sheet
     * logo images are designed for portrait mode to match parent width and when scaled for
     * landscape mode/split screen are too large. A ratio is applied based on the screen width to
     * scale it down to a reasonable size.
     *
     * @param context The current context.
     * @param configuration The current configuration of the device.
     * @param contentView The content view of the bottom sheet that holds the image.
     * @param logoRes The resource id of the image logo to be scaled.
     */
    public static void scaleBottomSheetImageLogoByWidth(
            Context context, Configuration configuration, View contentView, @IdRes int logoRes) {
        // While the logic does not need to be applied to LFFs, detection for tablets is
        // dependent on minimum width which is the same as the detection for landscape
        // mode and exclusion would nullify the effects, so this applies to all devices.
        int screenWidthDp = configuration.screenWidthDp;
        int screenWidthPixels = ViewUtils.dpToPx(context, screenWidthDp);
        ImageView logoView = contentView.findViewById(logoRes);
        ViewGroup.LayoutParams layoutParams = logoView.getLayoutParams();

        layoutParams.width =
                configuration.orientation == Configuration.ORIENTATION_LANDSCAPE
                        ? Math.round(screenWidthPixels * LOGO_IMAGE_MAX_WIDTH_RATIO)
                        : ViewGroup.LayoutParams.MATCH_PARENT;
        logoView.setLayoutParams(layoutParams);
    }

    /**
     * Get the background drawable resource for a step in the detail page based on its position in
     * the list.
     *
     * @param stepIndex The index of the step in the list.
     * @param stepCount The total number of steps in the list.
     * @return The background drawable resource id.
     */
    public static @DrawableRes int getDetailStepBackground(int stepIndex, int stepCount) {
        if (stepCount == 1) {
            return R.drawable.view_list_single_item_background;
        }
        if (stepIndex == 0) {
            return R.drawable.view_list_top_item_background;
        }
        if (stepIndex == stepCount - 1) {
            return R.drawable.view_list_bottom_item_background;
        }
        return R.drawable.view_list_normal_item_background;
    }

    /**
     * Assembles a {@link BottomSheetSigninAndHistorySyncConfig} for the account picker bottom sheet
     * used in the Sign-in feature flow.
     *
     * @param context The current context.
     */
    public static BottomSheetSigninAndHistorySyncConfig getAccountPickerBottomSheetConfig(
            Context context) {
        String title = context.getString(R.string.signin_account_picker_bottom_sheet_title);
        String subtitle =
                context.getString(R.string.signin_account_picker_bottom_sheet_benefits_subtitle);
        AccountPickerBottomSheetStrings accountPickerBottomSheetStrings =
                new AccountPickerBottomSheetStrings.Builder(title)
                        .setSubtitleString(subtitle)
                        .build();
        return new BottomSheetSigninAndHistorySyncConfig.Builder(
                        accountPickerBottomSheetStrings,
                        BottomSheetSigninAndHistorySyncConfig.NoAccountSigninMode.BOTTOM_SHEET,
                        BottomSheetSigninAndHistorySyncConfig.WithAccountSigninMode
                                .DEFAULT_ACCOUNT_BOTTOM_SHEET,
                        HistorySyncConfig.OptInMode.OPTIONAL,
                        context.getString(R.string.history_sync_title),
                        context.getString(R.string.history_sync_subtitle))
                .build();
    }

    /**
     * Checks if the current device type is supported. Tips notifications are not designed for
     * Automotive, TV, XR, and Desktop form factors, but more specifically the activity used to
     * handle notification settings is not supported so the opt in should not be triggered.
     */
    public static boolean isSupportedDeviceType() {
        return !DeviceInfo.isAutomotive()
                && !DeviceInfo.isXr()
                && !DeviceInfo.isTV()
                && !DeviceInfo.isDesktop();
    }

    /**
     * @return The maximum number of times the tips opt-in promo can be shown.
     */
    public static int getMaxTipsOptInPromoShowCount() {
        return ChromeFeatureList.sAndroidTipsNotificationsV2MaxShowCount.getValue();
    }

    /** Returns the number of days to wait between showing the tips opt-in promo. */
    public static int getTipsOptInPromoCooldownDays() {
        return ChromeFeatureList.sAndroidTipsNotificationsV2CooldownDays.getValue();
    }

    /**
     * Checks criteria and potentially shows the Tips opt-in promo bottom sheet. Records the outcome
     * of the evaluation to {@link #TRIGGER_OUTCOME_HISTOGRAM_PREFIX}.
     *
     * @param activity The current {@link Activity}.
     * @param profile The current {@link Profile}, or null if unavailable.
     * @param bottomSheetController The system {@link BottomSheetController}.
     * @param snackbarManager The {@link SnackbarManager} to use.
     * @param sharedPreferences The {@link SharedPreferencesManager} to use.
     * @param timeSinceLastBackgroundedMs The time since the app was last backgrounded.
     * @param isColdStart Whether this is the first foreground since the activity was created.
     * @param onShowCallback Callback called when the coordinator is created and shown.
     */
    public static void maybeShowTipsOptInPromo(
            Activity activity,
            @Nullable Profile profile,
            BottomSheetController bottomSheetController,
            SnackbarManager snackbarManager,
            SharedPreferencesManager sharedPreferences,
            long timeSinceLastBackgroundedMs,
            boolean isColdStart,
            Callback<TipsOptInCoordinator> onShowCallback) {
        if (!ChromeFeatures.AndroidTipsNotifications.isEnabled()) {
            recordTipsOptInPromoTriggerOutcome(
                    TipsOptInPromoTriggerOutcome.SKIPPED_FEATURE_DISABLED, isColdStart);
            return;
        }
        if (!isSupportedDeviceType()) {
            recordTipsOptInPromoTriggerOutcome(
                    TipsOptInPromoTriggerOutcome.SKIPPED_UNSUPPORTED_DEVICE, isColdStart);
            return;
        }
        // Skip users with Chrome notifications off, since accepting would only send them to
        // system settings. Checked here to avoid the asynchronous channel lookup.
        if (!shouldAlwaysShowOptInPromo() && !areAppNotificationsEnabled()) {
            recordTipsOptInPromoTriggerOutcome(
                    TipsOptInPromoTriggerOutcome.SKIPPED_APP_NOTIFICATIONS_DISABLED, isColdStart);
            return;
        }

        TipsUtils.isTipsChannelCreated(
                (channelCreated) -> {
                    @TipsOptInPromoTriggerOutcome
                    int outcome =
                            getTipsOptInPromoEligibility(
                                    channelCreated, sharedPreferences, timeSinceLastBackgroundedMs);
                    if (outcome != TipsOptInPromoTriggerOutcome.SHOWN) {
                        recordTipsOptInPromoTriggerOutcome(outcome, isColdStart);
                        return;
                    }

                    if (!isActivityValid(activity)) {
                        recordTipsOptInPromoTriggerOutcome(
                                TipsOptInPromoTriggerOutcome.SKIPPED_ACTIVITY_INVALID, isColdStart);
                        return;
                    }

                    Tracker tracker = null;
                    if (!shouldAlwaysShowOptInPromo()
                            && TrackerFactory.isInterruptiveCooldownGroupEnabled()) {
                        if (profile == null) {
                            recordTipsOptInPromoTriggerOutcome(
                                    TipsOptInPromoTriggerOutcome.SKIPPED_NULL_PROFILE, isColdStart);
                            return;
                        }
                        if (profile.shutdownStarted()) {
                            recordTipsOptInPromoTriggerOutcome(
                                    TipsOptInPromoTriggerOutcome.SKIPPED_PROFILE_SHUTDOWN,
                                    isColdStart);
                            return;
                        }
                        tracker = TrackerFactory.getTrackerForProfile(profile);
                        FeatureProperties featureProperties =
                                new FeatureProperties(UiFormat.BOTTOM_SHEET);
                        if (!tracker.shouldTriggerHelpUi(
                                FeatureConstants.ANDROID_TIPS_OPT_IN_PROMO_FEATURE,
                                featureProperties)) {
                            recordTipsOptInPromoTriggerOutcome(
                                    TipsOptInPromoTriggerOutcome.SKIPPED_BY_FEATURE_ENGAGEMENT,
                                    isColdStart);
                            return;
                        }
                    }

                    TipsOptInCoordinator coordinator =
                            new TipsOptInCoordinator(
                                    activity,
                                    bottomSheetController,
                                    snackbarManager,
                                    sharedPreferences,
                                    tracker);
                    boolean shown = coordinator.showBottomSheet();
                    recordTipsOptInPromoTriggerOutcome(
                            shown
                                    ? TipsOptInPromoTriggerOutcome.SHOWN
                                    : TipsOptInPromoTriggerOutcome.BOTTOM_SHEET_SUPPRESSED,
                            isColdStart);
                    onShowCallback.onResult(coordinator);
                });
    }

    /**
     * Records the outcome of a foreground evaluation of the Tips opt-in promo.
     *
     * @param outcome The {@link TipsOptInPromoTriggerOutcome} of the evaluation.
     * @param isColdStart Whether this is the first foreground since the activity was created.
     */
    public static void recordTipsOptInPromoTriggerOutcome(
            @TipsOptInPromoTriggerOutcome int outcome, boolean isColdStart) {
        RecordHistogram.recordEnumeratedHistogram(
                TRIGGER_OUTCOME_HISTOGRAM_PREFIX
                        + (isColdStart
                                ? TRIGGER_OUTCOME_COLD_START_SUFFIX
                                : TRIGGER_OUTCOME_WARM_START_SUFFIX),
                outcome,
                TipsOptInPromoTriggerOutcome.NUM_ENTRIES);
    }

    private static boolean isActivityValid(Activity activity) {
        return activity != null && !activity.isFinishing() && !activity.isDestroyed();
    }

    /**
     * Returns whether the Tips opt-in promo should be shown.
     *
     * @param tipsChannelCreated Whether the Tips notification channel exists. It's created when the
     *     user makes a choice, e.g. accepting (enabled) or declining (blocked) the promo.
     * @param sharedPreferences The {@link SharedPreferencesManager} to use.
     * @param timeSinceLastBackgroundedMs The time since the app was last backgrounded.
     */
    @VisibleForTesting
    static boolean shouldShowTipsOptInPromo(
            boolean tipsChannelCreated,
            SharedPreferencesManager sharedPreferences,
            long timeSinceLastBackgroundedMs) {
        return getTipsOptInPromoEligibility(
                        tipsChannelCreated, sharedPreferences, timeSinceLastBackgroundedMs)
                == TipsOptInPromoTriggerOutcome.SHOWN;
    }

    /**
     * Evaluates the state-based criteria for the opt-in promo.
     *
     * @return {@link TipsOptInPromoTriggerOutcome#SHOWN} if the promo is eligible so far, else the
     *     skip reason.
     */
    private static @TipsOptInPromoTriggerOutcome int getTipsOptInPromoEligibility(
            boolean tipsChannelCreated,
            SharedPreferencesManager sharedPreferences,
            long timeSinceLastBackgroundedMs) {
        if (shouldAlwaysShowOptInPromo()) {
            return TipsOptInPromoTriggerOutcome.SHOWN;
        }

        // Skip users who already made a choice.
        if (tipsChannelCreated) {
            return TipsOptInPromoTriggerOutcome.SKIPPED_CHANNEL_ALREADY_CREATED;
        }
        if (sharedPreferences.readBoolean(
                ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_PROMO_ACCEPTED, false)) {
            return TipsOptInPromoTriggerOutcome.SKIPPED_ALREADY_ACCEPTED;
        }
        if (timeSinceLastBackgroundedMs < 0) {
            return TipsOptInPromoTriggerOutcome.SKIPPED_BACKGROUND_TIME_UNKNOWN;
        }
        if (timeSinceLastBackgroundedMs
                <= TimeUnit.HOURS.toMillis(APP_BACKGROUNDED_HOURS_FOR_PROMO)) {
            return TipsOptInPromoTriggerOutcome.SKIPPED_BACKGROUND_TIME_TOO_SHORT;
        }

        // When the interruptive IPH cooldown group is enabled, frequency and cooldown limits are
        // enforced by Feature Engagement instead of SharedPreferences.
        if (TrackerFactory.isInterruptiveCooldownGroupEnabled()) {
            return TipsOptInPromoTriggerOutcome.SHOWN;
        }

        if (sharedPreferences.readInt(
                        ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_PROMO_SHOW_COUNT, 0)
                >= getMaxTipsOptInPromoShowCount()) {
            return TipsOptInPromoTriggerOutcome.SKIPPED_SHOW_CAP_REACHED;
        }

        long lastShownTimeMs =
                sharedPreferences.readLong(
                        ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_PROMO_LAST_SHOWN_TIMESTAMP,
                        0);
        if ((System.currentTimeMillis() - lastShownTimeMs)
                < TimeUnit.DAYS.toMillis(getTipsOptInPromoCooldownDays())) {
            return TipsOptInPromoTriggerOutcome.SKIPPED_COOLDOWN_NOT_PASSED;
        }

        return TipsOptInPromoTriggerOutcome.SHOWN;
    }
}
