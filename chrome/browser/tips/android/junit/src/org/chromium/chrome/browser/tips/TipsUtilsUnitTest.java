// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tips;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.any;
import static org.mockito.Mockito.anyBoolean;
import static org.mockito.Mockito.eq;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.content.Intent;

import org.junit.After;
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
import org.robolectric.Shadows;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider.ControlsPosition;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProviderSupplier;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.notifications.channels.ChromeChannelDefinitions;
import org.chromium.chrome.browser.notifications.channels.ChromeChannelDefinitions.ChannelId;
import org.chromium.chrome.browser.notifications.permissions.NotificationPermissionChangeReceiver;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.tips.TipsPromoProperties.FeatureTipPromoData;
import org.chromium.chrome.browser.tips.TipsUtils.TipsOptInPromoTriggerOutcome;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxy;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxyFactory;
import org.chromium.components.browser_ui.notifications.NotificationFeatureMap;
import org.chromium.components.browser_ui.notifications.NotificationProxyUtils;
import org.chromium.components.browser_ui.notifications.channels.ChannelsInitializer;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.ui.base.WindowAndroid;

import java.util.Map;
import java.util.concurrent.TimeUnit;

/** Unit tests for {@link TipsUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures(ChromeFeatureList.USER_EDUCATION_INTERRUPTIVE_COOLDOWN_GROUP)
public class TipsUtilsUnitTest {
    private static final long ELIGIBLE_TIME_IN_BACKGROUND_MS =
            TimeUnit.HOURS.toMillis(TipsUtils.APP_BACKGROUNDED_HOURS_FOR_PROMO + 1);

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private SharedPreferencesManager mSharedPreferences;
    @Mock private Callback<TipsOptInCoordinator> mOnShowCallback;

    @Mock private BrowserControlsStateProvider mBrowserControlsStateProvider;
    @Mock private TipsSchedulerBridge.Natives mTipsSchedulerBridgeJni;
    @Mock private Profile mProfile;
    @Mock private ProfileProvider mProfileProvider;
    @Mock private TipsPromoHandler mTipsPromoHandler;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private Tracker mTracker;
    @Mock private Callback<Boolean> mOnOptInComplete;
    @Mock private BaseNotificationManagerProxy mNotificationManager;
    @Captor private ArgumentCaptor<Snackbar> mSnackbarCaptor;
    @Captor private ArgumentCaptor<Callback<NotificationChannel>> mChannelCallbackCaptor;

    private Activity mActivity;
    private WindowAndroid mWindowAndroid;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).create().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mWindowAndroid = new WindowAndroid(mActivity, /* occlusionTrackingAllowed= */ false);
        TipsSchedulerBridgeJni.setInstanceForTesting(mTipsSchedulerBridgeJni);
        when(mProfileProvider.getOriginalProfile()).thenReturn(mProfile);
        NotificationProxyUtils.setNotificationEnabledForTest(true);
    }

    @After
    public void tearDown() {
        mWindowAndroid.destroy();
        TipsPromoHandlerFactory.resetForTesting();
        TipsNotificationPermissionObserver.unregisterForTesting();
    }

    @Test
    public void testGetFeatureTipPromoDataForType_EnhancedSafeBrowsing() {
        FeatureTipPromoData promoData =
                TipsUtils.getFeatureTipPromoDataForType(
                        mActivity,
                        TipsNotificationsFeatureType.ENHANCED_SAFE_BROWSING,
                        /* isUserSignedIn= */ false);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_positive_button_text),
                promoData.positiveButtonText);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_title_esb),
                promoData.mainPageTitle);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_description_esb),
                promoData.mainPageDescription);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_first_step_esb),
                promoData.detailPageSteps.get(0));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_second_step_esb),
                promoData.detailPageSteps.get(1));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_third_step_esb),
                promoData.detailPageSteps.get(2));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_title_esb),
                promoData.detailPageTitle);
    }

    @Test
    public void testGetFeatureTipPromoDataForType_QuickDelete() {
        FeatureTipPromoData promoData =
                TipsUtils.getFeatureTipPromoDataForType(
                        mActivity,
                        TipsNotificationsFeatureType.QUICK_DELETE,
                        /* isUserSignedIn= */ false);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_positive_button_text),
                promoData.positiveButtonText);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_title_quick_delete),
                promoData.mainPageTitle);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_description_quick_delete),
                promoData.mainPageDescription);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_first_step_quick_delete),
                promoData.detailPageSteps.get(0));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_second_step_quick_delete),
                promoData.detailPageSteps.get(1));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_third_step_quick_delete),
                promoData.detailPageSteps.get(2));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_title_quick_delete_short),
                promoData.detailPageTitle);
    }

    @Test
    public void testGetFeatureTipPromoDataForType_GoogleLens() {
        FeatureTipPromoData promoData =
                TipsUtils.getFeatureTipPromoDataForType(
                        mActivity,
                        TipsNotificationsFeatureType.GOOGLE_LENS,
                        /* isUserSignedIn= */ false);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_positive_button_text_lens),
                promoData.positiveButtonText);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_title_lens),
                promoData.mainPageTitle);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_description_lens),
                promoData.mainPageDescription);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_first_step_lens),
                promoData.detailPageSteps.get(0));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_second_step_lens),
                promoData.detailPageSteps.get(1));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_third_step_lens),
                promoData.detailPageSteps.get(2));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_title_lens),
                promoData.detailPageTitle);
    }

    @Test
    public void testGetFeatureTipPromoDataForType_BottomOmnibox() {
        FeatureTipPromoData promoData =
                TipsUtils.getFeatureTipPromoDataForType(
                        mActivity,
                        TipsNotificationsFeatureType.BOTTOM_OMNIBOX,
                        /* isUserSignedIn= */ false);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_positive_button_text),
                promoData.positiveButtonText);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_title_bottom_omnibox),
                promoData.mainPageTitle);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_description_bottom_omnibox),
                promoData.mainPageDescription);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_first_step_bottom_omnibox),
                promoData.detailPageSteps.get(0));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_second_step_bottom_omnibox),
                promoData.detailPageSteps.get(1));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_third_step_bottom_omnibox),
                promoData.detailPageSteps.get(2));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_title_bottom_omnibox_short),
                promoData.detailPageTitle);
    }

    @Test
    public void testGetFeatureTipPromoDataForType_PasswordAutofill() {
        FeatureTipPromoData promoData =
                TipsUtils.getFeatureTipPromoDataForType(
                        mActivity,
                        TipsNotificationsFeatureType.PASSWORD_AUTOFILL,
                        /* isUserSignedIn= */ false);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_positive_button_text_noop),
                promoData.positiveButtonText);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_title_password_autofill),
                promoData.mainPageTitle);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_description_password_autofill),
                promoData.mainPageDescription);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_first_step_password_autofill),
                promoData.detailPageSteps.get(0));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_second_step_password_autofill),
                promoData.detailPageSteps.get(1));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_third_step_password_autofill),
                promoData.detailPageSteps.get(2));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_title_password_autofill),
                promoData.detailPageTitle);
    }

    @Test
    public void testGetFeatureTipPromoDataForType_Signin() {
        FeatureTipPromoData promoData =
                TipsUtils.getFeatureTipPromoDataForType(
                        mActivity,
                        TipsNotificationsFeatureType.SIGNIN,
                        /* isUserSignedIn= */ false);
        assertEquals(
                mActivity.getString(R.string.signin_promo_signin), promoData.positiveButtonText);
        assertEquals(
                mActivity.getString(R.string.educational_tip_sign_in_promo_title),
                promoData.mainPageTitle);
        assertEquals(
                mActivity.getString(R.string.educational_tip_sign_in_promo_description),
                promoData.mainPageDescription);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_first_step_signin),
                promoData.detailPageSteps.get(0));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_second_step_signin),
                promoData.detailPageSteps.get(1));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_third_step_signin),
                promoData.detailPageSteps.get(2));
        assertEquals(mActivity.getString(R.string.sign_in_to_chrome), promoData.detailPageTitle);
    }

    @Test
    public void testGetFeatureTipPromoDataForType_Signin_UserAlreadySignedIn() {
        FeatureTipPromoData promoData =
                TipsUtils.getFeatureTipPromoDataForType(
                        mActivity, TipsNotificationsFeatureType.SIGNIN, /* isUserSignedIn= */ true);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_positive_button_text_noop),
                promoData.positiveButtonText);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_title_signin_signed_in),
                promoData.mainPageTitle);
    }

    @Test
    public void testGetFeatureTipPromoDataForType_CreateTabGroups() {
        FeatureTipPromoData promoData =
                TipsUtils.getFeatureTipPromoDataForType(
                        mActivity,
                        TipsNotificationsFeatureType.CREATE_TAB_GROUPS,
                        /* isUserSignedIn= */ false);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_positive_button_text_try_now),
                promoData.positiveButtonText);
        assertEquals(
                mActivity.getString(R.string.educational_tip_tab_group_title),
                promoData.mainPageTitle);
        assertEquals(
                mActivity.getString(R.string.educational_tip_tab_group_description),
                promoData.mainPageDescription);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_first_step_create_tab_groups),
                promoData.detailPageSteps.get(0));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_second_step_create_tab_groups),
                promoData.detailPageSteps.get(1));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_third_step_create_tab_groups),
                promoData.detailPageSteps.get(2));
        assertEquals(
                mActivity.getString(R.string.educational_tip_tab_group_title),
                promoData.detailPageTitle);
    }

    @Test
    public void testGetFeatureTipPromoDataForType_CustomizeMVT() {
        FeatureTipPromoData promoData =
                TipsUtils.getFeatureTipPromoDataForType(
                        mActivity,
                        TipsNotificationsFeatureType.CUSTOMIZE_MVT,
                        /* isUserSignedIn= */ false);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_positive_button_text_noop),
                promoData.positiveButtonText);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_title_customize_mvt),
                promoData.mainPageTitle);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_description_customize_mvt),
                promoData.mainPageDescription);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_first_step_customize_mvt),
                promoData.detailPageSteps.get(0));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_second_step_customize_mvt),
                promoData.detailPageSteps.get(1));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_third_step_customize_mvt),
                promoData.detailPageSteps.get(2));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_title_customize_mvt),
                promoData.detailPageTitle);
    }

    @Test
    public void testGetFeatureTipPromoDataForType_RecentTabs() {
        FeatureTipPromoData promoData =
                TipsUtils.getFeatureTipPromoDataForType(
                        mActivity,
                        TipsNotificationsFeatureType.RECENT_TABS,
                        /* isUserSignedIn= */ false);
        assertEquals(
                mActivity.getString(
                        R.string.tips_promo_bottom_sheet_positive_button_text_recent_tabs),
                promoData.positiveButtonText);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_title_recent_tabs),
                promoData.mainPageTitle);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_description_recent_tabs),
                promoData.mainPageDescription);
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_first_step_recent_tabs),
                promoData.detailPageSteps.get(0));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_second_step_recent_tabs),
                promoData.detailPageSteps.get(1));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_third_step_recent_tabs),
                promoData.detailPageSteps.get(2));
        assertEquals(
                mActivity.getString(R.string.tips_promo_bottom_sheet_title_recent_tabs),
                promoData.detailPageTitle);
    }

    @Test
    public void testGetDetailStepBackground_SingleStep() {
        assertEquals(
                R.drawable.view_list_single_item_background,
                TipsUtils.getDetailStepBackground(/* stepIndex= */ 0, /* stepCount= */ 1));
    }

    @Test
    public void testGetDetailStepBackground_FirstStep() {
        assertEquals(
                R.drawable.view_list_top_item_background,
                TipsUtils.getDetailStepBackground(/* stepIndex= */ 0, /* stepCount= */ 3));
    }

    @Test
    public void testGetDetailStepBackground_LastStep() {
        assertEquals(
                R.drawable.view_list_bottom_item_background,
                TipsUtils.getDetailStepBackground(/* stepIndex= */ 2, /* stepCount= */ 3));
    }

    @Test
    public void testGetDetailStepBackground_MiddleStep() {
        assertEquals(
                R.drawable.view_list_normal_item_background,
                TipsUtils.getDetailStepBackground(/* stepIndex= */ 1, /* stepCount= */ 3));
    }

    @Test
    public void testShouldShowTipsOptInPromo_AllConditionsMet() {
        assertTrue(
                TipsUtils.shouldShowTipsOptInPromo(
                        /* tipsChannelCreated= */ false,
                        mSharedPreferences,
                        /* timeSinceLastBackgroundedMs= */ TimeUnit.HOURS.toMillis(
                                TipsUtils.APP_BACKGROUNDED_HOURS_FOR_PROMO + 1)));
    }

    @Test
    public void testShouldShowTipsOptInPromo_TipsChannelCreated() {
        // The channel exists once the user accepted (enabled) or declined (blocked) the promo.
        assertFalse(
                TipsUtils.shouldShowTipsOptInPromo(
                        /* tipsChannelCreated= */ true,
                        mSharedPreferences,
                        /* timeSinceLastBackgroundedMs= */ TimeUnit.HOURS.toMillis(
                                TipsUtils.APP_BACKGROUNDED_HOURS_FOR_PROMO + 1)));
    }

    @Test
    public void testShouldShowTipsOptInPromo_AlreadyAccepted() {
        when(mSharedPreferences.readBoolean(
                        ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_PROMO_ACCEPTED, false))
                .thenReturn(true);

        assertFalse(
                TipsUtils.shouldShowTipsOptInPromo(
                        /* tipsChannelCreated= */ false,
                        mSharedPreferences,
                        /* timeSinceLastBackgroundedMs= */ TimeUnit.HOURS.toMillis(
                                TipsUtils.APP_BACKGROUNDED_HOURS_FOR_PROMO + 1)));
    }

    @Test
    public void testShouldShowTipsOptInPromo_MaxCountReached() {
        when(mSharedPreferences.readInt(
                        ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_PROMO_SHOW_COUNT, 0))
                .thenReturn(TipsUtils.getMaxTipsOptInPromoShowCount());

        assertFalse(
                TipsUtils.shouldShowTipsOptInPromo(
                        /* tipsChannelCreated= */ false,
                        mSharedPreferences,
                        /* timeSinceLastBackgroundedMs= */ TimeUnit.HOURS.toMillis(
                                TipsUtils.APP_BACKGROUNDED_HOURS_FOR_PROMO + 1)));
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.USER_EDUCATION_FRAMEWORK,
        ChromeFeatureList.USER_EDUCATION_INTERRUPTIVE_COOLDOWN_GROUP
    })
    public void testShouldShowTipsOptInPromo_CooldownGroupEnabledBypassesSharedPreferencesCaps() {
        when(mSharedPreferences.readInt(
                        ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_PROMO_SHOW_COUNT, 0))
                .thenReturn(TipsUtils.getMaxTipsOptInPromoShowCount());
        when(mSharedPreferences.readLong(
                        ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_PROMO_LAST_SHOWN_TIMESTAMP,
                        0))
                .thenReturn(System.currentTimeMillis());

        assertTrue(
                TipsUtils.shouldShowTipsOptInPromo(
                        /* tipsChannelCreated= */ false,
                        mSharedPreferences,
                        /* timeSinceLastBackgroundedMs= */ TimeUnit.HOURS.toMillis(
                                TipsUtils.APP_BACKGROUNDED_HOURS_FOR_PROMO + 1)));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USER_EDUCATION_INTERRUPTIVE_COOLDOWN_GROUP)
    @DisableFeatures(ChromeFeatureList.USER_EDUCATION_FRAMEWORK)
    public void
            testShouldShowTipsOptInPromo_CooldownGroupEnabledBypassesSharedPreferencesCaps_FrameworkDisabled() {
        when(mSharedPreferences.readInt(
                        ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_PROMO_SHOW_COUNT, 0))
                .thenReturn(TipsUtils.getMaxTipsOptInPromoShowCount());
        when(mSharedPreferences.readLong(
                        ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_PROMO_LAST_SHOWN_TIMESTAMP,
                        0))
                .thenReturn(System.currentTimeMillis());

        assertFalse(
                TipsUtils.shouldShowTipsOptInPromo(
                        /* tipsChannelCreated= */ false,
                        mSharedPreferences,
                        /* timeSinceLastBackgroundedMs= */ TimeUnit.HOURS.toMillis(
                                TipsUtils.APP_BACKGROUNDED_HOURS_FOR_PROMO + 1)));
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_TIPS_NOTIFICATIONS,
        ChromeFeatureList.USER_EDUCATION_FRAMEWORK,
        ChromeFeatureList.USER_EDUCATION_INTERRUPTIVE_COOLDOWN_GROUP
    })
    public void testMaybeShowTipsOptInPromo_CooldownGroupEnabledAndNullProfile_DoesNotShow() {
        HistogramWatcher watcher =
                expectColdStartOutcome(TipsOptInPromoTriggerOutcome.SKIPPED_NULL_PROFILE);

        maybeShowTipsOptInPromo(/* profile= */ null, ELIGIBLE_TIME_IN_BACKGROUND_MS);

        verify(mOnShowCallback, never()).onResult(any());
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_TIPS_NOTIFICATIONS,
        ChromeFeatureList.USER_EDUCATION_FRAMEWORK,
        ChromeFeatureList.USER_EDUCATION_INTERRUPTIVE_COOLDOWN_GROUP
    })
    public void testMaybeShowTipsOptInPromo_ProfileShutdownDuringLookup_DoesNotShow() {
        BaseNotificationManagerProxyFactory.setInstanceForTesting(mNotificationManager);
        TrackerFactory.setTrackerForTests(mTracker);
        HistogramWatcher watcher =
                expectColdStartOutcome(TipsOptInPromoTriggerOutcome.SKIPPED_PROFILE_SHUTDOWN);

        TipsUtils.maybeShowTipsOptInPromo(
                mActivity,
                mProfile,
                mBottomSheetController,
                mSnackbarManager,
                mSharedPreferences,
                ELIGIBLE_TIME_IN_BACKGROUND_MS,
                /* isColdStart= */ true,
                mOnShowCallback);

        verify(mNotificationManager)
                .getNotificationChannel(eq(ChannelId.TIPS_V2), mChannelCallbackCaptor.capture());
        when(mProfile.shutdownStarted()).thenReturn(true);
        mChannelCallbackCaptor.getValue().onResult(null);

        verify(mTracker, never()).shouldTriggerHelpUi(any(), any());
        verify(mOnShowCallback, never()).onResult(any());
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_TIPS_NOTIFICATIONS,
        ChromeFeatureList.USER_EDUCATION_FRAMEWORK,
        ChromeFeatureList.USER_EDUCATION_INTERRUPTIVE_COOLDOWN_GROUP
    })
    public void testMaybeShowTipsOptInPromo_FeatureEngagementRefuses_RecordsOutcome() {
        TrackerFactory.setTrackerForTests(mTracker);
        when(mTracker.shouldTriggerHelpUi(
                        eq(FeatureConstants.ANDROID_TIPS_OPT_IN_PROMO_FEATURE), any()))
                .thenReturn(false);
        HistogramWatcher watcher =
                expectColdStartOutcome(TipsOptInPromoTriggerOutcome.SKIPPED_BY_FEATURE_ENGAGEMENT);

        maybeShowTipsOptInPromo(mProfile, ELIGIBLE_TIME_IN_BACKGROUND_MS);

        verify(mOnShowCallback, never()).onResult(any());
        watcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_TIPS_NOTIFICATIONS)
    public void testMaybeShowTipsOptInPromo_FeatureDisabled_RecordsOutcome() {
        HistogramWatcher watcher =
                expectColdStartOutcome(TipsOptInPromoTriggerOutcome.SKIPPED_FEATURE_DISABLED);

        maybeShowTipsOptInPromo(mProfile, ELIGIBLE_TIME_IN_BACKGROUND_MS);

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_TIPS_NOTIFICATIONS)
    public void testMaybeShowTipsOptInPromo_UnsupportedDevice_RecordsOutcome() {
        DeviceInfo.setIsAutomotiveForTesting(true);
        HistogramWatcher watcher =
                expectColdStartOutcome(TipsOptInPromoTriggerOutcome.SKIPPED_UNSUPPORTED_DEVICE);

        maybeShowTipsOptInPromo(mProfile, ELIGIBLE_TIME_IN_BACKGROUND_MS);

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_TIPS_NOTIFICATIONS)
    public void testMaybeShowTipsOptInPromo_AppNotificationsDisabled_DoesNotShow() {
        NotificationProxyUtils.setNotificationEnabledForTest(false);
        HistogramWatcher watcher =
                expectColdStartOutcome(
                        TipsOptInPromoTriggerOutcome.SKIPPED_APP_NOTIFICATIONS_DISABLED);

        maybeShowTipsOptInPromo(mProfile, ELIGIBLE_TIME_IN_BACKGROUND_MS);

        verify(mOnShowCallback, never()).onResult(any());
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_TIPS_NOTIFICATIONS)
    public void testMaybeShowTipsOptInPromo_ChannelAlreadyCreated_RecordsOutcome() {
        new ChannelsInitializer(
                        BaseNotificationManagerProxyFactory.create(),
                        ChromeChannelDefinitions.getInstance(),
                        mActivity.getResources())
                .ensureInitialized(ChannelId.TIPS_V2);
        ShadowLooper.idleMainLooper();
        HistogramWatcher watcher =
                expectColdStartOutcome(
                        TipsOptInPromoTriggerOutcome.SKIPPED_CHANNEL_ALREADY_CREATED);

        maybeShowTipsOptInPromo(mProfile, ELIGIBLE_TIME_IN_BACKGROUND_MS);

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_TIPS_NOTIFICATIONS)
    public void testMaybeShowTipsOptInPromo_AlreadyAccepted_RecordsOutcome() {
        when(mSharedPreferences.readBoolean(
                        ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_PROMO_ACCEPTED, false))
                .thenReturn(true);
        HistogramWatcher watcher =
                expectColdStartOutcome(TipsOptInPromoTriggerOutcome.SKIPPED_ALREADY_ACCEPTED);

        maybeShowTipsOptInPromo(mProfile, ELIGIBLE_TIME_IN_BACKGROUND_MS);

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_TIPS_NOTIFICATIONS)
    public void testMaybeShowTipsOptInPromo_BackgroundTimeUnknown_RecordsOutcome() {
        HistogramWatcher watcher =
                expectColdStartOutcome(
                        TipsOptInPromoTriggerOutcome.SKIPPED_BACKGROUND_TIME_UNKNOWN);

        maybeShowTipsOptInPromo(mProfile, /* timeSinceLastBackgroundedMs= */ -1);

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_TIPS_NOTIFICATIONS)
    public void testMaybeShowTipsOptInPromo_BackgroundTimeTooShort_RecordsOutcome() {
        HistogramWatcher watcher =
                expectColdStartOutcome(
                        TipsOptInPromoTriggerOutcome.SKIPPED_BACKGROUND_TIME_TOO_SHORT);

        maybeShowTipsOptInPromo(
                mProfile, TimeUnit.HOURS.toMillis(TipsUtils.APP_BACKGROUNDED_HOURS_FOR_PROMO - 1));

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_TIPS_NOTIFICATIONS)
    public void testMaybeShowTipsOptInPromo_ShowCapReached_RecordsOutcome() {
        when(mSharedPreferences.readInt(
                        ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_PROMO_SHOW_COUNT, 0))
                .thenReturn(TipsUtils.getMaxTipsOptInPromoShowCount());
        HistogramWatcher watcher =
                expectColdStartOutcome(TipsOptInPromoTriggerOutcome.SKIPPED_SHOW_CAP_REACHED);

        maybeShowTipsOptInPromo(mProfile, ELIGIBLE_TIME_IN_BACKGROUND_MS);

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_TIPS_NOTIFICATIONS)
    public void testMaybeShowTipsOptInPromo_CooldownNotPassed_RecordsOutcome() {
        when(mSharedPreferences.readLong(
                        ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_PROMO_LAST_SHOWN_TIMESTAMP,
                        0))
                .thenReturn(System.currentTimeMillis());
        HistogramWatcher watcher =
                expectColdStartOutcome(TipsOptInPromoTriggerOutcome.SKIPPED_COOLDOWN_NOT_PASSED);

        maybeShowTipsOptInPromo(mProfile, ELIGIBLE_TIME_IN_BACKGROUND_MS);

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_TIPS_NOTIFICATIONS)
    public void testMaybeShowTipsOptInPromo_ActivityFinishing_RecordsOutcome() {
        mActivity.finish();
        HistogramWatcher watcher =
                expectColdStartOutcome(TipsOptInPromoTriggerOutcome.SKIPPED_ACTIVITY_INVALID);

        maybeShowTipsOptInPromo(mProfile, ELIGIBLE_TIME_IN_BACKGROUND_MS);

        verify(mOnShowCallback, never()).onResult(any());
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_TIPS_NOTIFICATIONS)
    public void testMaybeShowTipsOptInPromo_ConditionsMet_Shows() {
        when(mBottomSheetController.requestShowContent(any(), anyBoolean())).thenReturn(true);
        HistogramWatcher watcher = expectColdStartOutcome(TipsOptInPromoTriggerOutcome.SHOWN);

        maybeShowTipsOptInPromo(mProfile, ELIGIBLE_TIME_IN_BACKGROUND_MS);

        verify(mOnShowCallback).onResult(any());
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_TIPS_NOTIFICATIONS)
    public void testMaybeShowTipsOptInPromo_BottomSheetSuppressed_RecordsOutcome() {
        when(mBottomSheetController.requestShowContent(any(), anyBoolean())).thenReturn(false);
        HistogramWatcher watcher =
                expectColdStartOutcome(TipsOptInPromoTriggerOutcome.BOTTOM_SHEET_SUPPRESSED);

        maybeShowTipsOptInPromo(mProfile, ELIGIBLE_TIME_IN_BACKGROUND_MS);

        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_TIPS_NOTIFICATIONS)
    public void testMaybeShowTipsOptInPromo_WarmStart_RecordsWarmStartSuffix() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                TipsUtils.TRIGGER_OUTCOME_HISTOGRAM_PREFIX
                                        + TipsUtils.TRIGGER_OUTCOME_WARM_START_SUFFIX,
                                TipsOptInPromoTriggerOutcome.SKIPPED_BACKGROUND_TIME_UNKNOWN)
                        .expectNoRecords(
                                TipsUtils.TRIGGER_OUTCOME_HISTOGRAM_PREFIX
                                        + TipsUtils.TRIGGER_OUTCOME_COLD_START_SUFFIX)
                        .build();

        TipsUtils.maybeShowTipsOptInPromo(
                mActivity,
                mProfile,
                mBottomSheetController,
                mSnackbarManager,
                mSharedPreferences,
                /* timeSinceLastBackgroundedMs= */ -1,
                /* isColdStart= */ false,
                mOnShowCallback);
        ShadowLooper.idleMainLooper();

        watcher.assertExpected();
    }

    @Test
    public void testShouldShowTipsOptInPromo_CooldownNotPassed() {
        when(mSharedPreferences.readLong(
                        ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_PROMO_LAST_SHOWN_TIMESTAMP,
                        0))
                .thenReturn(
                        System.currentTimeMillis()
                                - TimeUnit.DAYS.toMillis(
                                        TipsUtils.getTipsOptInPromoCooldownDays() - 1));

        assertFalse(
                TipsUtils.shouldShowTipsOptInPromo(
                        /* tipsChannelCreated= */ false,
                        mSharedPreferences,
                        /* timeSinceLastBackgroundedMs= */ TimeUnit.HOURS.toMillis(
                                TipsUtils.APP_BACKGROUNDED_HOURS_FOR_PROMO + 1)));
    }

    @Test
    public void testShouldShowTipsOptInPromo_TimeSinceBackgroundedTooShort() {
        assertFalse(
                TipsUtils.shouldShowTipsOptInPromo(
                        /* tipsChannelCreated= */ false,
                        mSharedPreferences,
                        /* timeSinceLastBackgroundedMs= */ TimeUnit.HOURS.toMillis(
                                TipsUtils.APP_BACKGROUNDED_HOURS_FOR_PROMO - 1)));
    }

    @Test
    @EnableFeatures(NotificationFeatureMap.CACHE_NOTIIFICATIONS_ENABLED)
    public void testAcceptOptIn_CreatesChannelAndReportsEnabled() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);

        TipsUtils.acceptOptIn(mActivity, mSharedPreferences, mOnOptInComplete);
        ShadowLooper.idleMainLooper();

        verify(mSharedPreferences)
                .writeBoolean(ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_PROMO_ACCEPTED, true);
        verify(mSharedPreferences)
                .writeBoolean(ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, false);
        verify(mOnOptInComplete).onResult(true);
        BaseNotificationManagerProxyFactory.create()
                .getNotificationChannel(
                        ChannelId.TIPS_V2,
                        (channel) -> {
                            assertNotNull(channel);
                            assertEquals(
                                    NotificationManager.IMPORTANCE_DEFAULT,
                                    channel.getImportance());
                        });
        ShadowLooper.idleMainLooper();
    }

    @Test
    public void testAcceptOptIn_AppNotificationsDisabled_ReportsNotEnabled() {
        NotificationProxyUtils.setNotificationEnabledForTest(false);

        TipsUtils.acceptOptIn(mActivity, mSharedPreferences, mOnOptInComplete);
        ShadowLooper.idleMainLooper();

        verify(mOnOptInComplete).onResult(false);
        // Sending the user to settings is left to the caller.
        assertNull(Shadows.shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    @EnableFeatures(NotificationFeatureMap.CACHE_NOTIIFICATIONS_ENABLED)
    public void testAcceptOptIn_ChannelDisabled_KeepsChannelAndReportsNotEnabled() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        new ChannelsInitializer(
                        BaseNotificationManagerProxyFactory.create(),
                        ChromeChannelDefinitions.getInstance(),
                        mActivity.getResources())
                .ensureInitializedAndDisabled(ChannelId.TIPS_V2);
        ShadowLooper.idleMainLooper();

        TipsUtils.acceptOptIn(mActivity, mSharedPreferences, mOnOptInComplete);
        ShadowLooper.idleMainLooper();

        verify(mOnOptInComplete).onResult(false);
        // The existing channel is left as is; only the OS settings can turn it back on.
        BaseNotificationManagerProxyFactory.create()
                .getNotificationChannel(
                        ChannelId.TIPS_V2,
                        (channel) -> {
                            assertNotNull(channel);
                            assertEquals(
                                    NotificationManager.IMPORTANCE_NONE, channel.getImportance());
                        });
        ShadowLooper.idleMainLooper();
    }

    @Test
    public void testShowOptInSnackbar() {
        TipsUtils.showOptInSnackbar(mActivity, mSnackbarManager);

        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        assertEquals(
                Snackbar.UMA_TIPS_OPT_IN, mSnackbarCaptor.getValue().getIdentifierForTesting());
    }

    @Test
    public void testIsSupportedDeviceType() {
        assertTrue(TipsUtils.isSupportedDeviceType());

        DeviceInfo.setIsAutomotiveForTesting(true);
        assertFalse(TipsUtils.isSupportedDeviceType());
        DeviceInfo.setIsAutomotiveForTesting(false);

        DeviceInfo.setIsTVForTesting(true);
        assertFalse(TipsUtils.isSupportedDeviceType());
        DeviceInfo.setIsTVForTesting(false);

        DeviceInfo.setIsXrForTesting(true);
        assertFalse(TipsUtils.isSupportedDeviceType());
        DeviceInfo.setIsXrForTesting(false);

        DeviceInfo.setIsDesktopForTesting(true);
        assertFalse(TipsUtils.isSupportedDeviceType());
        DeviceInfo.setIsDesktopForTesting(false);
    }

    @Test
    public void testCollectCustomSignals_SeedsBottomOmniboxStatus() {
        attachControlsPosition(ControlsPosition.BOTTOM);

        assertEquals(
                Map.of(TipsSignalKeys.BOTTOM_OMNIBOX_STATUS, 1.0f),
                TipsUtils.collectCustomSignals(mWindowAndroid));
    }

    @Test
    public void testCollectCustomSignals_NoControlsProvider_DefaultsToTop() {
        assertEquals(
                Map.of(TipsSignalKeys.BOTTOM_OMNIBOX_STATUS, 0.0f),
                TipsUtils.collectCustomSignals(mWindowAndroid));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TIPS_SELF_SERVICE)
    public void testCollectCustomSignals_HandlerSignalsOverrideSeed() {
        attachControlsPosition(ControlsPosition.TOP);
        TipsPromoHandler handler = mock(TipsPromoHandler.class);
        when(handler.getCustomSignals(mWindowAndroid))
                .thenReturn(Map.of(TipsSignalKeys.BOTTOM_OMNIBOX_STATUS, 1.0f, "other", 2.0f));
        TipsPromoHandlerFactory.register(
                TipsNotificationsFeatureType.BOTTOM_OMNIBOX, () -> handler);

        assertEquals(
                Map.of(TipsSignalKeys.BOTTOM_OMNIBOX_STATUS, 1.0f, "other", 2.0f),
                TipsUtils.collectCustomSignals(mWindowAndroid));
    }

    private void attachControlsPosition(@ControlsPosition int position) {
        when(mBrowserControlsStateProvider.getControlsPosition()).thenReturn(position);
        BrowserControlsStateProviderSupplier.attach(
                mWindowAndroid.getUnownedUserDataHost(),
                ObservableSuppliers.createMonotonic(mBrowserControlsStateProvider));
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_TIPS_NOTIFICATIONS,
        ChromeFeatureList.TIPS_SELF_SERVICE
    })
    public void testScheduleOrCancelTipsNotification_NoRemainingTips_StopsBeforeScheduling() {
        when(mTipsSchedulerBridgeJni.hasRemainingTips(mProfile)).thenReturn(false);
        TipsPromoHandlerFactory.register(
                TipsNotificationsFeatureType.BOTTOM_OMNIBOX, () -> mTipsPromoHandler);

        scheduleOrCancelTipsNotification();

        verify(mTipsSchedulerBridgeJni).hasRemainingTips(mProfile);
        verify(mTipsPromoHandler, never()).getCustomSignals(any());
        verify(mTipsSchedulerBridgeJni, never()).maybeScheduleNotification(any(), any());
        verify(mTipsSchedulerBridgeJni, never()).removePendingNotifications(any());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ANDROID_TIPS_NOTIFICATIONS,
        ChromeFeatureList.TIPS_SELF_SERVICE
    })
    public void testScheduleOrCancelTipsNotification_RemainingTips_ContinuesScheduling() {
        when(mTipsSchedulerBridgeJni.hasRemainingTips(mProfile)).thenReturn(true);
        TipsPromoHandlerFactory.register(
                TipsNotificationsFeatureType.BOTTOM_OMNIBOX, () -> mTipsPromoHandler);
        // Stop after collecting signals, at the notifications-enabled check.
        NotificationProxyUtils.setNotificationEnabledForTest(false);

        scheduleOrCancelTipsNotification();

        verify(mTipsPromoHandler).getCustomSignals(mWindowAndroid);
    }

    @Test
    public void testUpdateTipsNotificationsOptInEligibilityPref_Eligible() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);

        TipsUtils.updateTipsNotificationsOptInEligibilityPref(mSharedPreferences);
        ShadowLooper.idleMainLooper();

        verify(mSharedPreferences)
                .writeBoolean(ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, true);
    }

    @Test
    public void testUpdateTipsNotificationsOptInEligibilityPref_Unchanged_SkipsWrite() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        when(mSharedPreferences.readBoolean(
                        ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, false))
                .thenReturn(true);

        TipsUtils.updateTipsNotificationsOptInEligibilityPref(mSharedPreferences);
        ShadowLooper.idleMainLooper();

        verify(mSharedPreferences, never())
                .writeBoolean(
                        eq(ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE), anyBoolean());
    }

    @Test
    public void testUpdateTipsNotificationsOptInEligibilityPref_AppNotificationsOff() {
        NotificationProxyUtils.setNotificationEnabledForTest(false);
        when(mSharedPreferences.readBoolean(
                        ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, false))
                .thenReturn(true);

        TipsUtils.updateTipsNotificationsOptInEligibilityPref(mSharedPreferences);

        verify(mSharedPreferences)
                .writeBoolean(ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, false);
    }

    @Test
    public void testUpdateTipsNotificationsOptInEligibilityPref_AlreadyAccepted() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        when(mSharedPreferences.readBoolean(
                        ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_PROMO_ACCEPTED, false))
                .thenReturn(true);

        TipsUtils.updateTipsNotificationsOptInEligibilityPref(mSharedPreferences);
        ShadowLooper.idleMainLooper();

        verify(mSharedPreferences, never())
                .writeBoolean(
                        eq(ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE), anyBoolean());
    }

    @Test
    public void testUpdateTipsNotificationsOptInEligibilityPref_AcceptedDuringLookup() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        when(mSharedPreferences.readBoolean(
                        ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, false))
                .thenReturn(true);
        when(mSharedPreferences.readBoolean(
                        ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_PROMO_ACCEPTED, false))
                .thenReturn(false, true);

        TipsUtils.updateTipsNotificationsOptInEligibilityPref(mSharedPreferences);
        ShadowLooper.idleMainLooper();

        verify(mSharedPreferences)
                .writeBoolean(ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, false);
    }

    @Test
    public void testUpdateTipsNotificationsOptInEligibilityPref_ChannelEnabled() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        when(mSharedPreferences.readBoolean(
                        ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, false))
                .thenReturn(true);
        new ChannelsInitializer(
                        BaseNotificationManagerProxyFactory.create(),
                        ChromeChannelDefinitions.getInstance(),
                        mActivity.getResources())
                .ensureInitialized(ChannelId.TIPS_V2);
        ShadowLooper.idleMainLooper();

        TipsUtils.updateTipsNotificationsOptInEligibilityPref(mSharedPreferences);
        ShadowLooper.idleMainLooper();

        verify(mSharedPreferences)
                .writeBoolean(ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, false);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_TIPS_NOTIFICATIONS)
    public void testUpdateTipsNotificationsOptInEligibilityPref_FeatureDisabled() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        when(mSharedPreferences.readBoolean(
                        ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, false))
                .thenReturn(true);

        TipsUtils.updateTipsNotificationsOptInEligibilityPref(mSharedPreferences);
        ShadowLooper.idleMainLooper();

        verify(mSharedPreferences)
                .writeBoolean(ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, false);
    }

    @Test
    public void testUpdateTipsNotificationsOptInEligibilityPref_UnsupportedDevice() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        DeviceInfo.setIsAutomotiveForTesting(true);
        when(mSharedPreferences.readBoolean(
                        ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, false))
                .thenReturn(true);

        TipsUtils.updateTipsNotificationsOptInEligibilityPref(mSharedPreferences);
        ShadowLooper.idleMainLooper();

        verify(mSharedPreferences)
                .writeBoolean(ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, false);
    }

    @Test
    public void testNotificationPermissionChangeObserver_AppNotificationsChanged_UpdatesPref() {
        TipsNotificationPermissionObserver.register();
        NotificationProxyUtils.setNotificationEnabledForTest(null);
        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();
        NotificationPermissionChangeReceiver receiver = new NotificationPermissionChangeReceiver();

        Intent unblockedIntent = new Intent(NotificationManager.ACTION_APP_BLOCK_STATE_CHANGED);
        unblockedIntent.putExtra(NotificationManager.EXTRA_BLOCKED_STATE, false);
        receiver.onReceive(ContextUtils.getApplicationContext(), unblockedIntent);
        ShadowLooper.idleMainLooper();
        assertTrue(
                prefs.readBoolean(ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, false));

        // App blocked: clears the pref synchronously without needing the looper.
        Intent blockedIntent = new Intent(NotificationManager.ACTION_APP_BLOCK_STATE_CHANGED);
        blockedIntent.putExtra(NotificationManager.EXTRA_BLOCKED_STATE, true);
        receiver.onReceive(ContextUtils.getApplicationContext(), blockedIntent);
        assertFalse(
                prefs.readBoolean(ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, true));
    }

    @Test
    public void testNotificationPermissionChangeObserver_TipsChannelChanged_UpdatesPref() {
        TipsNotificationPermissionObserver.register();
        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();
        prefs.writeBoolean(ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, true);
        NotificationPermissionChangeReceiver receiver = new NotificationPermissionChangeReceiver();

        // Channel unblocked: clears the pref synchronously without an async channel lookup.
        Intent unblockedIntent =
                new Intent(NotificationManager.ACTION_NOTIFICATION_CHANNEL_BLOCK_STATE_CHANGED);
        unblockedIntent.putExtra(
                NotificationManager.EXTRA_NOTIFICATION_CHANNEL_ID, ChannelId.TIPS_V2);
        unblockedIntent.putExtra(NotificationManager.EXTRA_BLOCKED_STATE, false);
        receiver.onReceive(ContextUtils.getApplicationContext(), unblockedIntent);
        assertFalse(
                prefs.readBoolean(ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, true));

        // Channel blocked: eligible again (provided opt-in was not accepted).
        BaseNotificationManagerProxyFactory.create()
                .createNotificationChannel(
                        new NotificationChannel(
                                ChannelId.TIPS_V2, "Tips", NotificationManager.IMPORTANCE_NONE));
        Intent blockedIntent =
                new Intent(NotificationManager.ACTION_NOTIFICATION_CHANNEL_BLOCK_STATE_CHANGED);
        blockedIntent.putExtra(
                NotificationManager.EXTRA_NOTIFICATION_CHANNEL_ID, ChannelId.TIPS_V2);
        blockedIntent.putExtra(NotificationManager.EXTRA_BLOCKED_STATE, true);
        receiver.onReceive(ContextUtils.getApplicationContext(), blockedIntent);
        ShadowLooper.idleMainLooper();
        assertTrue(
                prefs.readBoolean(ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, false));

        // Channel blocked then unblocked before the async lookup completes: the stale lookup must
        // not overwrite the synchronous clear.
        receiver.onReceive(ContextUtils.getApplicationContext(), blockedIntent);
        receiver.onReceive(ContextUtils.getApplicationContext(), unblockedIntent);
        ShadowLooper.idleMainLooper();
        assertFalse(
                prefs.readBoolean(ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, true));
    }

    @Test
    public void testNotificationPermissionChangeObserver_OtherChannelChanged_Ignored() {
        TipsNotificationPermissionObserver.register();
        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();
        // Notifications are enabled and TIPS_V2 does not exist, so a refresh would flip this to
        // true; leaving it false verifies other channels do not trigger a refresh.
        prefs.writeBoolean(ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, false);
        NotificationPermissionChangeReceiver receiver = new NotificationPermissionChangeReceiver();

        Intent otherChannelIntent =
                new Intent(NotificationManager.ACTION_NOTIFICATION_CHANNEL_BLOCK_STATE_CHANGED);
        otherChannelIntent.putExtra(
                NotificationManager.EXTRA_NOTIFICATION_CHANNEL_ID, ChannelId.BROWSER);
        otherChannelIntent.putExtra(NotificationManager.EXTRA_BLOCKED_STATE, true);
        receiver.onReceive(ContextUtils.getApplicationContext(), otherChannelIntent);
        ShadowLooper.idleMainLooper();

        assertFalse(
                prefs.readBoolean(ChromePreferenceKeys.TIPS_NOTIFICATIONS_OPT_IN_ELIGIBLE, false));
    }

    private void scheduleOrCancelTipsNotification() {
        OneshotSupplierImpl<ProfileProvider> profileProviderSupplier = new OneshotSupplierImpl<>();
        profileProviderSupplier.set(mProfileProvider);
        TipsUtils.scheduleOrCancelTipsNotification(profileProviderSupplier, mWindowAndroid);
        ShadowLooper.idleMainLooper();
    }

    private HistogramWatcher expectColdStartOutcome(@TipsOptInPromoTriggerOutcome int outcome) {
        return HistogramWatcher.newSingleRecordWatcher(
                TipsUtils.TRIGGER_OUTCOME_HISTOGRAM_PREFIX
                        + TipsUtils.TRIGGER_OUTCOME_COLD_START_SUFFIX,
                outcome);
    }

    private void maybeShowTipsOptInPromo(
            @Nullable Profile profile, long timeSinceLastBackgroundedMs) {
        TipsUtils.maybeShowTipsOptInPromo(
                mActivity,
                profile,
                mBottomSheetController,
                mSnackbarManager,
                mSharedPreferences,
                timeSinceLastBackgroundedMs,
                /* isColdStart= */ true,
                mOnShowCallback);
        // Let the asynchronous channel lookup finish.
        ShadowLooper.idleMainLooper();
    }
}
