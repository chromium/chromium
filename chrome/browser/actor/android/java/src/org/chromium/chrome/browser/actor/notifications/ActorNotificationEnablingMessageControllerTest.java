// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor.notifications;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.Manifest;
import android.app.Activity;
import android.content.pm.PackageManager;
import android.os.Build;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;

import org.chromium.base.ContextUtils;
import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.TimeUtils;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.actor.ActorMetrics;
import org.chromium.chrome.browser.actor.ActorMetrics.ActorNotificationOptInEligibility;
import org.chromium.chrome.browser.actor.ui.R;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.glic.GlicEnabling;
import org.chromium.chrome.browser.glic.GlicEnablingJni;
import org.chromium.chrome.browser.notifications.permissions.NotificationPermissionChangeNotifier;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.browser_ui.notifications.NotificationProxyUtils;
import org.chromium.components.messages.DismissReason;
import org.chromium.components.messages.MessageBannerProperties;
import org.chromium.components.messages.MessageDispatcher;
import org.chromium.components.messages.MessageIdentifier;
import org.chromium.components.messages.PrimaryActionClickBehavior;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.permissions.PermissionCallback;

import java.util.concurrent.TimeUnit;

/** Unit tests for {@link ActorNotificationEnablingMessageController}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(sdk = Build.VERSION_CODES.TIRAMISU)
@EnableFeatures({
    ChromeFeatureList.ACTOR_NOTIFICATION_OPT_IN_MESSAGE,
    ChromeFeatureList.GLIC_BACKGROUND_ACTUATION,
})
public class ActorNotificationEnablingMessageControllerTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Rule public final FakeTimeTestRule mFakeTimeTestRule = new FakeTimeTestRule();

    private static final String NOTIF_PERM = Manifest.permission.POST_NOTIFICATIONS;
    private static final String ANDROID_REQUEST_TIMESTAMP_KEY =
            "AndroidPermissionRequestTimestamp::" + NOTIF_PERM;
    private static final int TASK_ID = 101;
    private static final int TASK_ID_2 = 102;

    @Mock private WindowAndroid mWindowAndroid;
    @Mock private Profile mProfile;
    @Mock private MessageDispatcher mMessageDispatcher;
    @Mock private GlicEnabling.Natives mGlicEnablingJniMock;
    @Mock private ActorNotificationEnablingMessageController.Observer mControllerObserver;
    @Mock private ActorNotificationEnablingMessageController.Observer mStaleControllerObserver;

    private Activity mActivity;
    private SharedPreferencesManager mPrefs;
    private UnownedUserDataHost mUserDataHost;
    private SettableMonotonicObservableSupplier<Profile> mProfileSupplier;
    private ActorNotificationEnablingMessageController mController;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).create().get();
        mPrefs = ChromeSharedPreferences.getInstance();
        clearTestPrefs();

        mUserDataHost = new UnownedUserDataHost();
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(mUserDataHost);

        GlicEnablingJni.setInstanceForTesting(mGlicEnablingJniMock);
        when(mGlicEnablingJniMock.isEnabledForProfile(mProfile)).thenReturn(true);
        when(mProfile.isOffTheRecord()).thenReturn(false);
        when(mWindowAndroid.isDestroyed()).thenReturn(false);
        when(mWindowAndroid.hasPermission(NOTIF_PERM)).thenReturn(false);
        when(mWindowAndroid.canRequestPermission(NOTIF_PERM)).thenReturn(true);

        mProfileSupplier = ObservableSuppliers.createMonotonic(mProfile);
        mController =
                new ActorNotificationEnablingMessageController(
                        mActivity, mWindowAndroid, mProfileSupplier, mMessageDispatcher);
    }

    @After
    public void tearDown() {
        mController.destroy();
        mUserDataHost.destroy();
        clearTestPrefs();
    }

    private void clearTestPrefs() {
        mPrefs.removeKey(ChromePreferenceKeys.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_IMPRESSION_COUNT);
        mPrefs.removeKey(ChromePreferenceKeys.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_LAST_SHOWN_TIME_MS);
        mPrefs.removeKey(ChromePreferenceKeys.NOTIFICATION_PERMISSION_RATIONALE_TIMESTAMP_KEY);
        mPrefs.removeKey(ChromePreferenceKeys.NOTIFICATION_PERMISSION_FIRST_REQUEST_TIMESTAMP);
        ContextUtils.getAppSharedPreferences().edit().remove(ANDROID_REQUEST_TIMESTAMP_KEY).apply();
    }

    @Test
    public void testUnownedUserData_AttachFromAndDetach() {
        assertNull(ActorNotificationEnablingMessageController.from(null));
        assertNull(ActorNotificationEnablingMessageController.from(mWindowAndroid));

        ActorNotificationEnablingMessageController.attach(mWindowAndroid, mController);
        assertSame(mController, ActorNotificationEnablingMessageController.from(mWindowAndroid));

        ActorNotificationEnablingMessageController.detach(mController);
        assertNull(ActorNotificationEnablingMessageController.from(mWindowAndroid));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ACTOR_NOTIFICATION_OPT_IN_MESSAGE)
    public void testMaybeShowMessage_FlagDisabled_DoesNotShowAndRecordsMetric() {
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_ELIGIBILITY,
                        ActorNotificationOptInEligibility.FEATURE_DISABLED);

        assertFalse(mController.maybeShowMessage());
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
        watcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ACTOR_NOTIFICATION_OPT_IN_MESSAGE)
    public void testMaybeShowMessage_FlagDisabledWithImpressionCap_RecordsFeatureDisabled() {
        mPrefs.writeInt(
                ChromePreferenceKeys.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_IMPRESSION_COUNT,
                ActorNotificationEnablingMessageController.MAX_IMPRESSIONS);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_ELIGIBILITY,
                        ActorNotificationOptInEligibility.FEATURE_DISABLED);

        assertFalse(mController.maybeShowMessage());
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
        watcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.GLIC_BACKGROUND_ACTUATION)
    public void testMaybeShowMessage_BackgroundActuationDisabled_DoesNotShow() {
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_ELIGIBILITY,
                        ActorNotificationOptInEligibility.CONTEXT_INELIGIBLE);

        assertFalse(mController.maybeShowMessage());
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
        watcher.assertExpected();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S_V2)
    public void testMaybeShowMessage_PreTiramisuSdk_DoesNotShow() {
        assertFalse(mController.maybeShowMessage());
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
    }

    @Test
    public void testMaybeShowMessage_ActivityFinishing_DoesNotShow() {
        mActivity.finish();
        assertFalse(mController.maybeShowMessage());
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
    }

    @Test
    public void testMaybeShowMessage_WindowDestroyed_DoesNotShow() {
        when(mWindowAndroid.isDestroyed()).thenReturn(true);
        assertFalse(mController.maybeShowMessage());
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
    }

    @Test
    public void testMaybeShowMessage_OffTheRecord_DoesNotShow() {
        when(mProfile.isOffTheRecord()).thenReturn(true);
        assertFalse(mController.maybeShowMessage());
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
    }

    @Test
    public void testMaybeShowMessage_GlicDisabled_DoesNotShow() {
        when(mGlicEnablingJniMock.isEnabledForProfile(mProfile)).thenReturn(false);
        assertFalse(mController.maybeShowMessage());
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
    }

    @Test
    public void testMaybeShowMessage_AlreadyHasPermission_DoesNotShowAndRecordsMetric() {
        when(mWindowAndroid.hasPermission(NOTIF_PERM)).thenReturn(true);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_ELIGIBILITY,
                        ActorNotificationOptInEligibility.ALREADY_GRANTED);

        assertFalse(mController.maybeShowMessage());
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
        watcher.assertExpected();
    }

    @Test
    public void testMaybeShowMessage_CannotRequestPermission_DoesNotShowAndRecordsMetric() {
        when(mWindowAndroid.canRequestPermission(NOTIF_PERM)).thenReturn(false);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_ELIGIBILITY,
                        ActorNotificationOptInEligibility.CANNOT_REQUEST_PERMISSION);

        assertFalse(mController.maybeShowMessage());
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
        watcher.assertExpected();
    }

    @Test
    public void testMaybeShowMessage_StartupRationaleCooldownActive_DoesNotShowAndRecordsMetric() {
        mPrefs.writeLong(
                ChromePreferenceKeys.NOTIFICATION_PERMISSION_RATIONALE_TIMESTAMP_KEY,
                TimeUtils.currentTimeMillis());
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_ELIGIBILITY,
                        ActorNotificationOptInEligibility.STARTUP_PROMPT_COOLDOWN);

        assertFalse(mController.maybeShowMessage());
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
        watcher.assertExpected();

        mFakeTimeTestRule.advanceMillis(ActorNotificationEnablingMessageController.COOLDOWN_MS);
        assertTrue(mController.maybeShowMessage());
        verify(mMessageDispatcher).enqueueWindowScopedMessage(any(), anyBoolean());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ACTOR_NOTIFICATION_OPT_IN_MESSAGE)
    public void testMaybeShowMessage_FlagDisabledAndAlreadyGranted_RecordsAlreadyGranted() {
        when(mWindowAndroid.hasPermission(NOTIF_PERM)).thenReturn(true);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_ELIGIBILITY,
                        ActorNotificationOptInEligibility.ALREADY_GRANTED);

        assertFalse(mController.maybeShowMessage());
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
        watcher.assertExpected();
    }

    @Test
    public void testMaybeShowMessage_StartupFirstRequestTimestamp_DoesNotSuppress() {
        mPrefs.writeLong(
                ChromePreferenceKeys.NOTIFICATION_PERMISSION_FIRST_REQUEST_TIMESTAMP,
                TimeUtils.currentTimeMillis());
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_ELIGIBILITY,
                        ActorNotificationOptInEligibility.ELIGIBLE);

        assertTrue(mController.maybeShowMessage());
        verify(mMessageDispatcher).enqueueWindowScopedMessage(any(), anyBoolean());
        watcher.assertExpected();
    }

    @Test
    public void testMaybeShowMessage_AndroidRequestTimestampCooldown_DoesNotShowAndRecordsMetric() {
        ContextUtils.getAppSharedPreferences()
                .edit()
                .putLong(ANDROID_REQUEST_TIMESTAMP_KEY, TimeUtils.currentTimeMillis())
                .apply();
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_ELIGIBILITY,
                        ActorNotificationOptInEligibility.STARTUP_PROMPT_COOLDOWN);

        assertFalse(mController.maybeShowMessage());
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
        watcher.assertExpected();

        mFakeTimeTestRule.advanceMillis(ActorNotificationEnablingMessageController.COOLDOWN_MS);
        assertTrue(mController.maybeShowMessage());
        verify(mMessageDispatcher).enqueueWindowScopedMessage(any(), anyBoolean());
    }

    @Test
    public void testMaybeShowMessage_ManageDenyCooldownCheckedBeforeStartupPrompt() {
        long nowMs = TimeUtils.currentTimeMillis();
        ContextUtils.getAppSharedPreferences()
                .edit()
                .putLong(ANDROID_REQUEST_TIMESTAMP_KEY, nowMs)
                .apply();
        mPrefs.writeInt(ChromePreferenceKeys.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_IMPRESSION_COUNT, 1);
        mPrefs.writeLong(
                ChromePreferenceKeys.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_LAST_SHOWN_TIME_MS, nowMs);

        var cooldownWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_ELIGIBILITY,
                        ActorNotificationOptInEligibility.COOLDOWN_ACTIVE);
        assertFalse(mController.maybeShowMessage());
        cooldownWatcher.assertExpected();

        mPrefs.writeInt(
                ChromePreferenceKeys.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_IMPRESSION_COUNT,
                ActorNotificationEnablingMessageController.MAX_IMPRESSIONS);
        var capWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_ELIGIBILITY,
                        ActorNotificationOptInEligibility.IMPRESSION_CAP_REACHED);
        assertFalse(mController.maybeShowMessage());
        capWatcher.assertExpected();
    }

    @Test
    public void testMaybeShowMessage_ImpressionCapReached_DoesNotShowAndRecordsMetric() {
        mPrefs.writeInt(
                ChromePreferenceKeys.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_IMPRESSION_COUNT,
                ActorNotificationEnablingMessageController.MAX_IMPRESSIONS);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_ELIGIBILITY,
                        ActorNotificationOptInEligibility.IMPRESSION_CAP_REACHED);

        assertFalse(mController.maybeShowMessage());
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
        watcher.assertExpected();
    }

    @Test
    public void testMaybeShowMessage_CooldownActiveThenElapsedAcrossSessions() {
        mPrefs.writeInt(ChromePreferenceKeys.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_IMPRESSION_COUNT, 1);
        mPrefs.writeLong(
                ChromePreferenceKeys.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_LAST_SHOWN_TIME_MS,
                TimeUtils.currentTimeMillis());

        var cooldownWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_ELIGIBILITY,
                        ActorNotificationOptInEligibility.COOLDOWN_ACTIVE);
        assertFalse(mController.maybeShowMessage());
        verify(mMessageDispatcher, never()).enqueueWindowScopedMessage(any(), anyBoolean());
        cooldownWatcher.assertExpected();

        mFakeTimeTestRule.advanceMillis(ActorNotificationEnablingMessageController.COOLDOWN_MS);
        ActorNotificationEnablingMessageController newSessionController =
                new ActorNotificationEnablingMessageController(
                        mActivity, mWindowAndroid, mProfileSupplier, mMessageDispatcher);
        var eligibleWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_ELIGIBILITY,
                        ActorNotificationOptInEligibility.ELIGIBLE);
        assertTrue(newSessionController.maybeShowMessage());
        verify(mMessageDispatcher).enqueueWindowScopedMessage(any(), anyBoolean());
        eligibleWatcher.assertExpected();
        newSessionController.destroy();
    }

    @Test
    public void testMaybeShowMessage_AlreadyShowing_RecordsAlreadyShowingAndSkips() {
        assertTrue(mController.maybeShowMessage());

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_ELIGIBILITY,
                        ActorNotificationOptInEligibility.ALREADY_SHOWING);
        assertFalse(mController.maybeShowMessage());
        verify(mMessageDispatcher).enqueueWindowScopedMessage(any(), anyBoolean());
        watcher.assertExpected();
    }

    @Test
    public void testMaybeShowMessage_ModelPropertiesAndImpressionGating() {
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_ELIGIBILITY,
                        ActorNotificationOptInEligibility.ELIGIBLE);

        assertTrue(mController.maybeShowMessage());

        ArgumentCaptor<PropertyModel> modelCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(modelCaptor.capture(), anyBoolean());
        watcher.assertExpected();

        PropertyModel model = modelCaptor.getValue();
        assertEquals(
                MessageIdentifier.ACTOR_NOTIFICATION_OPT_IN,
                model.get(MessageBannerProperties.MESSAGE_IDENTIFIER));
        assertEquals(
                mActivity.getString(R.string.actor_notification_prompt_toast_title),
                model.get(MessageBannerProperties.TITLE));
        assertEquals(
                mActivity.getString(R.string.actor_notification_prompt_toast_body),
                model.get(MessageBannerProperties.DESCRIPTION));
        assertEquals(
                mActivity.getString(R.string.actor_notification_prompt_toast_manage_button),
                model.get(MessageBannerProperties.PRIMARY_BUTTON_TEXT));
        assertEquals(
                R.drawable.ic_spark_blue_24dp, model.get(MessageBannerProperties.ICON_RESOURCE_ID));
        // Left unset so the banner applies its default primary icon tint, like other messages.
        assertFalse(model.getAllSetProperties().contains(MessageBannerProperties.ICON_TINT_COLOR));

        model.get(MessageBannerProperties.ON_FULLY_VISIBLE).onResult(false);
        assertEquals(
                0,
                mPrefs.readInt(
                        ChromePreferenceKeys.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_IMPRESSION_COUNT,
                        0));

        long shownTimeMs = TimeUtils.currentTimeMillis();
        model.get(MessageBannerProperties.ON_FULLY_VISIBLE).onResult(true);
        model.get(MessageBannerProperties.ON_FULLY_VISIBLE).onResult(true);
        assertEquals(
                1,
                mPrefs.readInt(
                        ChromePreferenceKeys.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_IMPRESSION_COUNT,
                        0));
        assertEquals(
                shownTimeMs,
                mPrefs.readLong(
                        ChromePreferenceKeys.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_LAST_SHOWN_TIME_MS,
                        0L));

        mFakeTimeTestRule.advanceMillis(TimeUnit.DAYS.toMillis(3));
        model.get(MessageBannerProperties.ON_DISMISSED).onResult(DismissReason.TIMER);
        var cooldownWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_ELIGIBILITY,
                        ActorNotificationOptInEligibility.COOLDOWN_ACTIVE);
        assertFalse(mController.maybeShowMessage());
        cooldownWatcher.assertExpected();

        mFakeTimeTestRule.advanceMillis(
                ActorNotificationEnablingMessageController.COOLDOWN_MS - TimeUnit.DAYS.toMillis(3));
        assertTrue(mController.maybeShowMessage());
        ArgumentCaptor<PropertyModel> secondModelCaptor =
                ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher, times(2))
                .enqueueWindowScopedMessage(secondModelCaptor.capture(), anyBoolean());
        secondModelCaptor.getValue().get(MessageBannerProperties.ON_FULLY_VISIBLE).onResult(true);
        assertEquals(
                2,
                mPrefs.readInt(
                        ChromePreferenceKeys.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_IMPRESSION_COUNT,
                        0));
    }

    @Test
    public void testOnFullyVisible_StaleModelAfterDismiss_DoesNotRecordImpression() {
        assertTrue(mController.maybeShowMessage());
        ArgumentCaptor<PropertyModel> modelCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(modelCaptor.capture(), anyBoolean());
        PropertyModel staleModel = modelCaptor.getValue();

        mController.dismissActiveMessage(DismissReason.DISMISSED_BY_FEATURE);
        assertTrue(mController.maybeShowMessage());
        staleModel.get(MessageBannerProperties.ON_FULLY_VISIBLE).onResult(true);

        assertEquals(
                0,
                mPrefs.readInt(
                        ChromePreferenceKeys.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_IMPRESSION_COUNT,
                        0));

        staleModel.get(MessageBannerProperties.ON_DISMISSED).onResult(DismissReason.TIMER);
        var alreadyShowingWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_ELIGIBILITY,
                        ActorNotificationOptInEligibility.ALREADY_SHOWING);
        assertFalse(mController.maybeShowMessage());
        alreadyShowingWatcher.assertExpected();
    }

    @Test
    public void testDismissMessageForTask_MatchesOnlyAssociatedTask() {
        assertTrue(mController.maybeShowMessageForTask(TASK_ID));
        ArgumentCaptor<PropertyModel> modelCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(modelCaptor.capture(), anyBoolean());
        PropertyModel model = modelCaptor.getValue();

        mController.dismissMessageForTask(TASK_ID_2);
        verify(mMessageDispatcher, never()).dismissMessage(any(), any(Integer.class));

        mController.dismissMessageForTask(TASK_ID);
        verify(mMessageDispatcher).dismissMessage(model, DismissReason.DISMISSED_BY_FEATURE);
    }

    @Test
    public void testDestroyWhileShowing_DismissesAndDetaches() {
        ActorNotificationEnablingMessageController.attach(mWindowAndroid, mController);
        assertTrue(mController.maybeShowMessage());
        ArgumentCaptor<PropertyModel> modelCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(modelCaptor.capture(), anyBoolean());

        mController.destroy();

        verify(mMessageDispatcher)
                .dismissMessage(modelCaptor.getValue(), DismissReason.ACTIVITY_DESTROYED);
        assertNull(ActorNotificationEnablingMessageController.from(mWindowAndroid));
    }

    @Test
    public void testPrimaryAction_RequestsPermissionAndUpdatesProxyOnGrant() {
        assertTrue(mController.maybeShowMessage());
        ArgumentCaptor<PropertyModel> modelCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(modelCaptor.capture(), anyBoolean());
        PropertyModel model = modelCaptor.getValue();

        int clickBehavior = model.get(MessageBannerProperties.ON_PRIMARY_ACTION).get();
        assertEquals(PrimaryActionClickBehavior.DISMISS_IMMEDIATELY, clickBehavior);

        ArgumentCaptor<String[]> permsCaptor = ArgumentCaptor.forClass(String[].class);
        ArgumentCaptor<PermissionCallback> callbackCaptor =
                ArgumentCaptor.forClass(PermissionCallback.class);
        verify(mWindowAndroid).requestPermissions(permsCaptor.capture(), callbackCaptor.capture());
        assertArrayEquals(new String[] {NOTIF_PERM}, permsCaptor.getValue());

        NotificationPermissionChangeNotifier.Observer permissionObserver =
                mock(NotificationPermissionChangeNotifier.Observer.class);
        NotificationPermissionChangeNotifier.addObserver(permissionObserver);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_PERMISSION_PROMPT_RESULT,
                        true);
        NotificationProxyUtils.setNotificationEnabled(false);
        try {
            callbackCaptor
                    .getValue()
                    .onRequestPermissionsResult(
                            new String[] {NOTIF_PERM},
                            new int[] {PackageManager.PERMISSION_GRANTED});
            assertTrue(NotificationProxyUtils.areNotificationsEnabled());
            verify(permissionObserver).onAppNotificationPermissionChanged(true);
            watcher.assertExpected();
        } finally {
            NotificationPermissionChangeNotifier.removeObserver(permissionObserver);
        }
    }

    @Test
    public void testPrimaryAction_DeniedPermissionResult_UpdatesProxyAndRecordsMetric() {
        assertTrue(mController.maybeShowMessage());
        ArgumentCaptor<PropertyModel> modelCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(modelCaptor.capture(), anyBoolean());
        PropertyModel model = modelCaptor.getValue();

        assertEquals(
                PrimaryActionClickBehavior.DISMISS_IMMEDIATELY,
                (int) model.get(MessageBannerProperties.ON_PRIMARY_ACTION).get());
        ArgumentCaptor<PermissionCallback> callbackCaptor =
                ArgumentCaptor.forClass(PermissionCallback.class);
        verify(mWindowAndroid).requestPermissions(any(), callbackCaptor.capture());

        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        ActorMetrics.ACTOR_NOTIFICATION_OPT_IN_MESSAGE_PERMISSION_PROMPT_RESULT,
                        false);
        NotificationProxyUtils.setNotificationEnabled(true);
        callbackCaptor
                .getValue()
                .onRequestPermissionsResult(
                        new String[] {NOTIF_PERM}, new int[] {PackageManager.PERMISSION_DENIED});
        assertFalse(NotificationProxyUtils.areNotificationsEnabled());
        watcher.assertExpected();
    }

    @Test
    public void testMessageFullyVisibleSupplier_FollowsVisibilityUntilDismissed() {
        assertTrue(mController.maybeShowMessageForTask(TASK_ID));
        PropertyModel model = captureEnqueuedMessage();
        assertFalse(mController.getMessageFullyVisibleSupplier().get());

        model.get(MessageBannerProperties.ON_FULLY_VISIBLE).onResult(true);
        assertTrue(mController.getMessageFullyVisibleSupplier().get());
        model.get(MessageBannerProperties.ON_FULLY_VISIBLE).onResult(false);
        assertFalse(mController.getMessageFullyVisibleSupplier().get());
        model.get(MessageBannerProperties.ON_FULLY_VISIBLE).onResult(true);
        assertTrue(mController.getMessageFullyVisibleSupplier().get());

        model.get(MessageBannerProperties.ON_DISMISSED).onResult(DismissReason.GESTURE);
        assertFalse(mController.getMessageFullyVisibleSupplier().get());
    }

    @Test
    public void testMessageFullyVisibleSupplier_FalseAfterFeatureDismiss() {
        assertTrue(mController.maybeShowMessageForTask(TASK_ID));
        captureEnqueuedMessage().get(MessageBannerProperties.ON_FULLY_VISIBLE).onResult(true);

        mController.dismissMessageForTask(TASK_ID);

        assertFalse(mController.getMessageFullyVisibleSupplier().get());
    }

    @Test
    public void testMessageFullyVisibleSupplier_FalseAfterDestroy() {
        assertTrue(mController.maybeShowMessage());
        captureEnqueuedMessage().get(MessageBannerProperties.ON_FULLY_VISIBLE).onResult(true);

        mController.destroy();

        assertFalse(mController.getMessageFullyVisibleSupplier().get());
    }

    @Test
    public void testMessageFullyVisibleSupplier_StaleMessageDoesNotBecomeVisible() {
        assertTrue(mController.maybeShowMessage());
        PropertyModel staleModel = captureEnqueuedMessage();
        mController.dismissActiveMessage(DismissReason.DISMISSED_BY_FEATURE);
        assertTrue(mController.maybeShowMessage());

        staleModel.get(MessageBannerProperties.ON_FULLY_VISIBLE).onResult(true);

        assertFalse(mController.getMessageFullyVisibleSupplier().get());
    }

    private PropertyModel captureEnqueuedMessage() {
        ArgumentCaptor<PropertyModel> modelCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(modelCaptor.capture(), anyBoolean());
        return modelCaptor.getValue();
    }

    @Test
    public void testPermissionGrantedForTask_AfterMessageDismissed_NotifiesObserver() {
        mController.setObserver(mControllerObserver);
        assertTrue(mController.maybeShowMessageForTask(TASK_ID));

        PermissionCallback callback = clickPrimaryAction();
        callback.onRequestPermissionsResult(
                new String[] {NOTIF_PERM}, new int[] {PackageManager.PERMISSION_GRANTED});

        verify(mControllerObserver).onPermissionGrantedForTask(TASK_ID);
    }

    @Test
    public void testPermissionDeniedForTask_DoesNotNotifyObserver() {
        mController.setObserver(mControllerObserver);
        assertTrue(mController.maybeShowMessageForTask(TASK_ID));

        PermissionCallback callback = clickPrimaryAction();
        callback.onRequestPermissionsResult(
                new String[] {NOTIF_PERM}, new int[] {PackageManager.PERMISSION_DENIED});

        verify(mControllerObserver, never()).onPermissionGrantedForTask(anyInt());
    }

    @Test
    public void testPermissionGrantedWithoutTask_DoesNotNotifyObserver() {
        mController.setObserver(mControllerObserver);
        assertTrue(mController.maybeShowMessage());

        PermissionCallback callback = clickPrimaryAction();
        callback.onRequestPermissionsResult(
                new String[] {NOTIF_PERM}, new int[] {PackageManager.PERMISSION_GRANTED});

        verify(mControllerObserver, never()).onPermissionGrantedForTask(anyInt());
    }

    @Test
    public void testRemoveObserver_StaleObserver_KeepsCurrentObserver() {
        mController.setObserver(mStaleControllerObserver);
        mController.setObserver(mControllerObserver);
        mController.removeObserver(mStaleControllerObserver);
        assertTrue(mController.maybeShowMessageForTask(TASK_ID));

        PermissionCallback callback = clickPrimaryAction();
        callback.onRequestPermissionsResult(
                new String[] {NOTIF_PERM}, new int[] {PackageManager.PERMISSION_GRANTED});

        verify(mControllerObserver).onPermissionGrantedForTask(TASK_ID);
        verify(mStaleControllerObserver, never()).onPermissionGrantedForTask(anyInt());
    }

    @Test
    public void testRemoveObserver_CurrentObserver_StopsNotifying() {
        mController.setObserver(mControllerObserver);
        mController.removeObserver(mControllerObserver);
        assertTrue(mController.maybeShowMessageForTask(TASK_ID));

        PermissionCallback callback = clickPrimaryAction();
        callback.onRequestPermissionsResult(
                new String[] {NOTIF_PERM}, new int[] {PackageManager.PERMISSION_GRANTED});

        verify(mControllerObserver, never()).onPermissionGrantedForTask(anyInt());
    }

    // Clicks Manage on the enqueued message, then dismisses it the way the message system does for
    // DISMISS_IMMEDIATELY, and returns the pending OS permission prompt callback.
    private PermissionCallback clickPrimaryAction() {
        ArgumentCaptor<PropertyModel> modelCaptor = ArgumentCaptor.forClass(PropertyModel.class);
        verify(mMessageDispatcher).enqueueWindowScopedMessage(modelCaptor.capture(), anyBoolean());
        PropertyModel model = modelCaptor.getValue();
        assertEquals(
                PrimaryActionClickBehavior.DISMISS_IMMEDIATELY,
                (int) model.get(MessageBannerProperties.ON_PRIMARY_ACTION).get());
        model.get(MessageBannerProperties.ON_DISMISSED).onResult(DismissReason.PRIMARY_ACTION);
        ArgumentCaptor<PermissionCallback> callbackCaptor =
                ArgumentCaptor.forClass(PermissionCallback.class);
        verify(mWindowAndroid).requestPermissions(any(), callbackCaptor.capture());
        return callbackCaptor.getValue();
    }
}
