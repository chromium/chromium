// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.app_rating;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.prefs.LocalStatePrefs;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.segmentation_platform.SegmentationPlatformServiceFactory;
import org.chromium.chrome.browser.ui.app_rating.AppRatingPromoController.PromoResult;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.FeatureProperties;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.feature_engagement.UiFormat;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.segmentation_platform.ClassificationResult;
import org.chromium.components.segmentation_platform.PredictionOptions;
import org.chromium.components.segmentation_platform.SegmentationPlatformConstants;
import org.chromium.components.segmentation_platform.SegmentationPlatformService;
import org.chromium.components.segmentation_platform.prediction_status.PredictionStatus;
import org.chromium.components.user_prefs.UserPrefs;

import java.util.Locale;

/** Unit tests for {@link AppRatingPromoController}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AppRatingPromoControllerTest {
    private static final String ALLOWED_COUNTRY = Locale.CANADA.getCountry();
    private static final String DISALLOWED_COUNTRY = Locale.US.getCountry();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;
    @Mock private SegmentationPlatformService mSegmentationService;
    @Mock private AppRatingManager mAppRatingManager;
    @Mock private PrefService mPrefService;
    @Mock private Tracker mTracker;
    @Mock private Callback<Boolean> mPromoShownCallback;
    @Captor private ArgumentCaptor<Callback<ClassificationResult>> mCallbackCapturer;
    @Captor private ArgumentCaptor<Runnable> mRunnableCapturer;

    private Activity mActivity;

    @Before
    public void setUp() {
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);

        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        SegmentationPlatformServiceFactory.setForTests(mSegmentationService);
        AppRatingManagerFactory.setInstanceForTesting(mAppRatingManager);
        TrackerFactory.setTrackerForTests(mTracker);
        LocalStatePrefs.get().setBoolean(Pref.APP_RATING_POLICY_ENABLED, true);
        when(mTracker.wouldTriggerHelpUi(
                        eq(FeatureConstants.APP_RATING_PROMPT_FEATURE),
                        eq(new FeatureProperties(UiFormat.DIALOG))))
                .thenReturn(true);
        when(mTracker.shouldTriggerHelpUi(eq(FeatureConstants.APP_RATING_PROMPT_FEATURE), any()))
                .thenReturn(true);
    }

    private @PromoResult int maybeShowPromo(@Nullable String countryCode) {
        return AppRatingPromoController.maybeShowPromo(
                mProfile, mActivity, countryCode, mPromoShownCallback);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_APP_RATING_PROMPT)
    public void testMaybeShowPromo_FeatureDisabled() {
        Assert.assertEquals(
                "Promo should not be shown when feature is disabled.",
                PromoResult.NOT_SHOWN,
                maybeShowPromo(ALLOWED_COUNTRY));
        verify(mSegmentationService, never()).getClassificationResult(any(), any(), any(), any());
        verify(mAppRatingManager, never()).requestAndShowReviewFlow(any(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_APP_RATING_PROMPT)
    public void testMaybeShowPromo_PolicyDisabled() {
        LocalStatePrefs.get().setBoolean(Pref.APP_RATING_POLICY_ENABLED, false);
        Assert.assertEquals(
                "Promo should not be shown when enterprise policy is disabled.",
                PromoResult.NOT_SHOWN,
                maybeShowPromo(ALLOWED_COUNTRY));
        verify(mSegmentationService, never()).getClassificationResult(any(), any(), any(), any());
        verify(mAppRatingManager, never()).requestAndShowReviewFlow(any(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_APP_RATING_PROMPT)
    public void testMaybeShowPromo_Desktop() {
        DeviceInfo.setIsDesktopForTesting(true);
        Assert.assertEquals(
                "Promo should not be shown on desktop.",
                PromoResult.NOT_SHOWN,
                maybeShowPromo(ALLOWED_COUNTRY));
        verify(mSegmentationService, never()).getClassificationResult(any(), any(), any(), any());
        verify(mAppRatingManager, never()).requestAndShowReviewFlow(any(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_APP_RATING_PROMPT)
    public void testMaybeShowPromo_DisallowedCountry() {
        Assert.assertEquals(
                "Promo should not be shown outside of Canada.",
                PromoResult.NOT_SHOWN,
                maybeShowPromo(DISALLOWED_COUNTRY));
        verify(mSegmentationService, never()).getClassificationResult(any(), any(), any(), any());
        verify(mAppRatingManager, never()).requestAndShowReviewFlow(any(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_APP_RATING_PROMPT)
    public void testMaybeShowPromo_NullCountry() {
        Assert.assertEquals(
                "Promo should not be shown when country is null.",
                PromoResult.NOT_SHOWN,
                maybeShowPromo(/* countryCode= */ null));
        verify(mSegmentationService, never()).getClassificationResult(any(), any(), any(), any());
        verify(mAppRatingManager, never()).requestAndShowReviewFlow(any(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_APP_RATING_PROMPT)
    public void testMaybeShowPromo_AlreadyShown() {
        when(mPrefService.getBoolean(Pref.APP_RATING_PROMPT_SHOWN)).thenReturn(true);
        Assert.assertEquals(
                "Promo should not be shown when already shown before.",
                PromoResult.NOT_SHOWN,
                maybeShowPromo(ALLOWED_COUNTRY));
        verify(mSegmentationService, never()).getClassificationResult(any(), any(), any(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_APP_RATING_PROMPT + ":bypass_checks/true")
    public void testMaybeShowPromo_BypassChecks() {
        // Even if it was already shown, on desktop, and in a disallowed country, bypass_checks
        // should trigger it.
        DeviceInfo.setIsDesktopForTesting(true);
        when(mPrefService.getBoolean(Pref.APP_RATING_PROMPT_SHOWN)).thenReturn(true);

        Assert.assertEquals(PromoResult.SHOWN, maybeShowPromo(DISALLOWED_COUNTRY));

        // Should bypass segmentation entirely.
        verify(mSegmentationService, never()).getClassificationResult(any(), any(), any(), any());

        // Should trigger the review flow immediately.
        verify(mAppRatingManager).requestAndShowReviewFlow(eq(mActivity), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_APP_RATING_PROMPT)
    public void testMaybeShowPromo_WouldNotTriggerHelpUi() {
        when(mTracker.wouldTriggerHelpUi(
                        eq(FeatureConstants.APP_RATING_PROMPT_FEATURE),
                        eq(new FeatureProperties(UiFormat.DIALOG))))
                .thenReturn(false);
        Assert.assertEquals(
                "Promo should not be shown if Tracker says it would not trigger.",
                PromoResult.NOT_SHOWN,
                maybeShowPromo(ALLOWED_COUNTRY));
        verify(mTracker)
                .wouldTriggerHelpUi(
                        eq(FeatureConstants.APP_RATING_PROMPT_FEATURE),
                        eq(new FeatureProperties(UiFormat.DIALOG)));
        verify(mSegmentationService, never()).getClassificationResult(any(), any(), any(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_APP_RATING_PROMPT)
    public void testMaybeShowPromo_QueriesSegmentation() {
        Assert.assertEquals(PromoResult.PENDING, maybeShowPromo(ALLOWED_COUNTRY));
        verify(mSegmentationService)
                .getClassificationResult(
                        eq(SegmentationPlatformConstants.POWER_USER_KEY),
                        eq(PredictionOptions.forCached(/* canFallbackToExecution= */ false)),
                        any(),
                        any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_APP_RATING_PROMPT)
    @DisableFeatures(ChromeFeatureList.USER_EDUCATION_INTERRUPTIVE_COOLDOWN_GROUP)
    public void testOnSegmentationResultReceived_HighEngagement() {
        Assert.assertEquals(PromoResult.PENDING, maybeShowPromo(ALLOWED_COUNTRY));
        verify(mSegmentationService)
                .getClassificationResult(any(), any(), any(), mCallbackCapturer.capture());

        ClassificationResult result =
                new ClassificationResult(
                        PredictionStatus.SUCCEEDED,
                        new String[] {SegmentationPlatformConstants.SEARCH_USER_MODEL_LABEL_HIGH},
                        0L);

        mCallbackCapturer.getValue().onResult(result);

        // Verify the review flow is triggered for high engagement users.
        verify(mTracker)
                .shouldTriggerHelpUi(
                        eq(FeatureConstants.APP_RATING_PROMPT_FEATURE),
                        eq(new FeatureProperties(UiFormat.DIALOG)));
        verify(mPrefService).setBoolean(Pref.APP_RATING_PROMPT_SHOWN, true);
        verify(mAppRatingManager)
                .requestAndShowReviewFlow(eq(mActivity), mRunnableCapturer.capture());
        verify(mPromoShownCallback).onResult(/* result= */ true);

        // Complete the review flow
        mRunnableCapturer.getValue().run();
        verify(mTracker).dismissed(FeatureConstants.APP_RATING_PROMPT_FEATURE);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_APP_RATING_PROMPT,
        ChromeFeatureList.USER_EDUCATION_FRAMEWORK,
        ChromeFeatureList.USER_EDUCATION_INTERRUPTIVE_COOLDOWN_GROUP
    })
    public void testOnSegmentationResultReceived_HighEngagement_CooldownGroupEnabled() {
        Assert.assertEquals(PromoResult.PENDING, maybeShowPromo(ALLOWED_COUNTRY));
        verify(mSegmentationService)
                .getClassificationResult(any(), any(), any(), mCallbackCapturer.capture());

        ClassificationResult result =
                new ClassificationResult(
                        PredictionStatus.SUCCEEDED,
                        new String[] {SegmentationPlatformConstants.SEARCH_USER_MODEL_LABEL_HIGH},
                        0L);

        mCallbackCapturer.getValue().onResult(result);

        verify(mTracker)
                .shouldTriggerHelpUi(
                        eq(FeatureConstants.APP_RATING_PROMPT_FEATURE),
                        eq(new FeatureProperties(UiFormat.DIALOG)));
        verify(mAppRatingManager)
                .requestAndShowReviewFlow(eq(mActivity), mRunnableCapturer.capture());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_APP_RATING_PROMPT)
    public void testOnSegmentationResultReceived_LowEngagement() {
        Assert.assertEquals(PromoResult.PENDING, maybeShowPromo(ALLOWED_COUNTRY));
        verify(mSegmentationService)
                .getClassificationResult(any(), any(), any(), mCallbackCapturer.capture());

        ClassificationResult result =
                new ClassificationResult(
                        PredictionStatus.SUCCEEDED,
                        new String[] {SegmentationPlatformConstants.SEARCH_USER_MODEL_LABEL_LOW},
                        0L);

        mCallbackCapturer.getValue().onResult(result);

        // Verify the review flow is NOT triggered for low engagement users.
        verify(mAppRatingManager, never()).requestAndShowReviewFlow(any(), any());
        verify(mTracker, never())
                .shouldTriggerHelpUi(eq(FeatureConstants.APP_RATING_PROMPT_FEATURE), any());
        verify(mPromoShownCallback).onResult(/* result= */ false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_APP_RATING_PROMPT)
    public void testOnSegmentationResultReceived_CacheMiss() {
        Assert.assertEquals(PromoResult.PENDING, maybeShowPromo(ALLOWED_COUNTRY));
        verify(mSegmentationService)
                .getClassificationResult(any(), any(), any(), mCallbackCapturer.capture());

        // A cached read with no stored result comes back as FAILED.
        ClassificationResult result =
                new ClassificationResult(
                        PredictionStatus.FAILED,
                        /* orderedLabels= */ new String[] {},
                        /* requestId= */ 0L);

        mCallbackCapturer.getValue().onResult(result);

        verify(mAppRatingManager, never()).requestAndShowReviewFlow(any(), any());
        verify(mTracker, never())
                .shouldTriggerHelpUi(eq(FeatureConstants.APP_RATING_PROMPT_FEATURE), any());
        verify(mPromoShownCallback).onResult(/* result= */ false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_APP_RATING_PROMPT)
    public void testOnSegmentationResultReceived_ShouldNotTriggerHelpUi() {
        Assert.assertEquals(PromoResult.PENDING, maybeShowPromo(ALLOWED_COUNTRY));
        verify(mSegmentationService)
                .getClassificationResult(any(), any(), any(), mCallbackCapturer.capture());

        when(mTracker.shouldTriggerHelpUi(eq(FeatureConstants.APP_RATING_PROMPT_FEATURE), any()))
                .thenReturn(false);

        ClassificationResult result =
                new ClassificationResult(
                        PredictionStatus.SUCCEEDED,
                        new String[] {SegmentationPlatformConstants.SEARCH_USER_MODEL_LABEL_HIGH},
                        0L);

        mCallbackCapturer.getValue().onResult(result);

        // Verify the review flow is NOT triggered if the tracker rejects the UI trigger.
        verify(mAppRatingManager, never()).requestAndShowReviewFlow(any(), any());
        verify(mPromoShownCallback).onResult(/* result= */ false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_APP_RATING_PROMPT)
    public void testOnSegmentationResultReceived_ActivityDestroyed() {
        Assert.assertEquals(PromoResult.PENDING, maybeShowPromo(ALLOWED_COUNTRY));
        verify(mSegmentationService)
                .getClassificationResult(any(), any(), any(), mCallbackCapturer.capture());

        mActivity.finish();

        ClassificationResult result =
                new ClassificationResult(
                        PredictionStatus.SUCCEEDED,
                        new String[] {SegmentationPlatformConstants.SEARCH_USER_MODEL_LABEL_HIGH},
                        0L);

        mCallbackCapturer.getValue().onResult(result);

        // Verify the review flow is NOT triggered if activity is finishing.
        verify(mAppRatingManager, never()).requestAndShowReviewFlow(any(), any());
        verify(mTracker, never()).shouldTriggerHelpUi(any(), any());
        verify(mPromoShownCallback).onResult(/* result= */ false);
    }
}
