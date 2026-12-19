// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.app_rating;

import android.app.Activity;

import androidx.annotation.IntDef;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.prefs.LocalStatePrefs;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.segmentation_platform.SegmentationPlatformServiceFactory;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.FeatureProperties;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.feature_engagement.UiFormat;
import org.chromium.components.segmentation_platform.ClassificationResult;
import org.chromium.components.segmentation_platform.InputContext;
import org.chromium.components.segmentation_platform.PredictionOptions;
import org.chromium.components.segmentation_platform.SegmentationPlatformConstants;
import org.chromium.components.segmentation_platform.SegmentationPlatformService;
import org.chromium.components.segmentation_platform.prediction_status.PredictionStatus;
import org.chromium.components.user_prefs.UserPrefs;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;
import java.lang.ref.WeakReference;
import java.util.Locale;

/**
 * Controller for coordinating the app rating promotion based on user engagement. This class handles
 * the logic for determining if a user is highly engaged using the Segmentation Platform before
 * triggering the Play Store review flow.
 */
@NullMarked
public class AppRatingPromoController {
    /** Result of {@link #maybeShowPromo}. */
    @IntDef({PromoResult.NOT_SHOWN, PromoResult.SHOWN, PromoResult.PENDING})
    @Retention(RetentionPolicy.SOURCE)
    @Target(ElementType.TYPE_USE)
    public @interface PromoResult {
        int NOT_SHOWN = 0;
        int SHOWN = 1;
        // The segmentation check is running, and the outcome is reported through the callback.
        int PENDING = 2;
    }

    private final Profile mProfile;
    private final WeakReference<Activity> mActivityRef;
    private final Callback<Boolean> mPromoShownCallback;
    private @Nullable Tracker mTracker;

    private AppRatingPromoController(
            Profile profile, Activity activity, Callback<Boolean> promoShownCallback) {
        mProfile = profile;
        mActivityRef = new WeakReference<>(activity);
        mPromoShownCallback = promoShownCallback;
    }

    /**
     * Entry point to potentially trigger the app rating prompt.
     *
     * @param profile The current user profile.
     * @param activity The current activity.
     * @param countryCode The variations country code, or null if unavailable.
     * @param promoShownCallback Called once with whether the prompt was shown, only when this
     *     returns {@link PromoResult#PENDING}.
     * @return Whether the prompt was shown, not shown, or is waiting on the segmentation check.
     */
    public static @PromoResult int maybeShowPromo(
            Profile profile,
            Activity activity,
            @Nullable String countryCode,
            Callback<Boolean> promoShownCallback) {
        if (!ChromeFeatureList.sAndroidAppRatingPrompt.isEnabled()
                || !UserPrefs.areNativePrefsLoaded(profile)) {
            return PromoResult.NOT_SHOWN;
        }

        // Bypasses all eligibility checks (country, Segmentation, prefs, etc.) for manual QA.
        if (ChromeFeatureList.sAndroidAppRatingPromptBypassChecks.getValue()) {
            if (activity.isFinishing() || activity.isDestroyed()) {
                return PromoResult.NOT_SHOWN;
            }
            triggerAppRatingReviewFlow(activity, profile, /* tracker= */ null);
            return PromoResult.SHOWN;
        }

        // Check if the enterprise policy AppStoreRatingEnabled is disabled.
        if (!LocalStatePrefs.get().getBoolean(Pref.APP_RATING_POLICY_ENABLED)) {
            return PromoResult.NOT_SHOWN;
        }

        // App rating is disabled on desktop, checked after bypass_checks to allow manual testing.
        if (DeviceInfo.isDesktop()) {
            return PromoResult.NOT_SHOWN;
        }

        if (!Locale.CANADA.getCountry().equalsIgnoreCase(countryCode)) {
            return PromoResult.NOT_SHOWN;
        }

        // Ensure the prompt is only shown once.
        if (UserPrefs.get(profile).getBoolean(Pref.APP_RATING_PROMPT_SHOWN)) {
            return PromoResult.NOT_SHOWN;
        }

        Tracker tracker = TrackerFactory.getTrackerForProfile(profile);
        // Check if the 72-hour cooldown has passed (without actually claiming the UI yet).
        // This fails fast to avoid waking up the Segmentation Service unnecessarily.
        FeatureProperties featureProperties = new FeatureProperties(UiFormat.DIALOG);
        if (!tracker.wouldTriggerHelpUi(
                FeatureConstants.APP_RATING_PROMPT_FEATURE, featureProperties)) {
            return PromoResult.NOT_SHOWN;
        }

        AppRatingPromoController controller =
                new AppRatingPromoController(profile, activity, promoShownCallback);
        controller.mTracker = tracker;
        controller.checkSegmentationResult();
        return PromoResult.PENDING;
    }

