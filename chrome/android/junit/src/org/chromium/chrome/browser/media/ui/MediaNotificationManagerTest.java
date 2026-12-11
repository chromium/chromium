// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.media.ui;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import android.app.Notification;
import android.content.Context;
import android.support.v4.media.MediaMetadataCompat;
import android.support.v4.media.session.PlaybackStateCompat;
import android.util.SparseArray;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowNotificationManager;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.notifications.channels.ChromeChannelDefinitions;
import org.chromium.components.browser_ui.media.MediaFeatureList;
import org.chromium.components.browser_ui.media.MediaNotificationController;
import org.chromium.components.browser_ui.media.MediaNotificationInfo;
import org.chromium.components.browser_ui.media.MediaNotificationManager;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxy;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxyFactory;
import org.chromium.components.browser_ui.notifications.MockNotificationManagerProxy;
import org.chromium.components.browser_ui.notifications.NotificationProxyUtils;
import org.chromium.components.browser_ui.notifications.PendingIntentProvider;
import org.chromium.services.media_session.MediaMetadata;
import org.chromium.services.media_session.MediaPosition;

import java.lang.reflect.Field;
import java.util.Collections;
import java.util.Map;

/** JUnit tests for {@link MediaNotificationManager} to verify multiple notifications support. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(
        shadows = {MediaNotificationTestShadowResources.class})
public class MediaNotificationManagerTest extends MediaNotificationTestBase {

    @Before
    @Override
    public void setUp() {
        super.setUp();
        // Clean up the controller set by MediaNotificationTestBase to start clean.
        MediaNotificationManager.hideForAllTabs(getNotificationId());
        NotificationProxyUtils.setNotificationEnabledForTest(true);
    }

    @After
    @Override
    public void tearDown() {
        super.tearDown();
        // Clear again to avoid leaking state.
        MediaNotificationManager.hideForAllTabs(getNotificationId());
    }

    @SuppressWarnings("unchecked")
    private SparseArray<MediaNotificationController> getControllers() throws Exception {
        Field field = MediaNotificationManager.class.getDeclaredField("sControllers");
        field.setAccessible(true);
        return (SparseArray<MediaNotificationController>) field.get(null);
    }

    private Map<?, ?> getUniqueIdMap() throws Exception {
        Field field = MediaNotificationManager.class.getDeclaredField("sUniqueIdMap");
        field.setAccessible(true);
        return (Map<?, ?>) field.get(null);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testShowMultipleNotifications_Enabled() throws Exception {
        // Tab 1
        MediaNotificationInfo info1 = mMediaNotificationInfoBuilder.setInstanceId(1).build();
        ChromeMediaNotificationManager.show(info1);

        // Tab 2
        MediaNotificationInfo info2 = mMediaNotificationInfoBuilder.setInstanceId(2).build();
        ChromeMediaNotificationManager.show(info2);

        SparseArray<MediaNotificationController> controllers = getControllers();
        Map<?, ?> uniqueIdMap = getUniqueIdMap();

        // Verify two controllers are registered.
        assertEquals(2, controllers.size());
        assertEquals(2, uniqueIdMap.size());

        // Verify they are different controllers.
        assertNotEquals(controllers.valueAt(0), controllers.valueAt(1));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testShowMultipleNotifications_Disabled() throws Exception {
        // Tab 1
        MediaNotificationInfo info1 = mMediaNotificationInfoBuilder.setInstanceId(1).build();
        ChromeMediaNotificationManager.show(info1);

        // Tab 2
        MediaNotificationInfo info2 = mMediaNotificationInfoBuilder.setInstanceId(2).build();
        ChromeMediaNotificationManager.show(info2);

        SparseArray<MediaNotificationController> controllers = getControllers();
        Map<?, ?> uniqueIdMap = getUniqueIdMap();

        // Verify only one controller is registered (it was overwritten or reused).
        assertEquals(1, controllers.size());
        // Unique ID map should be empty because the feature is disabled.
        assertEquals(0, uniqueIdMap.size());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testHideMultipleNotifications() throws Exception {
        // Show Tab 1 and Tab 2
        MediaNotificationInfo info1 = mMediaNotificationInfoBuilder.setInstanceId(1).build();
        ChromeMediaNotificationManager.show(info1);

        MediaNotificationInfo info2 = mMediaNotificationInfoBuilder.setInstanceId(2).build();
        ChromeMediaNotificationManager.show(info2);

        SparseArray<MediaNotificationController> controllers = getControllers();
        assertEquals(2, controllers.size());

        // Hide Tab 1
        MediaNotificationManager.hide(1, getNotificationId());

        // Verify only one controller remains, and it is Tab 2's controller.
        assertEquals(1, controllers.size());

        // We can verify which one remains by checking the uniqueIdMap
        Map<?, ?> uniqueIdMap = getUniqueIdMap();
        assertEquals(1, uniqueIdMap.size());
        // The remaining key should have tabId = 2
        Object key = uniqueIdMap.keySet().iterator().next();
        android.util.Pair<?, ?> pair = (android.util.Pair<?, ?>) key;
        assertEquals(2, pair.first);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testClearMultipleNotifications() throws Exception {
        // Show Tab 1 and Tab 2
        MediaNotificationInfo info1 = mMediaNotificationInfoBuilder.setInstanceId(1).build();
        ChromeMediaNotificationManager.show(info1);

        MediaNotificationInfo info2 = mMediaNotificationInfoBuilder.setInstanceId(2).build();
        ChromeMediaNotificationManager.show(info2);

        SparseArray<MediaNotificationController> controllers = getControllers();
        assertEquals(2, controllers.size());

        // Clear all of this media type
        MediaNotificationManager.hideForAllTabs(getNotificationId());

        // Verify all are cleared
        assertEquals(0, controllers.size());
        assertEquals(0, getUniqueIdMap().size());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testFGSPromotionAndDemotion_SingleTab() throws Exception {
        startAndRegisterService();

        // 1. Show notification for Tab 1 (playing)
        MediaNotificationInfo info1 =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build();
        ChromeMediaNotificationManager.show(info1);

        int uniqueId1 = MediaNotificationManager.getUniqueId(1, getNotificationId());
        MediaNotificationController controller1 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId1);
        assertNotNull(controller1);

        // Manually initialize PendingIntent to bypass Robolectric timing issues
        controller1.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);

        // Trigger throttler task to run immediately
        advanceTimeByMillis(500);

        // Verify Tab 1 is promoted to FGS
        assertTrue(controller1.isForeground());
        verify(mMockForegroundServiceUtils, times(1))
                .startForeground(any(), eq(uniqueId1), any(), anyInt());

        // 2. Pause Tab 1 (paused, supports swipe away)
        MediaNotificationInfo info1Paused =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(true).build();
        ChromeMediaNotificationManager.show(info1Paused);

        // Trigger throttler task
        advanceTimeByMillis(500);

        // Verify Tab 1 is demoted from FGS
        assertFalse(controller1.isForeground());
        verify(mMockForegroundServiceUtils, times(1))
                .stopForeground(any(), eq(android.app.Service.STOP_FOREGROUND_DETACH));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testFGSPromotionAndDemotion_MultiTab() throws Exception {
        startAndRegisterService();

        // 1. Show notification for Tab 1 (playing)
        MediaNotificationInfo info1 =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build();
        ChromeMediaNotificationManager.show(info1);

        int uniqueId1 = MediaNotificationManager.getUniqueId(1, getNotificationId());
        MediaNotificationController controller1 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId1);
        assertNotNull(controller1);
        controller1.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);

        // Verify Tab 1 is FGS
        assertTrue(controller1.isForeground());

        // 2. Show notification for Tab 2 (playing)
        MediaNotificationInfo info2 =
                mMediaNotificationInfoBuilder.setInstanceId(2).setPaused(false).build();
        ChromeMediaNotificationManager.show(info2);

        int uniqueId2 = MediaNotificationManager.getUniqueId(2, getNotificationId());
        MediaNotificationController controller2 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId2);
        assertNotNull(controller2);
        controller2.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);

        // Verify Tab 2 is now the active FGS, and Tab 1 is demoted
        assertTrue(controller2.isForeground());
        assertFalse(controller1.isForeground());
        verify(mMockForegroundServiceUtils, times(1))
                .startForeground(any(), eq(uniqueId2), any(), anyInt());

        // 3. Pause Tab 2 (active tab paused)
        MediaNotificationInfo info2Paused =
                mMediaNotificationInfoBuilder.setInstanceId(2).setPaused(true).build();
        ChromeMediaNotificationManager.show(info2Paused);
        advanceTimeByMillis(500);

        // Verify Tab 2 is demoted. Tab 1 is still playing, so the manager should automatically
        // fall back and promote it to FGS to protect its background playback.
        assertFalse(controller2.isForeground());
        assertTrue(controller1.isForeground());

        // 4. Play Tab 1 again (making it active)
        ChromeMediaNotificationManager.show(info1);
        advanceTimeByMillis(500);

        // Verify Tab 1 is promoted to FGS again
        assertTrue(controller1.isForeground());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testBackgroundTabProtection() throws Exception {
        startAndRegisterService();

        // 1. Show notification for Tab 1 (playing) -> Active
        MediaNotificationInfo info1 =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build();
        ChromeMediaNotificationManager.show(info1);

        int uniqueId1 = MediaNotificationManager.getUniqueId(1, getNotificationId());
        MediaNotificationController controller1 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId1);
        assertNotNull(controller1);
        controller1.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);

        // Verify Tab 1 is FGS
        assertTrue(controller1.isForeground());

        // 2. Show notification for Tab 2 (paused) -> Background
        MediaNotificationInfo info2Paused =
                mMediaNotificationInfoBuilder.setInstanceId(2).setPaused(true).build();
        ChromeMediaNotificationManager.show(info2Paused);

        int uniqueId2 = MediaNotificationManager.getUniqueId(2, getNotificationId());
        MediaNotificationController controller2 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId2);
        assertNotNull(controller2);
        controller2.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);

        // Verify Tab 2 is still NOT FGS, and Tab 1 remains FGS
        assertFalse(controller2.isForeground());
        assertTrue(controller1.isForeground());

        // Verify startForeground was NOT called for Tab 2
        verify(mMockForegroundServiceUtils, never())
                .startForeground(any(), eq(uniqueId2), any(), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testFallbackPromotionNotificationContent() throws Exception {
        startAndRegisterService();
        mMediaNotificationInfoBuilder.setPrivate(false);

        // 1. Show notification for Tab 1 (playing) with title "Tab 1 Title"
        MediaNotificationInfo info1 =
                mMediaNotificationInfoBuilder
                        .setInstanceId(1)
                        .setPaused(false)
                        .setMetadata(
                                new org.chromium.services.media_session.MediaMetadata(
                                        "Tab 1 Title", "artist", "album"))
                        .build();
        ChromeMediaNotificationManager.show(info1);

        int uniqueId1 = MediaNotificationManager.getUniqueId(1, getNotificationId());
        MediaNotificationController controller1 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId1);
        assertNotNull(controller1);
        controller1.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);

        // 2. Show notification for Tab 2 (playing)
        MediaNotificationInfo info2 =
                mMediaNotificationInfoBuilder.setInstanceId(2).setPaused(false).build();
        ChromeMediaNotificationManager.show(info2);

        int uniqueId2 = MediaNotificationManager.getUniqueId(2, getNotificationId());
        MediaNotificationController controller2 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId2);
        assertNotNull(controller2);
        controller2.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);

        // Verify Tab 2 takes over FGS
        assertTrue(controller2.isForeground());
        assertFalse(controller1.isForeground());

        // 3. Pause Tab 2. Tab 1 should be promoted to FGS.
        MediaNotificationInfo info2Paused =
                mMediaNotificationInfoBuilder.setInstanceId(2).setPaused(true).build();
        ChromeMediaNotificationManager.show(info2Paused);
        advanceTimeByMillis(500);

        assertTrue(controller1.isForeground());

        // Capture notifications passed to startForeground for Tab 1
        org.mockito.ArgumentCaptor<android.app.Notification> notificationCaptor =
                org.mockito.ArgumentCaptor.forClass(android.app.Notification.class);
        // startForeground should have been called for uniqueId1 when starting (step 1)
        // and when promoted (step 3).
        verify(mMockForegroundServiceUtils, times(2))
                .startForeground(any(), eq(uniqueId1), notificationCaptor.capture(), anyInt());

        // The second captured notification is the fallback promotion one.
        android.app.Notification fallbackNotification = notificationCaptor.getAllValues().get(1);
        assertNotNull(fallbackNotification);

        // Verify the fallback notification has the correct metadata, not empty.
        CharSequence title =
                fallbackNotification.extras.getCharSequence(android.app.Notification.EXTRA_TITLE);
        assertEquals("Tab 1 Title", title.toString());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testVideoSwitchWithMultipleTabs() throws Exception {
        startAndRegisterService();
        mMediaNotificationInfoBuilder.setPrivate(false);

        // 1. Tab 1 starts playing (FGS)
        MediaNotificationInfo info1 =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build();
        ChromeMediaNotificationManager.show(info1);
        int uniqueId1 = MediaNotificationManager.getUniqueId(1, getNotificationId());
        MediaNotificationController controller1 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId1);
        assertNotNull(controller1);
        controller1.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);
        assertTrue(controller1.isForeground());

        // 2. Tab 2 starts playing (FGS transitions to Tab 2)
        MediaNotificationInfo info2 =
                mMediaNotificationInfoBuilder.setInstanceId(2).setPaused(false).build();
        ChromeMediaNotificationManager.show(info2);
        int uniqueId2 = MediaNotificationManager.getUniqueId(2, getNotificationId());
        MediaNotificationController controller2 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId2);
        assertNotNull(controller2);
        controller2.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);
        assertTrue(controller2.isForeground());
        assertFalse(controller1.isForeground());

        // 3. Tab 3 starts playing (FGS transitions to Tab 3)
        MediaNotificationInfo info3 =
                mMediaNotificationInfoBuilder.setInstanceId(3).setPaused(false).build();
        ChromeMediaNotificationManager.show(info3);
        int uniqueId3 = MediaNotificationManager.getUniqueId(3, getNotificationId());
        MediaNotificationController controller3 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId3);
        assertNotNull(controller3);
        controller3.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);
        assertTrue(controller3.isForeground());
        assertFalse(controller2.isForeground());
        assertFalse(controller1.isForeground());

        // Mock subsequent startForeground calls for Tab 1 to fail twice then succeed.
        // 1st call for Tab 1 (step 1) already succeeded.
        doThrow(new RuntimeException("FGS failed")) // 2nd call (step 4 fallback)
                .doThrow(new RuntimeException("FGS failed")) // 3rd call (step 6 fallback)
                .doNothing() // 4th call (step 7 hide fallback)
                .when(mMockForegroundServiceUtils)
                .startForeground(any(), eq(uniqueId1), any(), anyInt());

        // 4. Tab 3 pauses (FGS fallback to Tab 1 because uniqueId1 < uniqueId2)
        MediaNotificationInfo info3Paused =
                mMediaNotificationInfoBuilder.setInstanceId(3).setPaused(true).build();
        ChromeMediaNotificationManager.show(info3Paused);
        advanceTimeByMillis(500);
        assertFalse(controller3.isForeground());
        assertFalse(controller1.isForeground()); // FAILED to promote
        assertFalse(controller2.isForeground());

        // 5. Tab 3 resumes playing (FGS transitions back to Tab 3)
        ChromeMediaNotificationManager.show(info3);
        advanceTimeByMillis(500);
        assertTrue(controller3.isForeground());
        assertFalse(controller1.isForeground());
        assertFalse(controller2.isForeground());

        // 6. Tab 3 transitions to next video: first uncontrollable and paused
        ChromeMediaNotificationManager.show(info3Paused);
        advanceTimeByMillis(500);
        // FGS fallback to Tab 1 again
        assertFalse(controller3.isForeground());
        assertFalse(controller1.isForeground()); // FAILED to promote again
        assertFalse(controller2.isForeground());

        // 7. Tab 3 is hidden (delayed hide)
        MediaNotificationManager.hide(3, getNotificationId());
        advanceTimeByMillis(500);
        assertNull(MediaNotificationManager.getControllerByNotificationId(uniqueId3));
        // Tab 1 should now successfully promote to FGS on hide fallback
        assertTrue(controller1.isForeground());

        // 8. Tab 3 plays next video (gets new unique ID)
        MediaNotificationInfo info3New =
                mMediaNotificationInfoBuilder.setInstanceId(3).setPaused(false).build();
        ChromeMediaNotificationManager.show(info3New);
        int uniqueId3New = MediaNotificationManager.getUniqueId(3, getNotificationId());
        assertNotEquals(uniqueId3, uniqueId3New);
        MediaNotificationController controller3New =
                MediaNotificationManager.getControllerByNotificationId(uniqueId3New);
        assertNotNull(controller3New);
        controller3New.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);

        // FGS should transition to Tab 3 new
        assertTrue(controller3New.isForeground());
        assertFalse(controller1.isForeground());
        assertFalse(controller2.isForeground());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testMultipleNotificationsPublished() throws Exception {
        startAndRegisterService();

        // 1. Show Tab 1 (playing)
        MediaNotificationInfo info1 =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build();
        ChromeMediaNotificationManager.show(info1);
        int uniqueId1 = MediaNotificationManager.getUniqueId(1, getNotificationId());
        MediaNotificationController controller1 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId1);
        assertNotNull(controller1);
        controller1.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);

        // 2. Show Tab 2 (playing)
        MediaNotificationInfo info2 =
                mMediaNotificationInfoBuilder.setInstanceId(2).setPaused(false).build();
        ChromeMediaNotificationManager.show(info2);
        int uniqueId2 = MediaNotificationManager.getUniqueId(2, getNotificationId());
        MediaNotificationController controller2 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId2);
        assertNotNull(controller2);
        controller2.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);

        // Get ShadowNotificationManager
        android.app.NotificationManager nm =
                (android.app.NotificationManager)
                        RuntimeEnvironment.getApplication()
                                .getSystemService(Context.NOTIFICATION_SERVICE);
        ShadowNotificationManager shadowNM = Shadows.shadowOf(nm);

        assertNotNull(shadowNM.getNotification(uniqueId1));
        assertNotNull(shadowNM.getNotification(uniqueId2));

        assertNotNull(controller1.mMediaSession);
        assertTrue(controller1.mMediaSession.isActive());
        assertNotNull(controller2.mMediaSession);
        assertTrue(controller2.mMediaSession.isActive());
        assertNotEquals(
                controller1.mMediaSession.getSessionToken(),
                controller2.mMediaSession.getSessionToken());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testHideNotification_LeavesOtherTabsNotifications() throws Exception {
        startAndRegisterService();

        // 1. Show Tab 1 (playing)
        MediaNotificationInfo info1 =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build();
        ChromeMediaNotificationManager.show(info1);
        int uniqueId1 = MediaNotificationManager.getUniqueId(1, getNotificationId());
        MediaNotificationController controller1 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId1);
        assertNotNull(controller1);
        controller1.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);
        assertTrue(controller1.isForeground());

        // 2. Show Tab 2 (paused)
        MediaNotificationInfo info2 =
                mMediaNotificationInfoBuilder.setInstanceId(2).setPaused(true).build();
        ChromeMediaNotificationManager.show(info2);
        int uniqueId2 = MediaNotificationManager.getUniqueId(2, getNotificationId());
        MediaNotificationController controller2 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId2);
        assertNotNull(controller2);
        controller2.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);

        // Verify both controllers exist
        assertEquals(2, getControllers().size());

        // 3. Close Tab 2 (e.g. closing window with Tab 2)
        MediaNotificationManager.hide(2, getNotificationId());
        advanceTimeByMillis(500);

        // Verify Tab 2 is removed, but Tab 1 remains active and in foreground
        assertNull(MediaNotificationManager.getControllerByNotificationId(uniqueId2));
        assertNotNull(MediaNotificationManager.getControllerByNotificationId(uniqueId1));
        assertTrue(controller1.isForeground());
        assertEquals(1, getControllers().size());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testHidePlayingNotification_LeavesOtherPausedTabsNotifications() throws Exception {
        startAndRegisterService();

        // 1. Show Tab 1 (paused)
        MediaNotificationInfo info1 =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(true).build();
        ChromeMediaNotificationManager.show(info1);
        int uniqueId1 = MediaNotificationManager.getUniqueId(1, getNotificationId());
        MediaNotificationController controller1 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId1);
        assertNotNull(controller1);
        controller1.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);
        assertFalse(controller1.isForeground());

        // 2. Show Tab 2 (playing)
        MediaNotificationInfo info2 =
                mMediaNotificationInfoBuilder.setInstanceId(2).setPaused(false).build();
        ChromeMediaNotificationManager.show(info2);
        int uniqueId2 = MediaNotificationManager.getUniqueId(2, getNotificationId());
        MediaNotificationController controller2 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId2);
        assertNotNull(controller2);
        controller2.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);
        assertTrue(controller2.isForeground());

        // 3. Close Tab 2 (closing playing window)
        MediaNotificationManager.hide(2, getNotificationId());
        advanceTimeByMillis(500);

        // Verify Tab 2 is removed, but Tab 1 (paused) remains intact and didn't get promoted
        assertNull(MediaNotificationManager.getControllerByNotificationId(uniqueId2));
        assertNotNull(MediaNotificationManager.getControllerByNotificationId(uniqueId1));
        assertEquals(1, getControllers().size());
        assertFalse(controller1.isForeground());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testHideNonActiveTab_PreservesActiveFgsOwnershipAndControllerState()
            throws Exception {
        startAndRegisterService();

        // 1. Tab 1 plays (initial active FGS).
        MediaNotificationInfo info1 =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build();
        ChromeMediaNotificationManager.show(info1);
        int uniqueId1 = MediaNotificationManager.getUniqueId(1, getNotificationId());
        MediaNotificationController controller1 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId1);
        assertNotNull(controller1);
        controller1.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);

        assertTrue(controller1.isForeground());
        assertTrue(MediaNotificationManager.isNotificationActive(uniqueId1));

        // 2. Tab 2 plays and becomes the new active FGS owner (Tab 1 moves to background).
        MediaNotificationInfo info2 =
                mMediaNotificationInfoBuilder.setInstanceId(2).setPaused(false).build();
        ChromeMediaNotificationManager.show(info2);
        int uniqueId2 = MediaNotificationManager.getUniqueId(2, getNotificationId());
        MediaNotificationController controller2 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId2);
        assertNotNull(controller2);
        controller2.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);

        assertTrue(controller2.isForeground());
        assertTrue(MediaNotificationManager.isNotificationActive(uniqueId2));
        assertFalse(controller1.isForeground());

        // 3. Tab 3 is shown and paused (e.g. video transition).
        MediaNotificationInfo info3 =
                mMediaNotificationInfoBuilder.setInstanceId(3).setPaused(true).build();
        ChromeMediaNotificationManager.show(info3);
        int uniqueId3 = MediaNotificationManager.getUniqueId(3, getNotificationId());
        MediaNotificationController controller3 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId3);
        assertNotNull(controller3);
        controller3.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);

        // Tab 2 should still be the active FGS owner.
        assertTrue(controller2.isForeground());
        assertTrue(MediaNotificationManager.isNotificationActive(uniqueId2));
        assertEquals(3, getControllers().size());

        // 4. Tab 3 delayed hide timer expires -> hide(3)
        MediaNotificationManager.hide(3, getNotificationId());
        advanceTimeByMillis(500);

        // Verify Tab 3 is removed, but Tab 2 remains active FGS owner without churn.
        assertNull(MediaNotificationManager.getControllerByNotificationId(uniqueId3));
        assertNotNull(MediaNotificationManager.getControllerByNotificationId(uniqueId1));
        assertNotNull(MediaNotificationManager.getControllerByNotificationId(uniqueId2));
        assertTrue(controller2.isForeground());
        assertTrue(MediaNotificationManager.isNotificationActive(uniqueId2));
        assertFalse(controller1.isForeground());
        assertEquals(2, getControllers().size());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testHideActiveTab_PromotesFallbackPlayingTab() throws Exception {
        startAndRegisterService();

        // 1. Tab 1 plays in background.
        MediaNotificationInfo info1 =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build();
        ChromeMediaNotificationManager.show(info1);
        int uniqueId1 = MediaNotificationManager.getUniqueId(1, getNotificationId());
        MediaNotificationController controller1 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId1);
        assertNotNull(controller1);
        controller1.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);

        // 2. Tab 2 plays and becomes the active FGS owner.
        MediaNotificationInfo info2 =
                mMediaNotificationInfoBuilder.setInstanceId(2).setPaused(false).build();
        ChromeMediaNotificationManager.show(info2);
        int uniqueId2 = MediaNotificationManager.getUniqueId(2, getNotificationId());
        MediaNotificationController controller2 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId2);
        assertNotNull(controller2);
        controller2.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);

        // Verify Tab 2 is active FGS.
        assertTrue(controller2.isForeground());
        assertTrue(MediaNotificationManager.isNotificationActive(uniqueId2));

        // 3. Tab 2 is hidden.
        MediaNotificationManager.hide(2, getNotificationId());
        advanceTimeByMillis(500);

        // Verify Tab 2 is removed, and Tab 1 is promoted to active FGS.
        assertNull(MediaNotificationManager.getControllerByNotificationId(uniqueId2));
        assertNotNull(MediaNotificationManager.getControllerByNotificationId(uniqueId1));
        assertTrue(controller1.isForeground());
        assertTrue(MediaNotificationManager.isNotificationActive(uniqueId1));
        assertEquals(1, getControllers().size());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testHideWhenActiveTabIsNonSwipeablePaused_PreservesNonSwipeableFgsOwnership()
            throws Exception {
        startAndRegisterService();

        // 1. Tab 1 is non-swipeable (e.g. Cast) and active.
        MediaNotificationInfo info1 =
                mMediaNotificationInfoBuilder
                        .setInstanceId(1)
                        .setPaused(false)
                        .setActions(
                                MediaNotificationInfo.ACTION_STOP
                                        | MediaNotificationInfo.ACTION_PLAY_PAUSE)
                        .build();
        ChromeMediaNotificationManager.show(info1);
        int uniqueId1 = MediaNotificationManager.getUniqueId(1, getNotificationId());
        MediaNotificationController controller1 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId1);
        assertNotNull(controller1);
        controller1.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);

        assertTrue(controller1.isForeground());
        assertTrue(MediaNotificationManager.isNotificationActive(uniqueId1));

        // Pause Tab 1 (non-swipeable should remain in FGS when paused).
        MediaNotificationInfo info1Paused =
                mMediaNotificationInfoBuilder
                        .setInstanceId(1)
                        .setPaused(true)
                        .setActions(
                                MediaNotificationInfo.ACTION_STOP
                                        | MediaNotificationInfo.ACTION_PLAY_PAUSE)
                        .build();
        ChromeMediaNotificationManager.show(info1Paused);
        advanceTimeByMillis(500);

        assertTrue(controller1.isForeground());
        assertTrue(MediaNotificationManager.isNotificationActive(uniqueId1));

        // 2. Tab 2 is non-swipeable and paused.
        MediaNotificationInfo info2 =
                mMediaNotificationInfoBuilder
                        .setInstanceId(2)
                        .setPaused(true)
                        .setActions(
                                MediaNotificationInfo.ACTION_STOP
                                        | MediaNotificationInfo.ACTION_PLAY_PAUSE)
                        .build();
        ChromeMediaNotificationManager.show(info2);
        int uniqueId2 = MediaNotificationManager.getUniqueId(2, getNotificationId());
        MediaNotificationController controller2 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId2);
        assertNotNull(controller2);
        controller2.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);

        // 3. Tab 2 is hidden.
        MediaNotificationManager.hide(2, getNotificationId());
        advanceTimeByMillis(500);

        // Verify Tab 1 (paused non-swipeable) retains FGS ownership.
        assertNull(MediaNotificationManager.getControllerByNotificationId(uniqueId2));
        assertNotNull(MediaNotificationManager.getControllerByNotificationId(uniqueId1));
        assertTrue(controller1.isForeground());
        assertTrue(MediaNotificationManager.isNotificationActive(uniqueId1));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testFirstShowClearsStaleMediaNotifications() {
        startAndRegisterService();

        android.app.NotificationManager nm =
                (android.app.NotificationManager)
                        RuntimeEnvironment.getApplication()
                                .getSystemService(Context.NOTIFICATION_SERVICE);
        ShadowNotificationManager shadowNM = Shadows.shadowOf(nm);

        // Simulate a leaked media notification from a previous killed browser process, an
        // already-posted notification owned by a live controller, and an unrelated browser
        // notification.
        MediaNotificationManager.setMultipleMediaNotificationsEnabled(true);
        MediaNotificationInfo liveInfo =
                mMediaNotificationInfoBuilder.setInstanceId(2).setPaused(false).build();
        MediaNotificationManager.show(liveInfo, ChromeMediaNotificationControllerDelegate::new);
        int liveMediaNotificationId = MediaNotificationManager.getUniqueId(2, getNotificationId());
        int staleMediaNotificationId = 9991;
        int browserNotificationId = 9992;
        nm.notify(
                staleMediaNotificationId,
                new Notification.Builder(
                                RuntimeEnvironment.getApplication(),
                                ChromeChannelDefinitions.ChannelId.MEDIA_PLAYBACK)
                        .build());
        nm.notify(
                liveMediaNotificationId,
                new Notification.Builder(
                                RuntimeEnvironment.getApplication(),
                                ChromeChannelDefinitions.ChannelId.MEDIA_PLAYBACK)
                        .build());
        nm.notify(
                browserNotificationId,
                new Notification.Builder(
                                RuntimeEnvironment.getApplication(),
                                ChromeChannelDefinitions.ChannelId.BROWSER)
                        .build());
        assertNotNull(shadowNM.getNotification(staleMediaNotificationId));
        assertNotNull(shadowNM.getNotification(liveMediaNotificationId));
        assertNotNull(shadowNM.getNotification(browserNotificationId));

        // Show the first media notification in the new process.
        MediaNotificationInfo info1 =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build();
        ChromeMediaNotificationManager.show(info1);
        int uniqueId1 = MediaNotificationManager.getUniqueId(1, getNotificationId());
        MediaNotificationController controller1 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId1);
        assertNotNull(controller1);
        controller1.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);
        RobolectricUtil.runAllBackgroundAndUi();

        // The stale media notification should be canceled, while the live controller's
        // notification, the unrelated browser notification, and the new media notification remain
        // posted.
        assertNull(shadowNM.getNotification(staleMediaNotificationId));
        assertNotNull(shadowNM.getNotification(liveMediaNotificationId));
        assertNotNull(shadowNM.getNotification(browserNotificationId));
        assertNotNull(shadowNM.getNotification(uniqueId1));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testHideBeforePendingIntentInitCancelsThrottledStart_MultipleNotifications() {
        MediaNotificationInfo info1 =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build();
        ChromeMediaNotificationManager.show(info1);

        int uniqueId1 = MediaNotificationManager.getUniqueId(1, getNotificationId());
        MediaNotificationController controller1 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId1);
        assertNotNull(controller1);
        assertNull(controller1.mMediaNotificationInfo);
        assertNotNull(controller1.mThrottler.mThrottleTask);
        assertNotNull(controller1.mPendingIntentInitializer);
        assertNotNull(controller1.mPendingIntentInitializer.mSwipeInitTask);
        assertNotNull(controller1.mPendingIntentInitializer.mIdleHandler);

        MediaNotificationManager.hide(1, getNotificationId());

        assertNull(MediaNotificationManager.getControllerByNotificationId(uniqueId1));
        assertNull(controller1.mThrottler.mThrottleTask);
        assertNull(controller1.mThrottler.mLastPendingInfo);
        assertNull(controller1.mPendingIntentInitializer.mSwipeInitTask);
        assertNull(controller1.mPendingIntentInitializer.mIdleHandler);

        flushMainLooperIdleHandlers();
        advanceTimeByMillis(
                MediaNotificationController.PendingIntentInitializer.MAX_INIT_WAIT_TIME_MILLIS
                        + MediaNotificationController.Throttler.THROTTLE_MILLIS);

        assertNull(controller1.mMediaNotificationInfo);
        assertNull(controller1.mPendingIntentActionSwipe);
        verify(mMockForegroundServiceUtils, never()).startForegroundService(any());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testHideBeforePendingIntentInitCancelsThrottledStart_SingleNotification() {
        MediaNotificationInfo info1 =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build();
        ChromeMediaNotificationManager.show(info1);

        MediaNotificationController controller =
                MediaNotificationManager.getControllerByNotificationId(getNotificationId());
        assertNotNull(controller);
        assertNull(controller.mMediaNotificationInfo);
        assertNotNull(controller.mThrottler.mThrottleTask);
        assertNotNull(controller.mPendingIntentInitializer);
        assertNotNull(controller.mPendingIntentInitializer.mSwipeInitTask);
        assertNotNull(controller.mPendingIntentInitializer.mIdleHandler);

        MediaNotificationManager.hide(1, getNotificationId());

        assertNull(MediaNotificationManager.getControllerByNotificationId(getNotificationId()));
        assertNull(controller.mThrottler.mThrottleTask);
        assertNull(controller.mThrottler.mLastPendingInfo);
        assertNull(controller.mPendingIntentInitializer.mSwipeInitTask);
        assertNull(controller.mPendingIntentInitializer.mIdleHandler);

        flushMainLooperIdleHandlers();
        advanceTimeByMillis(
                MediaNotificationController.PendingIntentInitializer.MAX_INIT_WAIT_TIME_MILLIS
                        + MediaNotificationController.Throttler.THROTTLE_MILLIS);

        assertNull(controller.mMediaNotificationInfo);
        assertNull(controller.mPendingIntentActionSwipe);
        verify(mMockForegroundServiceUtils, never()).startForegroundService(any());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testHideOtherTabDoesNotCancelPendingNotification_SingleNotification() {
        MediaNotificationInfo info1 =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build();
        ChromeMediaNotificationManager.show(info1);

        MediaNotificationController controller =
                MediaNotificationManager.getControllerByNotificationId(getNotificationId());
        assertNotNull(controller);
        assertNull(controller.mMediaNotificationInfo);
        assertNotNull(controller.mThrottler.mLastPendingInfo);

        // Hiding an unrelated tab should not evict or cancel Tab 1's pending notification.
        MediaNotificationManager.hide(2, getNotificationId());

        assertNotNull(MediaNotificationManager.getControllerByNotificationId(getNotificationId()));
        assertNotNull(controller.mThrottler.mThrottleTask);
        assertNotNull(controller.mThrottler.mLastPendingInfo);

        advanceTimeByMillis(
                MediaNotificationController.PendingIntentInitializer.MAX_INIT_WAIT_TIME_MILLIS
                        + MediaNotificationController.Throttler.THROTTLE_MILLIS);

        assertNotNull(controller.mMediaNotificationInfo);
        assertEquals(1, controller.mMediaNotificationInfo.instanceId);
        verify(mMockForegroundServiceUtils, times(1)).startForegroundService(any());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testHideQueuedReplacementTabLeavesActiveNotification_SingleNotification() {
        MediaNotificationInfo info1 =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build();
        ChromeMediaNotificationManager.show(info1);

        MediaNotificationController controller =
                MediaNotificationManager.getControllerByNotificationId(getNotificationId());
        assertNotNull(controller);
        controller.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(MediaNotificationController.Throttler.THROTTLE_MILLIS);
        assertNotNull(controller.mMediaNotificationInfo);
        assertEquals(1, controller.mMediaNotificationInfo.instanceId);

        // Transition Tab 1 to paused so its pause timestamp is recorded and the throttler re-enters
        // the throttle window.
        MediaNotificationInfo info1Paused =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(true).build();
        ChromeMediaNotificationManager.show(info1Paused);
        advanceTimeByMillis(MediaNotificationController.Throttler.THROTTLE_MILLIS);
        assertTrue(controller.mMediaNotificationInfo.isPaused);
        assertTrue(controller.mTimeOfLastPauseMs >= 0);
        assertNotNull(controller.mThrottler.mThrottleTask);
        clearInvocations(mMockForegroundServiceUtils);

        // Queue Tab 2 playing while the throttler is still in the throttle window.
        MediaNotificationInfo info2 =
                mMediaNotificationInfoBuilder.setInstanceId(2).setPaused(false).build();
        ChromeMediaNotificationManager.show(info2);
        assertNotNull(controller.mThrottler.mLastPendingInfo);
        assertEquals(2, controller.mThrottler.mLastPendingInfo.instanceId);
        assertEquals(-1, controller.mTimeOfLastPauseMs);

        // Closing Tab 2 drops its queued replacement without clearing Tab 1's notification and
        // re-syncs the pause timestamp for Tab 1.
        MediaNotificationManager.hide(2, getNotificationId());
        assertNotNull(MediaNotificationManager.getControllerByNotificationId(getNotificationId()));
        assertEquals(1, controller.mMediaNotificationInfo.instanceId);
        assertNull(controller.mThrottler.mLastPendingInfo);
        assertTrue(controller.mTimeOfLastPauseMs >= 0);

        advanceTimeByMillis(MediaNotificationController.Throttler.THROTTLE_MILLIS);
        assertNotNull(controller.mMediaNotificationInfo);
        assertEquals(1, controller.mMediaNotificationInfo.instanceId);
        assertTrue(controller.mMediaNotificationInfo.isPaused);
        verify(mMockForegroundServiceUtils, never()).startForegroundService(any());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testHideOtherTabPreservesActiveAndQueuedUpdates_SingleNotification() {
        MediaNotificationInfo info1 =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build();
        ChromeMediaNotificationManager.show(info1);

        MediaNotificationController controller =
                MediaNotificationManager.getControllerByNotificationId(getNotificationId());
        assertNotNull(controller);
        controller.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(MediaNotificationController.Throttler.THROTTLE_MILLIS);
        assertNotNull(controller.mMediaNotificationInfo);
        assertEquals(1, controller.mMediaNotificationInfo.instanceId);
        assertNull(controller.mThrottler.mLastPendingInfo);

        // Hiding an unrelated tab when no update is queued should not throw or clear Tab 1.
        MediaNotificationManager.hide(2, getNotificationId());
        assertNotNull(MediaNotificationManager.getControllerByNotificationId(getNotificationId()));
        assertEquals(1, controller.mMediaNotificationInfo.instanceId);

        // Queue a throttled update for Tab 1 and verify hiding Tab 2 preserves it.
        MediaNotificationInfo info1Paused =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(true).build();
        ChromeMediaNotificationManager.show(info1Paused);
        assertEquals(info1Paused, controller.mThrottler.mLastPendingInfo);

        MediaNotificationManager.hide(2, getNotificationId());
        assertEquals(info1Paused, controller.mThrottler.mLastPendingInfo);

        advanceTimeByMillis(MediaNotificationController.Throttler.THROTTLE_MILLIS);
        assertTrue(controller.mMediaNotificationInfo.isPaused);
        assertEquals(1, controller.mMediaNotificationInfo.instanceId);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testHideAfterIgnoredEmptyActionsShowClearsPendingIntentInit() {
        MediaNotificationInfo info1 =
                mMediaNotificationInfoBuilder
                        .setInstanceId(1)
                        .setPaused(false)
                        .setMediaSessionActions(Collections.emptySet())
                        .build();
        ChromeMediaNotificationManager.show(info1);

        int uniqueId1 = MediaNotificationManager.getUniqueId(1, getNotificationId());
        MediaNotificationController controller1 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId1);
        assertNotNull(controller1);
        assertNull(controller1.mMediaNotificationInfo);
        assertNull(controller1.mThrottler.mLastPendingInfo);
        assertNotNull(controller1.mPendingIntentInitializer);
        assertNotNull(controller1.mPendingIntentInitializer.mSwipeInitTask);
        assertNotNull(controller1.mPendingIntentInitializer.mIdleHandler);

        MediaNotificationManager.hide(1, getNotificationId());

        assertNull(MediaNotificationManager.getControllerByNotificationId(uniqueId1));
        assertNull(controller1.mPendingIntentInitializer.mSwipeInitTask);
        assertNull(controller1.mPendingIntentInitializer.mIdleHandler);

        flushMainLooperIdleHandlers();
        advanceTimeByMillis(
                MediaNotificationController.PendingIntentInitializer.MAX_INIT_WAIT_TIME_MILLIS
                        + MediaNotificationController.Throttler.THROTTLE_MILLIS);
        assertNull(controller1.mPendingIntentActionSwipe);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testHideShownTabHandsOffToQueuedPlayingTab_SingleNotification() {
        MediaNotificationInfo info1 =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build();
        ChromeMediaNotificationManager.show(info1);

        MediaNotificationController controller =
                MediaNotificationManager.getControllerByNotificationId(getNotificationId());
        assertNotNull(controller);
        controller.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(MediaNotificationController.Throttler.THROTTLE_MILLIS);
        assertNotNull(controller.mMediaNotificationInfo);
        assertEquals(1, controller.mMediaNotificationInfo.instanceId);
        assertNotNull(controller.mThrottler.mThrottleTask);

        // Queue Tab 2 playing during the throttle window.
        MediaNotificationInfo info2 =
                mMediaNotificationInfoBuilder.setInstanceId(2).setPaused(false).build();
        ChromeMediaNotificationManager.show(info2);
        assertEquals(1, controller.mMediaNotificationInfo.instanceId);
        assertNotNull(controller.mThrottler.mLastPendingInfo);
        assertEquals(2, controller.mThrottler.mLastPendingInfo.instanceId);

        // Closing Tab 1 immediately hands off the notification to Tab 2 without evicting the
        // controller.
        MediaNotificationManager.hide(1, getNotificationId());
        assertNotNull(MediaNotificationManager.getControllerByNotificationId(getNotificationId()));
        assertNotNull(controller.mMediaNotificationInfo);
        assertEquals(2, controller.mMediaNotificationInfo.instanceId);
        assertFalse(controller.mMediaNotificationInfo.isPaused);
        assertNull(controller.mThrottler.mLastPendingInfo);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    public void testHideShownTabClearsWhenQueuedOtherTabIsPaused_SingleNotification() {
        MediaNotificationInfo info1 =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build();
        ChromeMediaNotificationManager.show(info1);

        MediaNotificationController controller =
                MediaNotificationManager.getControllerByNotificationId(getNotificationId());
        assertNotNull(controller);
        controller.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(MediaNotificationController.Throttler.THROTTLE_MILLIS);
        assertNotNull(controller.mMediaNotificationInfo);
        assertEquals(1, controller.mMediaNotificationInfo.instanceId);
        assertNotNull(controller.mThrottler.mThrottleTask);

        // Tab 2 starts playing and pauses within the same throttle window.
        MediaNotificationInfo info2Playing =
                mMediaNotificationInfoBuilder.setInstanceId(2).setPaused(false).build();
        ChromeMediaNotificationManager.show(info2Playing);
        MediaNotificationInfo info2Paused =
                mMediaNotificationInfoBuilder.setInstanceId(2).setPaused(true).build();
        ChromeMediaNotificationManager.show(info2Paused);
        assertNotNull(controller.mThrottler.mLastPendingInfo);
        assertEquals(2, controller.mThrottler.mLastPendingInfo.instanceId);
        assertTrue(controller.mThrottler.mLastPendingInfo.isPaused);

        // Closing Tab 1 clears the controller rather than trying to hand off to a paused tab.
        MediaNotificationManager.hide(1, getNotificationId());
        assertNull(MediaNotificationManager.getControllerByNotificationId(getNotificationId()));
        assertNull(controller.mMediaNotificationInfo);
        assertNull(controller.mThrottler.mLastPendingInfo);
        assertNull(controller.mThrottler.mThrottleTask);
    }

    @Test
    @EnableFeatures(MediaFeatureList.OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID)
    public void testPauseActiveTab_Optimized_DemotesAndNotifiesOnce() {
        startAndRegisterService();
        BaseNotificationManagerProxy proxy = spy(new MockNotificationManagerProxy());
        BaseNotificationManagerProxyFactory.setInstanceForTesting(proxy);

        MediaNotificationInfo playingInfo =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build();
        ChromeMediaNotificationManager.show(playingInfo);
        MediaNotificationController controller =
                MediaNotificationManager.getControllerByNotificationId(getNotificationId());
        assertNotNull(controller);
        controller.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);
        advanceTimeByMillis(500);
        assertTrue(controller.isForeground());
        assertNull(controller.mThrottler.mThrottleTask);

        clearInvocations(proxy, mMockForegroundServiceUtils);

        MediaNotificationInfo pausedInfo =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(true).build();
        ChromeMediaNotificationManager.show(pausedInfo);
        advanceTimeByMillis(500);

        assertFalse(controller.isForeground());
        verify(mMockForegroundServiceUtils, times(1))
                .stopForeground(any(), eq(android.app.Service.STOP_FOREGROUND_DETACH));
        verify(proxy, times(1)).notify(any(), any());
    }

    @Test
    @DisableFeatures(MediaFeatureList.OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID)
    public void testPauseActiveTab_Disabled_NotifiesTwice() {
        startAndRegisterService();
        BaseNotificationManagerProxy proxy = spy(new MockNotificationManagerProxy());
        BaseNotificationManagerProxyFactory.setInstanceForTesting(proxy);

        MediaNotificationInfo playingInfo =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build();
        ChromeMediaNotificationManager.show(playingInfo);
        MediaNotificationController controller =
                MediaNotificationManager.getControllerByNotificationId(getNotificationId());
        assertNotNull(controller);
        controller.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);
        advanceTimeByMillis(500);
        assertTrue(controller.isForeground());
        assertNull(controller.mThrottler.mThrottleTask);

        clearInvocations(proxy, mMockForegroundServiceUtils);

        MediaNotificationInfo pausedInfo =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(true).build();
        ChromeMediaNotificationManager.show(pausedInfo);
        advanceTimeByMillis(500);

        assertFalse(controller.isForeground());
        verify(mMockForegroundServiceUtils, times(1))
                .stopForeground(any(), eq(android.app.Service.STOP_FOREGROUND_DETACH));
        verify(proxy, times(2)).notify(any(), any());
    }

    @Test
    @EnableFeatures(MediaFeatureList.OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID)
    public void testIgnoredPausedUpdate_Optimized_DoesNotDemoteActiveFgs() {
        startAndRegisterService();
        BaseNotificationManagerProxy proxy = spy(new MockNotificationManagerProxy());
        BaseNotificationManagerProxyFactory.setInstanceForTesting(proxy);

        MediaNotificationInfo playingInfo =
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build();
        ChromeMediaNotificationManager.show(playingInfo);
        MediaNotificationController controller =
                MediaNotificationManager.getControllerByNotificationId(getNotificationId());
        assertNotNull(controller);
        controller.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);
        assertTrue(controller.isForeground());

        clearInvocations(proxy, mMockForegroundServiceUtils);

        // In single-notification mode, a paused update from another tab is ignored by
        // shouldIgnoreMediaNotificationInfo() and must not demote the active playing tab.
        MediaNotificationInfo otherTabPaused =
                mMediaNotificationInfoBuilder.setInstanceId(2).setPaused(true).build();
        ChromeMediaNotificationManager.show(otherTabPaused);

        assertTrue(controller.isForeground());
        verify(mMockForegroundServiceUtils, never()).stopForeground(any(), anyInt());
        verify(proxy, never()).notify(any(), any());
    }

    @Test
    @EnableFeatures(MediaFeatureList.OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID)
    public void testPositionOnlyUpdate_FgsMode_Optimized_SkipsStartForegroundAndNotify() {
        startAndRegisterService();
        BaseNotificationManagerProxy proxy = spy(new MockNotificationManagerProxy());
        BaseNotificationManagerProxyFactory.setInstanceForTesting(proxy);

        MediaPosition initialPosition = new MediaPosition(1000L, 100L, 1.0f, 1000L);
        MediaNotificationInfo playingInfo =
                mMediaNotificationInfoBuilder
                        .setInstanceId(1)
                        .setPaused(false)
                        .setPrivate(false)
                        .setMediaPosition(initialPosition)
                        .build();
        ChromeMediaNotificationManager.show(playingInfo);
        MediaNotificationController controller =
                MediaNotificationManager.getControllerByNotificationId(getNotificationId());
        assertNotNull(controller);
        controller.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);
        advanceTimeByMillis(500);
        assertTrue(controller.isForeground());
        assertNotNull(controller.mMediaSession);
        controller.mMediaSession = spy(controller.mMediaSession);

        clearInvocations(proxy, mMockForegroundServiceUtils, controller.mMediaSession);

        MediaPosition updatedPosition = new MediaPosition(1000L, 500L, 1.0f, 1400L);
        ChromeMediaNotificationManager.show(
                mMediaNotificationInfoBuilder
                        .setInstanceId(1)
                        .setPaused(false)
                        .setPrivate(false)
                        .setMediaPosition(updatedPosition)
                        .build());

        ArgumentCaptor<PlaybackStateCompat> stateCaptor =
                ArgumentCaptor.forClass(PlaybackStateCompat.class);
        verify(controller.mMediaSession).setPlaybackState(stateCaptor.capture());
        assertEquals(500L, stateCaptor.getValue().getPosition());
        verify(controller.mMediaSession, never()).setMetadata(any(MediaMetadataCompat.class));
        verify(mMockForegroundServiceUtils, never())
                .startForeground(any(), anyInt(), any(), anyInt());
        verify(proxy, never()).notify(any(), any());
    }

    @Test
    @EnableFeatures(MediaFeatureList.OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID)
    public void testPositionAndMetadataChange_FgsMode_Optimized_RebuildsNotification() {
        startAndRegisterService();
        BaseNotificationManagerProxy proxy = spy(new MockNotificationManagerProxy());
        BaseNotificationManagerProxyFactory.setInstanceForTesting(proxy);

        MediaPosition initialPosition = new MediaPosition(1000L, 100L, 1.0f, 1000L);
        ChromeMediaNotificationManager.show(
                mMediaNotificationInfoBuilder
                        .setInstanceId(1)
                        .setPaused(false)
                        .setMediaPosition(initialPosition)
                        .build());
        MediaNotificationController controller =
                MediaNotificationManager.getControllerByNotificationId(getNotificationId());
        assertNotNull(controller);
        controller.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);
        advanceTimeByMillis(500);
        assertTrue(controller.isForeground());

        clearInvocations(proxy, mMockForegroundServiceUtils);

        MediaPosition updatedPosition = new MediaPosition(1000L, 500L, 1.0f, 1400L);
        ChromeMediaNotificationManager.show(
                mMediaNotificationInfoBuilder
                        .setInstanceId(1)
                        .setPaused(false)
                        .setMetadata(new MediaMetadata("new title", "artist", "album"))
                        .setMediaPosition(updatedPosition)
                        .build());

        verify(mMockForegroundServiceUtils, times(1))
                .startForeground(any(), eq(getNotificationId()), any(), anyInt());
    }

    @Test
    @EnableFeatures(MediaFeatureList.OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID)
    public void testThrottledPauseActiveTab_Optimized_StillDemotesImmediately() {
        startAndRegisterService();
        BaseNotificationManagerProxy proxy = spy(new MockNotificationManagerProxy());
        BaseNotificationManagerProxyFactory.setInstanceForTesting(proxy);

        ChromeMediaNotificationManager.show(
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build());
        MediaNotificationController controller =
                MediaNotificationManager.getControllerByNotificationId(getNotificationId());
        assertNotNull(controller);
        controller.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);
        assertTrue(controller.isForeground());
        assertNotNull(controller.mThrottler.mThrottleTask);

        clearInvocations(proxy, mMockForegroundServiceUtils);

        ChromeMediaNotificationManager.show(
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(true).build());

        assertFalse(controller.isForeground());
        verify(mMockForegroundServiceUtils, times(1))
                .stopForeground(any(), eq(android.app.Service.STOP_FOREGROUND_DETACH));
        verify(proxy, times(1)).notify(any(), any());

        advanceTimeByMillis(500);
        verify(proxy, times(2)).notify(any(), any());
    }

    @Test
    @EnableFeatures(MediaFeatureList.OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID)
    public void testPauseNonSwipeableActiveTab_Optimized_RePromotesToForeground() {
        startAndRegisterService();
        BaseNotificationManagerProxy proxy = spy(new MockNotificationManagerProxy());
        BaseNotificationManagerProxyFactory.setInstanceForTesting(proxy);

        MediaNotificationInfo playingInfo =
                mMediaNotificationInfoBuilder
                        .setInstanceId(1)
                        .setPaused(false)
                        .setActions(MediaNotificationInfo.ACTION_PLAY_PAUSE)
                        .build();
        ChromeMediaNotificationManager.show(playingInfo);
        MediaNotificationController controller =
                MediaNotificationManager.getControllerByNotificationId(getNotificationId());
        assertNotNull(controller);
        controller.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);
        advanceTimeByMillis(500);
        assertTrue(controller.isForeground());
        assertNull(controller.mThrottler.mThrottleTask);

        clearInvocations(proxy, mMockForegroundServiceUtils);

        MediaNotificationInfo pausedInfo =
                mMediaNotificationInfoBuilder
                        .setInstanceId(1)
                        .setPaused(true)
                        .setActions(MediaNotificationInfo.ACTION_PLAY_PAUSE)
                        .build();
        ChromeMediaNotificationManager.show(pausedInfo);
        advanceTimeByMillis(500);

        assertTrue(controller.isForeground());
        assertTrue(MediaNotificationManager.isNotificationActive(getNotificationId()));
        verify(mMockForegroundServiceUtils, times(1))
                .stopForeground(any(), eq(android.app.Service.STOP_FOREGROUND_DETACH));
        verify(mMockForegroundServiceUtils, times(2))
                .startForeground(any(), eq(getNotificationId()), any(), anyInt());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS,
        MediaFeatureList.OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID
    })
    public void testPauseActiveTab_MultiNotificationFallback_Optimized_DemotesWithoutExtraNotify() {
        startAndRegisterService();
        BaseNotificationManagerProxy proxy = spy(new MockNotificationManagerProxy());
        BaseNotificationManagerProxyFactory.setInstanceForTesting(proxy);

        // Start Tab 1 playing as active FGS, then Tab 2 playing sharing the service.
        ChromeMediaNotificationManager.show(
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build());
        int uniqueId1 = MediaNotificationManager.getUniqueId(1, getNotificationId());
        MediaNotificationController controller1 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId1);
        assertNotNull(controller1);
        controller1.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);

        ChromeMediaNotificationManager.show(
                mMediaNotificationInfoBuilder.setInstanceId(2).setPaused(false).build());
        int uniqueId2 = MediaNotificationManager.getUniqueId(2, getNotificationId());
        MediaNotificationController controller2 =
                MediaNotificationManager.getControllerByNotificationId(uniqueId2);
        assertNotNull(controller2);
        controller2.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);
        advanceTimeByMillis(500);

        assertTrue(controller2.isForeground());
        assertFalse(controller1.isForeground());
        assertNull(controller2.mThrottler.mThrottleTask);

        clearInvocations(proxy, mMockForegroundServiceUtils);

        // Pausing Tab 2 while unthrottled demotes without an extra notify(), promotes Tab 1 as
        // fallback FGS, and posts Tab 2's paused notification once.
        ChromeMediaNotificationManager.show(
                mMediaNotificationInfoBuilder.setInstanceId(2).setPaused(true).build());
        advanceTimeByMillis(500);

        assertFalse(controller2.isForeground());
        assertTrue(controller1.isForeground());
        assertTrue(MediaNotificationManager.isNotificationActive(uniqueId1));
        verify(mMockForegroundServiceUtils, times(1))
                .stopForeground(any(), eq(android.app.Service.STOP_FOREGROUND_DETACH));
        verify(mMockForegroundServiceUtils, times(1))
                .startForeground(any(), eq(uniqueId1), any(), anyInt());
        verify(proxy, times(1)).notify(any(), any());
    }

    @Test
    @EnableFeatures(MediaFeatureList.OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID)
    public void testPositionUpdateOnAlreadyPausedFgsController_Optimized_DoesNotSkipDemoteNotify() {
        startAndRegisterService();
        BaseNotificationManagerProxy proxy = spy(new MockNotificationManagerProxy());
        BaseNotificationManagerProxyFactory.setInstanceForTesting(proxy);

        MediaPosition initialPosition = new MediaPosition(1000L, 100L, 1.0f, 1000L);
        ChromeMediaNotificationManager.show(
                mMediaNotificationInfoBuilder
                        .setInstanceId(1)
                        .setPaused(false)
                        .setPrivate(false)
                        .setMediaPosition(initialPosition)
                        .build());
        MediaNotificationController controller =
                MediaNotificationManager.getControllerByNotificationId(getNotificationId());
        assertNotNull(controller);
        controller.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);
        advanceTimeByMillis(500);
        assertTrue(controller.isForeground());

        // Simulate a paused controller that still holds the active FGS slot.
        MediaNotificationInfo pausedInitial =
                mMediaNotificationInfoBuilder
                        .setInstanceId(1)
                        .setPaused(true)
                        .setPrivate(false)
                        .setMediaPosition(initialPosition)
                        .build();
        controller.showNotification(pausedInitial);
        assertTrue(controller.isPaused());
        assertTrue(controller.isForeground());
        assertTrue(MediaNotificationManager.isNotificationActive(getNotificationId()));
        assertNull(controller.mThrottler.mThrottleTask);

        clearInvocations(proxy, mMockForegroundServiceUtils);

        // Because wasPaused is already true, skipDemoteNotify must be false so demote() still
        // posts notify() even though queueNotification() hits the position-only fast path.
        MediaPosition updatedPosition = new MediaPosition(1000L, 500L, 1.0f, 1400L);
        ChromeMediaNotificationManager.show(
                mMediaNotificationInfoBuilder
                        .setInstanceId(1)
                        .setPaused(true)
                        .setPrivate(false)
                        .setMediaPosition(updatedPosition)
                        .build());

        assertFalse(controller.isForeground());
        verify(mMockForegroundServiceUtils, times(1))
                .stopForeground(any(), eq(android.app.Service.STOP_FOREGROUND_DETACH));
        verify(proxy, times(1)).notify(any(), any());
    }

    @Test
    @EnableFeatures(MediaFeatureList.OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID)
    public void testPositionUpdateAfterStartForegroundFailure_Optimized_RetriesPromote() {
        startAndRegisterService();
        BaseNotificationManagerProxy proxy = spy(new MockNotificationManagerProxy());
        BaseNotificationManagerProxyFactory.setInstanceForTesting(proxy);

        doThrow(new RuntimeException("FGS blocked"))
                .when(mMockForegroundServiceUtils)
                .startForeground(any(), anyInt(), any(), anyInt());

        MediaPosition initialPosition = new MediaPosition(1000L, 100L, 1.0f, 1000L);
        ChromeMediaNotificationManager.show(
                mMediaNotificationInfoBuilder
                        .setInstanceId(1)
                        .setPaused(false)
                        .setPrivate(false)
                        .setMediaPosition(initialPosition)
                        .build());
        MediaNotificationController controller =
                MediaNotificationManager.getControllerByNotificationId(getNotificationId());
        assertNotNull(controller);
        controller.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);
        advanceTimeByMillis(500);
        assertNotNull(controller.mService);
        assertFalse(controller.isForeground());

        doNothing()
                .when(mMockForegroundServiceUtils)
                .startForeground(any(), anyInt(), any(), anyInt());
        clearInvocations(proxy, mMockForegroundServiceUtils);

        MediaPosition updatedPosition = new MediaPosition(1000L, 500L, 1.0f, 1400L);
        ChromeMediaNotificationManager.show(
                mMediaNotificationInfoBuilder
                        .setInstanceId(1)
                        .setPaused(false)
                        .setPrivate(false)
                        .setMediaPosition(updatedPosition)
                        .build());

        assertTrue(controller.isForeground());
        verify(mMockForegroundServiceUtils, times(1))
                .startForeground(any(), eq(getNotificationId()), any(), anyInt());
    }

    @Test
    @EnableFeatures(MediaFeatureList.OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID)
    public void testPositionUpdateWhileServiceNull_Optimized_RetriesStartForegroundService() {
        // Do not register a running service so mService remains null.
        MediaPosition initialPosition = new MediaPosition(1000L, 100L, 1.0f, 1000L);
        ChromeMediaNotificationManager.show(
                mMediaNotificationInfoBuilder
                        .setInstanceId(1)
                        .setPaused(false)
                        .setPrivate(false)
                        .setMediaPosition(initialPosition)
                        .build());
        MediaNotificationController controller =
                MediaNotificationManager.getControllerByNotificationId(getNotificationId());
        assertNotNull(controller);
        controller.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);
        advanceTimeByMillis(500);
        assertNull(controller.mService);
        verify(mMockForegroundServiceUtils, times(1)).startForegroundService(any());

        clearInvocations(mMockForegroundServiceUtils);

        MediaPosition updatedPosition = new MediaPosition(1000L, 500L, 1.0f, 1400L);
        ChromeMediaNotificationManager.show(
                mMediaNotificationInfoBuilder
                        .setInstanceId(1)
                        .setPaused(false)
                        .setPrivate(false)
                        .setMediaPosition(updatedPosition)
                        .build());

        verify(mMockForegroundServiceUtils, times(1)).startForegroundService(any());
    }

    @Test
    @EnableFeatures(MediaFeatureList.OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID)
    public void testPositionOnlyUpdate_PausedShownNotification_FgsMode_Optimized_UsesFastPath() {
        startAndRegisterService();
        BaseNotificationManagerProxy proxy = spy(new MockNotificationManagerProxy());
        BaseNotificationManagerProxyFactory.setInstanceForTesting(proxy);

        MediaPosition initialPosition = new MediaPosition(1000L, 100L, 1.0f, 1000L);
        ChromeMediaNotificationManager.show(
                mMediaNotificationInfoBuilder
                        .setInstanceId(1)
                        .setPaused(false)
                        .setPrivate(false)
                        .setMediaPosition(initialPosition)
                        .build());
        MediaNotificationController controller =
                MediaNotificationManager.getControllerByNotificationId(getNotificationId());
        assertNotNull(controller);
        controller.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);
        advanceTimeByMillis(500);
        assertTrue(controller.isForeground());

        // Pause the notification and let the throttle window expire.
        ChromeMediaNotificationManager.show(
                mMediaNotificationInfoBuilder
                        .setInstanceId(1)
                        .setPaused(true)
                        .setPrivate(false)
                        .setMediaPosition(initialPosition)
                        .build());
        advanceTimeByMillis(500);
        assertFalse(controller.isForeground());
        assertNotNull(controller.mMediaSession);
        controller.mMediaSession = spy(controller.mMediaSession);

        clearInvocations(proxy, mMockForegroundServiceUtils, controller.mMediaSession);

        MediaPosition updatedPosition = new MediaPosition(1000L, 500L, 0.0f, 1400L);
        ChromeMediaNotificationManager.show(
                mMediaNotificationInfoBuilder
                        .setInstanceId(1)
                        .setPaused(true)
                        .setPrivate(false)
                        .setMediaPosition(updatedPosition)
                        .build());

        ArgumentCaptor<PlaybackStateCompat> stateCaptor =
                ArgumentCaptor.forClass(PlaybackStateCompat.class);
        verify(controller.mMediaSession).setPlaybackState(stateCaptor.capture());
        assertEquals(500L, stateCaptor.getValue().getPosition());
        verify(controller.mMediaSession, never()).setMetadata(any(MediaMetadataCompat.class));
        verify(mMockForegroundServiceUtils, never())
                .startForeground(any(), anyInt(), any(), anyInt());
        verify(proxy, never()).notify(any(), any());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ALLOW_MULTIPLE_MEDIA_NOTIFICATIONS)
    @EnableFeatures(MediaFeatureList.OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID)
    public void testIgnoredPausedUpdateWithPendingReplacement_Optimized_DoesNotDemoteActiveFgs() {
        startAndRegisterService();
        BaseNotificationManagerProxy proxy = spy(new MockNotificationManagerProxy());
        BaseNotificationManagerProxyFactory.setInstanceForTesting(proxy);

        ChromeMediaNotificationManager.show(
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(false).build());
        MediaNotificationController controller =
                MediaNotificationManager.getControllerByNotificationId(getNotificationId());
        assertNotNull(controller);
        controller.mPendingIntentActionSwipe = mock(PendingIntentProvider.class);
        advanceTimeByMillis(500);
        assertTrue(controller.isForeground());
        assertNotNull(controller.mThrottler.mThrottleTask);

        // Queue Tab 2 playing into mLastPendingInfo while still throttled.
        MediaNotificationInfo tab2Playing =
                mMediaNotificationInfoBuilder.setInstanceId(2).setPaused(false).build();
        ChromeMediaNotificationManager.show(tab2Playing);
        assertEquals(tab2Playing, controller.mThrottler.mLastPendingInfo);

        clearInvocations(proxy, mMockForegroundServiceUtils);

        // Tab 1 pausing disagrees with mLastPendingInfo (Tab 2), so
        // shouldIgnoreMediaNotificationInfo() returns true and leaves active FGS and pending Tab 2
        // update untouched.
        ChromeMediaNotificationManager.show(
                mMediaNotificationInfoBuilder.setInstanceId(1).setPaused(true).build());

        assertTrue(controller.isForeground());
        assertEquals(tab2Playing, controller.mThrottler.mLastPendingInfo);
        verify(mMockForegroundServiceUtils, never()).stopForeground(any(), anyInt());
        verify(proxy, never()).notify(any(), any());
    }

    @Test
    @EnableFeatures(MediaFeatureList.OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID)
    public void testIgnoredEmptyActionsShow_Optimized_SchedulesPendingIntentInitializer() {
        MediaNotificationInfo emptyActionsInfo =
                mMediaNotificationInfoBuilder
                        .setInstanceId(1)
                        .setPaused(false)
                        .setMediaSessionActions(Collections.emptySet())
                        .build();
        ChromeMediaNotificationManager.show(emptyActionsInfo);

        MediaNotificationController controller =
                MediaNotificationManager.getControllerByNotificationId(getNotificationId());
        assertNotNull(controller);
        assertNull(controller.mMediaNotificationInfo);
        assertNull(controller.mThrottler.mLastPendingInfo);
        assertNotNull(controller.mPendingIntentInitializer);
        assertNotNull(controller.mPendingIntentInitializer.mSwipeInitTask);
        assertNotNull(controller.mPendingIntentInitializer.mIdleHandler);
    }

    private void startAndRegisterService() {
        ensureService();
        MediaNotificationManager.setService(getNotificationId(), mService);
    }
}
