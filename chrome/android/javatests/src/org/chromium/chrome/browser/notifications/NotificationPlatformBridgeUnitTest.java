// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.notifications;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.when;

import android.app.Notification;
import android.graphics.Bitmap;
import android.os.Handler;
import android.os.Looper;

import androidx.test.filters.SmallTest;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.BaseJUnit4ClassRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.chrome.browser.notifications.channels.ChromeChannelDefinitions;
import org.chromium.chrome.browser.notifications.channels.SiteChannelsManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxy.StatusBarNotificationProxy;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxyFactory;
import org.chromium.components.browser_ui.notifications.MockNotificationManagerProxy;
import org.chromium.components.browser_ui.notifications.NotificationWrapper;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.test.NativeLibraryTestUtils;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.atomic.AtomicReference;

/** Unit tests for NotificationPlatformBridge. */
@RunWith(BaseJUnit4ClassRunner.class)
@Batch(Batch.UNIT_TESTS)
public class NotificationPlatformBridgeUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private PrefService mPrefService;
    @Mock private Profile mProfile;
    @Mock private NotificationPlatformBridge.Natives mNatives;

    @Before
    public void setUp() {
        NativeLibraryTestUtils.loadNativeLibraryNoBrowserProcess();
    }

    /**
     * Verifies that the getOriginFromTag method returns the origin for valid input, and null for
     * invalid input.
     *
     * <p>This is defined in functions in notification_id_generator.cc.
     */
    @Feature({"Browser", "Notifications"})
    @SmallTest
    @Test
    public void testGetOriginFromNotificationTag() {
        // The common case.
        assertEquals(
                "https://example.com",
                NotificationPlatformBridge.getOriginFromNotificationTag(
                        "p#https://example.com#42"));

        // Some invalid input.
        assertNull(
                NotificationPlatformBridge.getOriginFromNotificationTag(
                        "InvalidPrefix#https://example.com#this#tag#contains#the#separator"));
        assertNull(
                NotificationPlatformBridge.getOriginFromNotificationTag("SystemDownloadNotifier"));
        assertNull(NotificationPlatformBridge.getOriginFromNotificationTag(null));
        assertNull(NotificationPlatformBridge.getOriginFromNotificationTag(""));
        assertNull(NotificationPlatformBridge.getOriginFromNotificationTag("#"));
        assertNull(NotificationPlatformBridge.getOriginFromNotificationTag("#######"));
        assertNull(
                NotificationPlatformBridge.getOriginFromNotificationTag(
                        "SystemDownloadNotifier#NotificationPlatformBridge#42"));
        assertNull(
                NotificationPlatformBridge.getOriginFromNotificationTag(
                        "SystemDownloadNotifier#https://example.com#42"));
        assertNull(
                NotificationPlatformBridge.getOriginFromNotificationTag(
                        "NotificationPlatformBridge#SystemDownloadNotifier#42"));
    }

    /**
     * Verifies that the getOriginFromChannelId method returns the origin for a site channel, and
     * null for any other channel or a null channel id.
     */
    @Feature({"Browser", "Notifications"})
    @SmallTest
    @Test
    public void testGetOriginFromChannelId() {
        // Returns the expected origin for a channel id associated with a particular origin.
        assertEquals(
                "https://example.com",
                NotificationPlatformBridge.getOriginFromChannelId(
                        SiteChannelsManager.createChannelId("https://example.com", 62104680000L)));

        // Returns null for a channel id that is not associated with a particular origin.
        assertNull(
                NotificationPlatformBridge.getOriginFromChannelId(
                        ChromeChannelDefinitions.ChannelId.BROWSER));
        assertNull(
                NotificationPlatformBridge.getOriginFromChannelId(
                        ChromeChannelDefinitions.ChannelId.SITES));

        // Returns null if channel id is null.
        assertNull(NotificationPlatformBridge.getOriginFromChannelId(null));
    }

    /** Verifies that the makeDefaults method returns the generated notification defaults. */
    @Feature({"Browser", "Notifications"})
    @SmallTest
    @Test
    public void testMakeDefaults() {
        // 0 should be returned if pattern length is 0, silent is true, and vibration is enabled.
        assertEquals(0, NotificationPlatformBridge.makeDefaults(0, true, true));

        // Notification.DEFAULT_ALL should be returned if pattern length is 0, silent is false and
        // vibration is enabled.
        assertEquals(
                Notification.DEFAULT_ALL, NotificationPlatformBridge.makeDefaults(0, false, true));

        // Vibration should be removed from the defaults if pattern length is greater than 0, silent
        // is false, and vibration is enabled.
        assertEquals(
                Notification.DEFAULT_ALL & ~Notification.DEFAULT_VIBRATE,
                NotificationPlatformBridge.makeDefaults(10, false, true));

        // Vibration should be removed from the defaults if pattern length is greater than 0, silent
        // is false, and vibration is disabled.
        assertEquals(
                Notification.DEFAULT_ALL & ~Notification.DEFAULT_VIBRATE,
                NotificationPlatformBridge.makeDefaults(7, false, false));
    }

    /**
     * Verifies that the makeVibrationPattern method returns vibration pattern used in Android
     * notification.
     */
    @Feature({"Browser", "Notifications"})
    @SmallTest
    @Test
    public void testMakeVibrationPattern() {
        assertTrue(
                Arrays.equals(
                        new long[] {0, 100, 200, 300},
                        NotificationPlatformBridge.makeVibrationPattern(
                                new int[] {100, 200, 300})));
    }

    /**
     * Verifies that device connection notifications route to the channel matching their tag prefix.
     */
    @Feature({"Browser", "Notifications"})
    @SmallTest
    @Test
    public void testGetDeviceConnectionChannelId() {
        assertEquals(
                ChromeChannelDefinitions.ChannelId.HID,
                NotificationPlatformBridge.getDeviceConnectionChannelId(
                        "chrome://device_indicator/hid/Default"));
        assertEquals(
                ChromeChannelDefinitions.ChannelId.USB,
                NotificationPlatformBridge.getDeviceConnectionChannelId(
                        "chrome://device_indicator/usb/Default"));
        assertEquals(
                ChromeChannelDefinitions.ChannelId.SERIAL,
                NotificationPlatformBridge.getDeviceConnectionChannelId(
                        "chrome://device_indicator/serial/Default"));
        assertEquals(
                ChromeChannelDefinitions.ChannelId.BLUETOOTH,
                NotificationPlatformBridge.getDeviceConnectionChannelId(
                        "chrome://device_indicator/bluetooth/Default"));
    }

    /**
     * Verifies that device connection channel IDs map to their matching SystemNotificationType, and
     * unrecognized or null channel IDs fall back to UNKNOWN.
     */
    @Feature({"Browser", "Notifications"})
    @SmallTest
    @Test
    public void testGetDeviceConnectionSystemNotificationType() {
        assertEquals(
                NotificationUmaTracker.SystemNotificationType.HID,
                NotificationPlatformBridge.getDeviceConnectionSystemNotificationType(
                        ChromeChannelDefinitions.ChannelId.HID));
        assertEquals(
                NotificationUmaTracker.SystemNotificationType.USB,
                NotificationPlatformBridge.getDeviceConnectionSystemNotificationType(
                        ChromeChannelDefinitions.ChannelId.USB));
        assertEquals(
                NotificationUmaTracker.SystemNotificationType.SERIAL,
                NotificationPlatformBridge.getDeviceConnectionSystemNotificationType(
                        ChromeChannelDefinitions.ChannelId.SERIAL));
        assertEquals(
                NotificationUmaTracker.SystemNotificationType.BLUETOOTH,
                NotificationPlatformBridge.getDeviceConnectionSystemNotificationType(
                        ChromeChannelDefinitions.ChannelId.BLUETOOTH));
        assertEquals(
                NotificationUmaTracker.SystemNotificationType.UNKNOWN,
                NotificationPlatformBridge.getDeviceConnectionSystemNotificationType(
                        ChromeChannelDefinitions.ChannelId.BROWSER));
        assertEquals(
                NotificationUmaTracker.SystemNotificationType.UNKNOWN,
                NotificationPlatformBridge.getDeviceConnectionSystemNotificationType(null));
    }

    /**
     * Verifies that creating NotificationPlatformBridge cancels stale device indicator
     * notifications left over from a previous browser process while preserving other notifications.
     */
    @Feature({"Browser", "Notifications"})
    @SmallTest
    @Test
    public void testCleanupStaleDeviceNotificationsOnCreate() {
        MockNotificationManagerProxy mockProxy = new MockNotificationManagerProxy();
        BaseNotificationManagerProxyFactory.setInstanceForTesting(mockProxy);

        Notification testNotification =
                new Notification.Builder(
                                ContextUtils.getApplicationContext(),
                                ChromeChannelDefinitions.ChannelId.HID)
                        .build();
        mockProxy.notify(
                "chrome://device_indicator/hid/Default",
                NotificationPlatformBridge.PLATFORM_ID,
                testNotification);
        mockProxy.notify(
                "p#https://example.com#42",
                NotificationPlatformBridge.PLATFORM_ID,
                testNotification);
        assertEquals(2, mockProxy.getNotifications().size());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    NotificationPlatformBridge bridge = NotificationPlatformBridge.create(1L);
                    try {
                        List<MockNotificationManagerProxy.NotificationEntry> remaining =
                                mockProxy.getNotifications();
                        assertEquals(1, remaining.size());
                        assertEquals("p#https://example.com#42", remaining.get(0).tag);
                        assertEquals(NotificationPlatformBridge.PLATFORM_ID, remaining.get(0).id);
                    } finally {
                        bridge.destroy();
                    }
                });
    }

    /**
     * Verifies that if getActiveNotifications replies after NotificationPlatformBridge is
     * destroyed, no notifications are cancelled.
     */
    @Feature({"Browser", "Notifications"})
    @SmallTest
    @Test
    public void testCleanupStaleDeviceNotificationsAfterDestroyDoesNothing() {
        AtomicReference<Callback<List<? extends StatusBarNotificationProxy>>> pendingCallback =
                new AtomicReference<>();
        MockNotificationManagerProxy mockProxy =
                new MockNotificationManagerProxy() {
                    @Override
                    public void getActiveNotifications(
                            Callback<List<? extends StatusBarNotificationProxy>> callback) {
                        pendingCallback.set(callback);
                    }
                };
        BaseNotificationManagerProxyFactory.setInstanceForTesting(mockProxy);

        Notification testNotification =
                new Notification.Builder(
                                ContextUtils.getApplicationContext(),
                                ChromeChannelDefinitions.ChannelId.HID)
                        .build();
        mockProxy.notify(
                "chrome://device_indicator/hid/Default",
                NotificationPlatformBridge.PLATFORM_ID,
                testNotification);
        assertEquals(1, mockProxy.getNotifications().size());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    NotificationPlatformBridge bridge = NotificationPlatformBridge.create(1L);
                    bridge.destroy();
                    pendingCallback.get().onResult(mockProxy.getNotifications());
                    assertEquals(1, mockProxy.getNotifications().size());
                });
    }

    /**
     * Verifies that a device connection notification completes both async UI hops and posts with
     * the matching device channel and SystemNotificationType when neither closed nor destroyed.
     */
    @Feature({"Browser", "Notifications"})
    @SmallTest
    @Test
    public void testDeviceConnectionNotificationDisplayedWithMatchingChannel() throws Exception {
        final String notificationId = "chrome://device_indicator/hid/Default";
        CapturingNotificationManagerProxy mockProxy =
                runDisplayWithSecondHopAction(notificationId, null);
        List<MockNotificationManagerProxy.NotificationEntry> entries = mockProxy.getNotifications();
        assertEquals(1, entries.size());
        assertEquals(notificationId, entries.get(0).tag);
        assertEquals(
                ChromeChannelDefinitions.ChannelId.HID, entries.get(0).notification.getChannelId());
        List<NotificationWrapper> wrappers = mockProxy.getNotificationWrappers();
        assertEquals(1, wrappers.size());
        assertEquals(
                NotificationUmaTracker.SystemNotificationType.HID,
                wrappers.get(0).getMetadata().type);
    }

    /**
     * Verifies that closing a device connection notification between the first async hop (channel
     * lookup) and the second async hop (Promise.then in displayNotificationInternal) prevents a
     * stale notification from being posted.
     */
    @Feature({"Browser", "Notifications"})
    @SmallTest
    @Test
    public void testDeviceConnectionNotificationNotDisplayedIfClosedBeforeSecondHop()
            throws Exception {
        final String notificationId = "chrome://device_indicator/hid/Default";
        MockNotificationManagerProxy mockProxy =
                runDisplayWithSecondHopAction(
                        notificationId,
                        (bridge) ->
                                bridge.closeNotification(
                                        notificationId,
                                        /* scopeUrl= */ "",
                                        /* hasQueriedWebApkPackage= */ true,
                                        /* webApkPackage= */ ""));
        assertEquals(0, mockProxy.getNotifications().size());
    }

    /**
     * Verifies that destroying NotificationPlatformBridge between the first and second async UI
     * hops prevents a device connection notification from being posted.
     */
    @Feature({"Browser", "Notifications"})
    @SmallTest
    @Test
    public void testDeviceConnectionNotificationNotDisplayedIfDestroyedBeforeSecondHop()
            throws Exception {
        final String notificationId = "chrome://device_indicator/hid/Default";
        MockNotificationManagerProxy mockProxy =
                runDisplayWithSecondHopAction(notificationId, NotificationPlatformBridge::destroy);
        assertEquals(0, mockProxy.getNotifications().size());
    }

    private static class CapturingNotificationManagerProxy extends MockNotificationManagerProxy {
        private final List<NotificationWrapper> mNotificationWrappers = new ArrayList<>();

        @Override
        public void notify(NotificationWrapper notification) {
            mNotificationWrappers.add(notification);
            super.notify(notification);
        }

        List<NotificationWrapper> getNotificationWrappers() {
            return mNotificationWrappers;
        }
    }

    private CapturingNotificationManagerProxy runDisplayWithSecondHopAction(
            String notificationId, Callback<NotificationPlatformBridge> beforeSecondHopAction)
            throws Exception {
        CapturingNotificationManagerProxy mockProxy = new CapturingNotificationManagerProxy();
        BaseNotificationManagerProxyFactory.setInstanceForTesting(mockProxy);

        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);

        when(mProfile.getOriginalProfile()).thenReturn(mProfile);

        AtomicReference<NotificationPlatformBridge> bridgeRef = new AtomicReference<>();
        AtomicReference<Boolean> destroyedInAction = new AtomicReference<>(false);
        CallbackHelper hop1Entered = new CallbackHelper();
        doAnswer(
                        invocation -> {
                            // Runs during hop 1, after the hop-1 guard has passed and before hop 2
                            // (Promise.then) runs on the next UI Looper turn.
                            if (beforeSecondHopAction != null) {
                                NotificationPlatformBridge bridge = bridgeRef.get();
                                beforeSecondHopAction.onResult(bridge);
                                if (NotificationPlatformBridge.getInstanceForTests() == null) {
                                    destroyedInAction.set(true);
                                }
                            }
                            hop1Entered.notifyCalled();
                            return null;
                        })
                .when(mNatives)
                .storeCachedWebApkPackageForNotificationId(anyLong(), anyString(), anyString());
        NotificationPlatformBridgeJni.setInstanceForTesting(mNatives);

        Bitmap emptyBitmap = Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    NotificationPlatformBridge bridge = NotificationPlatformBridge.create(1L);
                    bridgeRef.set(bridge);
                    bridge.displayNotification(
                            notificationId,
                            NotificationType.DEVICE_CONNECTION,
                            /* origin= */ "",
                            /* scopeUrl= */ "",
                            /* profileId= */ "Default",
                            mProfile,
                            /* title= */ "Extension is using a HID device",
                            /* body= */ "Test Extension",
                            emptyBitmap,
                            emptyBitmap,
                            emptyBitmap,
                            /* vibrationPattern= */ new int[0],
                            /* timestamp= */ 0L,
                            /* renotify= */ false,
                            /* silent= */ true,
                            /* actions= */ new ActionInfo[0],
                            /* isSuspicious= */ false,
                            /* skipUAButtons= */ true);
                });

        try {
            hop1Entered.waitForOnly();
            // Promise.then() posts hop 2 directly to Android's main Looper via android.os.Handler,
            // whereas ThreadUtils.runOnUiThreadBlocking() dispatches via PostTask and can run ahead
            // of queued Handler messages (letting finally's destroy() race ahead of hop 2). Chain
            // two Handler.post() barriers on the main Looper: the first runs only after hop 1
            // returns (once hop 2 is enqueued), and the second runs strictly after hop 2 in FIFO
            // MessageQueue order.
            Handler mainHandler = new Handler(Looper.getMainLooper());
            CallbackHelper hop2Drained = new CallbackHelper();
            mainHandler.post(() -> mainHandler.post(hop2Drained::notifyCalled));
            hop2Drained.waitForOnly();
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        if (!destroyedInAction.get() && bridgeRef.get() != null) {
                            bridgeRef.get().destroy();
                        }
                    });
        }
        return mockProxy;
    }
}