    /** Queries the Segmentation Platform for the user's engagement level. */
    private void checkSegmentationResult() {
        SegmentationPlatformService segmentationService =
                SegmentationPlatformServiceFactory.getForProfile(mProfile);

        // Read the cached result (refreshed in the background on a 7-day TTL) to avoid running the
        // model at startup, and skip this launch if nothing is cached yet.
        PredictionOptions predictionOptions =
                PredictionOptions.forCached(/* canFallbackToExecution= */ false);

        segmentationService.getClassificationResult(
                SegmentationPlatformConstants.POWER_USER_KEY,
                predictionOptions,
                new InputContext(),
                this::onSegmentationResultReceived);
    }

    /** Reports to startup exactly once whether the prompt was shown. */
    private void onSegmentationResultReceived(ClassificationResult result) {
        mPromoShownCallback.onResult(maybeShowPromoForPowerUser(result));
    }

    /** Shows the prompt if the user is a power user and the tracker allows it. */
    private boolean maybeShowPromoForPowerUser(ClassificationResult result) {
        Activity activity = mActivityRef.get();
        if (activity == null || activity.isFinishing() || activity.isDestroyed()) {
            return false;
        }

        // Verify that the user meets the high engagement "power user" criteria.
        // The Segmentation Platform returns categorical labels in descending order of
        // relevance. We only check index 0 as it represents the highest probability
        // classification for the user.
        if (result.status != PredictionStatus.SUCCEEDED
                || result.orderedLabels.isEmpty()
                || !SegmentationPlatformConstants.SEARCH_USER_MODEL_LABEL_HIGH.equals(
                        result.orderedLabels.get(0))) {
            return false;
        }

        // Double-check eligibility and officially claim the UI state.
        // This is necessary because another promo might have been triggered while we were waiting
        // for the async segmentation result.
        if (mTracker != null) {
            FeatureProperties featureProperties = new FeatureProperties(UiFormat.DIALOG);
            if (!mTracker.shouldTriggerHelpUi(
                    FeatureConstants.APP_RATING_PROMPT_FEATURE, featureProperties)) {
                return false;
            }
        }

        triggerAppRatingReviewFlow(activity, mProfile, mTracker);
        return true;
    }

    private static void triggerAppRatingReviewFlow(
            Activity activity, Profile profile, @Nullable Tracker tracker) {
        // The Play Store In-App Review API is a black box that fails silently if the user has
        // already rated the app or seen the prompt too recently.
        // It does not inform us if the UI was actually shown.
        // To strictly avoid spamming users, we record the attempt as a success.
        UserPrefs.get(profile).setBoolean(Pref.APP_RATING_PROMPT_SHOWN, true);
        AppRatingPromoMetrics.recordShowAttempted();
        AppRatingManager manager = AppRatingManagerFactory.create();
        manager.requestAndShowReviewFlow(
                activity,
                () -> {
                    // This callback only indicates that the API flow has finished (or failed
                    // silently). It does NOT mean the user saw the dialog or provided a rating.
                    if (tracker != null) {
                        // Tell the tracker we're done so it releases the UI lock.
                        tracker.dismissed(FeatureConstants.APP_RATING_PROMPT_FEATURE);
                    }
                });
    }
}
