// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.finds;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.content.Intent;
import android.provider.Settings;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.notifications.channels.ChromeChannelDefinitions.ChannelId;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxy;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxyFactory;
import org.chromium.components.browser_ui.notifications.NotificationProxyUtils;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

/** Unit tests for {@link FindsUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class FindsUtilsUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private BaseNotificationManagerProxy mNotificationManagerProxy;
    @Mock private Profile mProfile;
    @Mock private PrefService mPrefService;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private Runnable mOnDismiss;
    @Captor private ArgumentCaptor<Callback<NotificationChannel>> mChannelCallbackCaptor;

    private Activity mActivity;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).create().get();
        BaseNotificationManagerProxyFactory.setInstanceForTesting(mNotificationManagerProxy);
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);
    }

    @Test
    public void testIsFindsChannelCreated_ChannelDoesNotExist() {
        doAnswer(
                        invocation -> {
                            Callback<NotificationChannel> callback = invocation.getArgument(1);
                            callback.onResult(null);
                            return null;
                        })
                .when(mNotificationManagerProxy)
                .getNotificationChannel(eq(ChannelId.CHROME_FINDS), any());

        FindsUtils.isFindsChannelCreated(
                (channelExists) -> {
                    assertFalse(channelExists);
                });
    }

    @Test
    public void testIsFindsChannelCreated_ChannelExists() {
        NotificationChannel channel =
                new NotificationChannel(
                        ChannelId.CHROME_FINDS, "Finds", NotificationManager.IMPORTANCE_LOW);
        doAnswer(
                        invocation -> {
                            Callback<NotificationChannel> callback = invocation.getArgument(1);
                            callback.onResult(channel);
                            return null;
                        })
                .when(mNotificationManagerProxy)
                .getNotificationChannel(eq(ChannelId.CHROME_FINDS), any());

        NotificationProxyUtils.setNotificationEnabledForTest(true);

        FindsUtils.isFindsChannelCreated(
                (channelExists) -> {
                    assertTrue(channelExists);
                });
    }

    @Test
    public void testIsFindsChannelCreated_AlreadyExistsButDisabled() {
        NotificationChannel channel =
                new NotificationChannel(
                        ChannelId.CHROME_FINDS, "Finds", NotificationManager.IMPORTANCE_NONE);
        doAnswer(
                        invocation -> {
                            Callback<NotificationChannel> callback = invocation.getArgument(1);
                            callback.onResult(channel);
                            return null;
                        })
                .when(mNotificationManagerProxy)
                .getNotificationChannel(eq(ChannelId.CHROME_FINDS), any());

        NotificationProxyUtils.setNotificationEnabledForTest(true);

        FindsUtils.isFindsChannelCreated(
                (channelExists) -> {
                    assertTrue(channelExists);
                });
    }

    @Test
    public void testAreFindsNotificationsEnabled_AppNotificationsDisabled() {
        NotificationProxyUtils.setNotificationEnabledForTest(false);
        FindsUtils.areFindsNotificationsEnabled(
                (enabled) -> {
                    assertFalse(enabled);
                });
    }

    @Test
    public void testAreFindsNotificationsEnabled_ChannelNotInitialized() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        doAnswer(
                        invocation -> {
                            Callback<NotificationChannel> callback = invocation.getArgument(1);
                            callback.onResult(null);
                            return null;
                        })
                .when(mNotificationManagerProxy)
                .getNotificationChannel(eq(ChannelId.CHROME_FINDS), any());

        FindsUtils.areFindsNotificationsEnabled(
                (enabled) -> {
                    assertFalse(enabled);
                });
    }

    @Test
    public void testAreFindsNotificationsEnabled_ChannelDisabled() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        NotificationChannel channel =
                new NotificationChannel(
                        ChannelId.CHROME_FINDS, "Finds", NotificationManager.IMPORTANCE_NONE);
        doAnswer(
                        invocation -> {
                            Callback<NotificationChannel> callback = invocation.getArgument(1);
                            callback.onResult(channel);
                            return null;
                        })
                .when(mNotificationManagerProxy)
                .getNotificationChannel(eq(ChannelId.CHROME_FINDS), any());

        FindsUtils.areFindsNotificationsEnabled(
                (enabled) -> {
                    assertFalse(enabled);
                });
    }

    @Test
    public void testAreFindsNotificationsEnabled_Enabled() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        NotificationChannel channel =
                new NotificationChannel(
                        ChannelId.CHROME_FINDS, "Finds", NotificationManager.IMPORTANCE_LOW);
        doAnswer(
                        invocation -> {
                            Callback<NotificationChannel> callback = invocation.getArgument(1);
                            callback.onResult(channel);
                            return null;
                        })
                .when(mNotificationManagerProxy)
                .getNotificationChannel(eq(ChannelId.CHROME_FINDS), any());

        FindsUtils.areFindsNotificationsEnabled(
                (enabled) -> {
                    assertTrue(enabled);
                });
    }

    @Test
    public void testLaunchFindsNotificationSettings_AppNotificationsEnabled() {
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        NotificationProxyUtils.setNotificationEnabledForTest(true);

        FindsUtils.launchFindsNotificationSettings(activity);

        Intent intent = shadowOf(activity).getNextStartedActivity();
        assertNotNull(intent);
        assertEquals(Settings.ACTION_CHANNEL_NOTIFICATION_SETTINGS, intent.getAction());
        assertEquals(activity.getPackageName(), intent.getStringExtra(Settings.EXTRA_APP_PACKAGE));
        assertEquals(ChannelId.CHROME_FINDS, intent.getStringExtra(Settings.EXTRA_CHANNEL_ID));
    }

    @Test
    public void testLaunchFindsNotificationSettings_AppNotificationsDisabled() {
        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        NotificationProxyUtils.setNotificationEnabledForTest(false);

        FindsUtils.launchFindsNotificationSettings(activity);

        Intent intent = shadowOf(activity).getNextStartedActivity();
        assertNotNull(intent);
        assertEquals(Settings.ACTION_APP_NOTIFICATION_SETTINGS, intent.getAction());
        assertEquals(activity.getPackageName(), intent.getStringExtra(Settings.EXTRA_APP_PACKAGE));
    }

    @Test
    public void testAcceptOptIn_ProfileAlive_CompletesOptIn() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        NotificationChannel channel =
                new NotificationChannel(
                        ChannelId.CHROME_FINDS, "Finds", NotificationManager.IMPORTANCE_DEFAULT);

        FindsUtils.acceptOptIn(mActivity, mProfile, mSnackbarManager, mOnDismiss);

        verify(mNotificationManagerProxy)
                .getNotificationChannel(
                        eq(ChannelId.CHROME_FINDS), mChannelCallbackCaptor.capture());
        mChannelCallbackCaptor.getValue().onResult(channel);

        verify(mNotificationManagerProxy, times(2))
                .getNotificationChannel(
                        eq(ChannelId.CHROME_FINDS), mChannelCallbackCaptor.capture());
        mChannelCallbackCaptor.getValue().onResult(channel);

        verify(mOnDismiss).run();
        verify(mSnackbarManager).showSnackbar(any());
        verify(mPrefService).setBoolean(FindsUtils.FINDS_OPT_IN_PROMO_USER_INTERACTED, true);
        assertNull(shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    public void testAcceptOptIn_ProfileAlreadyShuttingDown_NoOp() {
        when(mProfile.shutdownStarted()).thenReturn(true);

        FindsUtils.acceptOptIn(mActivity, mProfile, mSnackbarManager, mOnDismiss);

        verifyNoInteractions(mNotificationManagerProxy, mSnackbarManager, mPrefService, mOnDismiss);
        assertNull(shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    public void testAcceptOptIn_ProfileShutdownBeforeChannelCreatedCallback_NoOp() {
        FindsUtils.acceptOptIn(mActivity, mProfile, mSnackbarManager, mOnDismiss);

        verify(mNotificationManagerProxy)
                .getNotificationChannel(
                        eq(ChannelId.CHROME_FINDS), mChannelCallbackCaptor.capture());
        when(mProfile.shutdownStarted()).thenReturn(true);
        mChannelCallbackCaptor.getValue().onResult(null);

        verify(mNotificationManagerProxy, never()).createNotificationChannel(any());
        verifyNoInteractions(mSnackbarManager, mPrefService, mOnDismiss);
        assertNull(shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    public void testAcceptOptIn_ProfileShutdownBeforeEnabledCallback_SkipsUiSideEffects() {
        NotificationProxyUtils.setNotificationEnabledForTest(true);
        NotificationChannel channel =
                new NotificationChannel(
                        ChannelId.CHROME_FINDS, "Finds", NotificationManager.IMPORTANCE_DEFAULT);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FindsMetrics.OPT_IN_HISTOGRAM,
                        FindsMetrics.FindsOptInEvent.ACCEPTED_FIRST_TIME);

        FindsUtils.acceptOptIn(mActivity, mProfile, mSnackbarManager, mOnDismiss);

        verify(mNotificationManagerProxy)
                .getNotificationChannel(
                        eq(ChannelId.CHROME_FINDS), mChannelCallbackCaptor.capture());
        mChannelCallbackCaptor.getValue().onResult(null);

        verify(mNotificationManagerProxy, times(2))
                .getNotificationChannel(
                        eq(ChannelId.CHROME_FINDS), mChannelCallbackCaptor.capture());
        when(mProfile.shutdownStarted()).thenReturn(true);
        mChannelCallbackCaptor.getValue().onResult(channel);

        verify(mNotificationManagerProxy).createNotificationChannel(any());
        verify(mPrefService).setBoolean(FindsUtils.FINDS_OPT_IN_PROMO_USER_INTERACTED, true);
        watcher.assertExpected();
        verifyNoInteractions(mSnackbarManager, mOnDismiss);
        assertNull(shadowOf(mActivity).getNextStartedActivity());
    }
}
