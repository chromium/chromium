// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.media.ui;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doCallRealMethod;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import android.app.KeyguardManager;
import android.app.Notification;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowKeyguardManager;
import org.robolectric.shadows.ShadowNotification;

import org.chromium.base.ContextUtils;
import org.chromium.base.ScreenStateReceiver;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.R;
import org.chromium.components.browser_ui.media.MediaNotificationController;
import org.chromium.components.browser_ui.media.MediaNotificationInfo;
import org.chromium.components.browser_ui.media.MediaSessionHelper;
import org.chromium.components.favicon.LargeIconBridge;
import org.chromium.content_public.browser.MediaSession;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.Visibility;
import org.chromium.content_public.browser.test.mock.MockWebContents;
import org.chromium.services.media_session.MediaMetadata;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.atomic.AtomicReference;

/**
 * Test of media notifications to see whether the text updates when the tab title changes or the
 * MediaMetadata gets updated.
 */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {MediaNotificationTestShadowResources.class})
public class MediaNotificationTitleUpdatedTest extends MediaNotificationTestBase {
    private static final int TAB_ID_1 = 1;
    private static final int TAB_ID_2 = 2;
    private static final int THROTTLE_MILLIS =
            MediaNotificationController.Throttler.THROTTLE_MILLIS;
    private static final int HIDE_NOTIFICATION_DELAY_MILLIS =
            MediaSessionHelper.HIDE_NOTIFICATION_DELAY_MILLIS;

    private MediaNotificationTestTabHolder mTabHolder;
    private ShadowKeyguardManager mShadowKeyguardManager;

    @Before
    @Override
    public void setUp() {
        super.setUp();

        getController().mThrottler.mController = getController();
        doCallRealMethod().when(getController()).onServiceStarted(any(MockListenerService.class));
        doCallRealMethod()
                .when(mMockForegroundServiceUtils)
                .startForegroundService(any(Intent.class));
        mTabHolder = createMediaNotificationTestTabHolder(TAB_ID_1, "about:blank", "title1");

        KeyguardManager keyguardManager =
                (KeyguardManager)
                        RuntimeEnvironment.getApplication()
                                .getSystemService(Context.KEYGUARD_SERVICE);
        mShadowKeyguardManager = Shadows.shadowOf(keyguardManager);

        ScreenStateReceiver.getInstance();
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @After
    @Override
    public void tearDown() {
        super.tearDown();
        ScreenStateReceiver.resetForTesting();
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testSessionStatePlaying() {
        mTabHolder.simulateMediaSessionStateChanged(true, false);
        assertEquals("title1", getDisplayedTitle());

        mTabHolder.simulateTitleUpdated("title2");
        advanceTimeByMillis(THROTTLE_MILLIS);
        assertEquals("title2", getDisplayedTitle());
    }

    @Test
    public void testSessionStateNewlyPaused() {
        mTabHolder.simulateMediaSessionStateChanged(true, true);
        assertNull(getController().mNotificationBuilder);

        mTabHolder.simulateTitleUpdated("title2");
        advanceTimeByMillis(THROTTLE_MILLIS);
        assertNull(getController().mNotificationBuilder);
    }

    @Test
    public void testSessionStateUncontrollableAndHidden() {
        mTabHolder.simulateVisibilityChange(Visibility.VISIBLE);
        mTabHolder.simulateMediaSessionStateChanged(
                /* isControllable= */ true, /* isSuspended= */ false);
        assertEquals("title1", getDisplayedTitle());

        mTabHolder.simulateVisibilityChange(Visibility.HIDDEN);
        mTabHolder.simulateMediaSessionStateChanged(
                /* isControllable= */ false, /* isSuspended= */ false);

        // Should NOT be hidden immediately (delayed)
        assertNotNull(getController().mMediaNotificationInfo);

        advanceTimeByMillis(HIDE_NOTIFICATION_DELAY_MILLIS);
        assertNull(getController());
    }

    @Test
    public void testSessionStateUncontrollableAndLocked() {
        mTabHolder.simulateVisibilityChange(Visibility.VISIBLE);
        mTabHolder.simulateMediaSessionStateChanged(
                /* isControllable= */ true, /* isSuspended= */ false);
        assertEquals("title1", getDisplayedTitle());

        mTabHolder.simulateVisibilityChange(Visibility.HIDDEN);
        simulateScreenLock();
        mTabHolder.simulateMediaSessionStateChanged(
                /* isControllable= */ false, /* isSuspended= */ false);

        // Keep the notification alive through the hide grace period even when locked.
        assertNotNull(getController().mMediaNotificationInfo);
        advanceTimeByMillis(HIDE_NOTIFICATION_DELAY_MILLIS - 1);
        assertNotNull(getController().mMediaNotificationInfo);

        advanceTimeByMillis(1);
        assertNull(getController());
    }

    @Test
    public void testSessionStateUncontrollableAndLocked_RecoversBeforeDelay() {
        mTabHolder.simulateVisibilityChange(Visibility.VISIBLE);
        mTabHolder.simulateMediaSessionStateChanged(
                /* isControllable= */ true, /* isSuspended= */ false);
        assertEquals("title1", getDisplayedTitle());

        MediaNotificationController initialController = getController();
        mMockContext.startService(initialController.mDelegate.createServiceIntent());
        assertNotNull(initialController.mService);
        assertTrue(initialController.isForeground());
        clearInvocations(mMockForegroundServiceUtils);

        mTabHolder.simulateVisibilityChange(Visibility.HIDDEN);
        simulateScreenLock();
        mTabHolder.simulateMediaSessionStateChanged(
                /* isControllable= */ false, /* isSuspended= */ false);

        advanceTimeByMillis(HIDE_NOTIFICATION_DELAY_MILLIS - 1);
        assertSame(initialController, getController());
        assertNotNull(getController().mMediaNotificationInfo);

        // Next track becomes controllable before the grace period expires.
        mTabHolder.simulateMediaSessionStateChanged(
                /* isControllable= */ true, /* isSuspended= */ false);
        advanceTimeByMillis(HIDE_NOTIFICATION_DELAY_MILLIS);

        assertSame(initialController, getController());
        assertSame(mService, getController().mService);
        assertTrue(getController().isForeground());
        assertNotNull(getController().mMediaNotificationInfo);
        verify(mMockForegroundServiceUtils, never()).stopForeground(any(), anyInt());
        verify(mMockForegroundServiceUtils, never()).startForegroundService(any());
    }

    @Test
    public void testSessionStateUncontrollableAndLockedDelayed() {
        mTabHolder.simulateVisibilityChange(Visibility.VISIBLE);
        mTabHolder.simulateMediaSessionStateChanged(
                /* isControllable= */ true, /* isSuspended= */ false);
        assertEquals("title1", getDisplayedTitle());

        MediaNotificationController initialController = getController();
        mMockContext.startService(initialController.mDelegate.createServiceIntent());
        assertNotNull(initialController.mService);
        assertTrue(initialController.isForeground());
        clearInvocations(mMockForegroundServiceUtils);

        mTabHolder.simulateVisibilityChange(Visibility.HIDDEN);
        mTabHolder.simulateMediaSessionStateChanged(
                /* isControllable= */ false, /* isSuspended= */ false);

        // Should NOT be hidden immediately (delayed).
        assertNotNull(getController().mMediaNotificationInfo);

        // Locking the screen while the delayed hide is pending must keep the grace period intact.
        simulateScreenLock();
        assertSame(initialController, getController());
        assertNotNull(getController().mMediaNotificationInfo);

        advanceTimeByMillis(HIDE_NOTIFICATION_DELAY_MILLIS - 1);
        assertSame(initialController, getController());
        assertTrue(getController().isForeground());
        verify(mMockForegroundServiceUtils, never()).stopForeground(any(), anyInt());

        advanceTimeByMillis(1);
        assertNull(getController());
    }

    @Test
    public void testSessionStateControllableAndLocked() {
        mTabHolder.simulateVisibilityChange(Visibility.VISIBLE);
        mTabHolder.simulateMediaSessionStateChanged(
                /* isControllable= */ true, /* isSuspended= */ false);
        assertEquals("title1", getDisplayedTitle());

        // Lock the screen, but remains controllable (e.g. background playback)
        simulateScreenLock();
        mTabHolder.simulateVisibilityChange(Visibility.HIDDEN);

        // Should NOT be hidden
        assertNotNull(getController().mMediaNotificationInfo);
    }

    private void simulateScreenLock() {
        // Simulate the system state for screen off/locked without advancing delayed tasks.
        mShadowKeyguardManager.setKeyguardLocked(true);
        ContextUtils.getApplicationContext().sendBroadcast(new Intent(Intent.ACTION_SCREEN_OFF));
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testSessionStateUncontrollableAndVisible() {
        mTabHolder.simulateVisibilityChange(Visibility.VISIBLE);
        mTabHolder.simulateMediaSessionStateChanged(
                /* isControllable= */ true, /* isSuspended= */ false);
        assertEquals("title1", getDisplayedTitle());

        mTabHolder.simulateMediaSessionStateChanged(
                /* isControllable= */ false, /* isSuspended= */ false);

        // Should NOT be hidden immediately
        assertNotNull(getController().mMediaNotificationInfo);

        advanceTimeByMillis(HIDE_NOTIFICATION_DELAY_MILLIS);
        assertNull(getController());
    }

    @Test
    public void testMediaMetadataSetsTitle() {
        mTabHolder.simulateMediaSessionStateChanged(true, false);
        mTabHolder.simulateMediaSessionMetadataChanged(new MediaMetadata("title2", "", ""));
        advanceTimeByMillis(THROTTLE_MILLIS);
        assertEquals("title2", getDisplayedTitle());
    }

    @Test
    public void testMediaMetadataOverridesTitle() {
        mTabHolder.simulateMediaSessionStateChanged(true, false);
        mTabHolder.simulateMediaSessionMetadataChanged(new MediaMetadata("title2", "", ""));
        advanceTimeByMillis(THROTTLE_MILLIS);
        assertEquals("title2", getDisplayedTitle());

        mTabHolder.simulateTitleUpdated("title2");
        advanceTimeByMillis(THROTTLE_MILLIS);
        assertEquals("title2", getDisplayedTitle());
    }

    /**
     * Test if a notification accepts the title update from another tab, using the following steps:
     *   1. set the title of mTab, start the media session, a notification should show up;
     *   2. stop the media session of mTab, the notification shall hide;
     *   3. create newTab, start the media session of newTab, a notification should show up,
     *      set the title of newTab, the notification title should match newTab;
     *   4. change the title of newTab and then mTab to different names,
     *      the notification should have the title of newTab.
     */
    @Test
    public void testMultipleTabs() {
        mTabHolder.simulateMediaSessionStateChanged(true, false);
        assertEquals("title1", getDisplayedTitle());
        mTabHolder.simulateMediaSessionStateChanged(false, false);

        MediaNotificationTestTabHolder newTabHolder =
                createMediaNotificationTestTabHolder(TAB_ID_2, "about:blank", "title2");

        newTabHolder.simulateMediaSessionStateChanged(true, false);
        newTabHolder.simulateTitleUpdated("title3");
        mTabHolder.simulateTitleUpdated("title2");
        advanceTimeByMillis(THROTTLE_MILLIS);
        assertEquals("title3", getDisplayedTitle());
    }

    /**
     * Test for the notification should not update for a paused tab if it mismatches the current tab
     * id:
     *   1. set the title of mTab, start the media session, a notification should show up;
     *   2. create newTab, start the media session of newTab, a notification should show up,
     *      set the title of newTab, the notification will match the title;
     *   3. stop the media session of mTab, and change its title, the notification should not
     *      change.
     */
    @Test
    public void testPreferLastActiveTab() {
        mTabHolder.simulateMediaSessionStateChanged(true, false);
        assertEquals("title1", getDisplayedTitle());

        MediaNotificationTestTabHolder newTabHolder =
                createMediaNotificationTestTabHolder(TAB_ID_2, "about:blank", "title2");

        newTabHolder.simulateMediaSessionStateChanged(true, false);
        newTabHolder.simulateTitleUpdated("title3");

        mTabHolder.simulateMediaSessionStateChanged(false, false);
        mTabHolder.simulateTitleUpdated("title2");

        advanceTimeByMillis(THROTTLE_MILLIS);
        assertEquals("title3", getDisplayedTitle());
    }

    @Test
    public void testMediaMetadataResetsAfterNavigation() {
        mTabHolder.simulateNavigation("https://example.com/", false);
        mTabHolder.simulateMediaSessionStateChanged(true, false);
        mTabHolder.simulateMediaSessionMetadataChanged(new MediaMetadata("title2", "", ""));
        mTabHolder.simulateMediaSessionActionsChanged(DEFAULT_ACTIONS);
        advanceTimeByMillis(THROTTLE_MILLIS);
        assertEquals("title2", getDisplayedTitle());

        mTabHolder.simulateNavigation("https://example1.com/", false);
        mTabHolder.simulateMediaSessionActionsChanged(DEFAULT_ACTIONS);
        advanceTimeByMillis(THROTTLE_MILLIS);
        assertEquals("title1", getDisplayedTitle());
    }

    @Test
    public void testMediaMetadataResetsAfterSameOriginNavigation() {
        mTabHolder.simulateNavigation("https://example.com/", false);
        mTabHolder.simulateMediaSessionStateChanged(true, false);
        mTabHolder.simulateMediaSessionMetadataChanged(new MediaMetadata("title2", "", ""));
        mTabHolder.simulateMediaSessionActionsChanged(DEFAULT_ACTIONS);
        advanceTimeByMillis(THROTTLE_MILLIS);
        assertEquals("title2", getDisplayedTitle());

        mTabHolder.simulateNavigation("https://example.com/foo.html", false);
        mTabHolder.simulateMediaSessionActionsChanged(DEFAULT_ACTIONS);
        advanceTimeByMillis(THROTTLE_MILLIS);
        assertEquals("title1", getDisplayedTitle());
    }

    @Test
    public void testMediaMetadataPersistsAfterSameDocumentNavigation() {
        mTabHolder.simulateNavigation("https://example.com/", false);
        mTabHolder.simulateMediaSessionStateChanged(true, false);
        mTabHolder.simulateMediaSessionMetadataChanged(new MediaMetadata("title2", "", ""));
        mTabHolder.simulateMediaSessionActionsChanged(DEFAULT_ACTIONS);
        advanceTimeByMillis(THROTTLE_MILLIS);
        assertEquals("title2", getDisplayedTitle());

        mTabHolder.simulateNavigation("https://example.com/#1", true);
        mTabHolder.simulateMediaSessionActionsChanged(DEFAULT_ACTIONS);
        advanceTimeByMillis(THROTTLE_MILLIS);
        assertEquals("title2", getDisplayedTitle());
    }

    @Test
    public void testOriginUpdatedFromSourceTitle() {
        mTabHolder.simulateNavigation("about:blank", false);
        mTabHolder.simulateMediaSessionStateChanged(true, false);
        mTabHolder.simulateMediaSessionMetadataChanged(
                new MediaMetadata("title2", "artist", "album", "example.com"));
        mTabHolder.simulateMediaSessionActionsChanged(DEFAULT_ACTIONS);
        advanceTimeByMillis(THROTTLE_MILLIS);

        assertEquals("example.com", getController().mMediaNotificationInfo.origin);
    }

    @Test
    public void testOriginUpdatedFromSourceTitle_NullMetadata() {
        mTabHolder.simulateNavigation("about:blank", false);
        mTabHolder.simulateMediaSessionStateChanged(true, false);
        mTabHolder.simulateMediaSessionMetadataChanged(null);
        mTabHolder.simulateMediaSessionActionsChanged(DEFAULT_ACTIONS);
        advanceTimeByMillis(THROTTLE_MILLIS);

        assertEquals("", getController().mMediaNotificationInfo.origin);
    }

    @Test
    public void testFallbackTitleFromSourceTitle_WhenPageTitleEmpty() {
        mTabHolder.simulateNavigation("about:blank", false);
        mTabHolder.simulateTitleUpdated("");
        mTabHolder.simulateMediaSessionStateChanged(true, false);
        mTabHolder.simulateMediaSessionMetadataChanged(
                new MediaMetadata("", "artist", "album", "example.com"));
        mTabHolder.simulateMediaSessionActionsChanged(DEFAULT_ACTIONS);
        advanceTimeByMillis(THROTTLE_MILLIS);

        assertEquals("example.com", getController().mMediaNotificationInfo.origin);
        assertEquals("example.com", getDisplayedTitle());
    }

    @Test
    public void testFallbackTitleUpdatesWhenSourceTitleChanges_WhenPageTitleEmpty() {
        mTabHolder.simulateNavigation("about:blank", false);
        mTabHolder.simulateTitleUpdated("");
        mTabHolder.simulateMediaSessionStateChanged(true, false);
        mTabHolder.simulateMediaSessionMetadataChanged(
                new MediaMetadata("", "artist", "album", "first.example.com"));
        mTabHolder.simulateMediaSessionActionsChanged(DEFAULT_ACTIONS);
        advanceTimeByMillis(THROTTLE_MILLIS);

        assertEquals("first.example.com", getController().mMediaNotificationInfo.origin);
        assertEquals("first.example.com", getDisplayedTitle());

        // Metadata updates with new sourceTitle on untitled session.
        mTabHolder.simulateMediaSessionMetadataChanged(
                new MediaMetadata("", "artist", "album", "second.example.com"));
        mTabHolder.simulateMediaSessionActionsChanged(DEFAULT_ACTIONS);
        advanceTimeByMillis(THROTTLE_MILLIS);

        assertEquals("second.example.com", getController().mMediaNotificationInfo.origin);
        assertEquals("second.example.com", getDisplayedTitle());
    }

    @Test
    public void testFallbackTitleFromSourceTitleResetsAfterNavigation_WhenPageTitleEmpty() {
        mTabHolder.simulateNavigation("https://first.example.com/", false);
        mTabHolder.simulateTitleUpdated("");
        mTabHolder.simulateMediaSessionStateChanged(true, false);
        mTabHolder.simulateMediaSessionMetadataChanged(
                new MediaMetadata("", "artist", "album", "first.example.com"));
        mTabHolder.simulateMediaSessionActionsChanged(DEFAULT_ACTIONS);
        advanceTimeByMillis(THROTTLE_MILLIS);

        assertEquals("first.example.com", getController().mMediaNotificationInfo.origin);
        assertEquals("first.example.com", getDisplayedTitle());

        // Navigate to a new page before a new page title is set; the old origin should not remain
        // stuck in mFallbackTitle.
        mTabHolder.simulateNavigation("https://second.example.com/", false);
        mTabHolder.simulateMediaSessionMetadataChanged(
                new MediaMetadata("", "artist", "album", "second.example.com"));
        mTabHolder.simulateMediaSessionActionsChanged(DEFAULT_ACTIONS);
        advanceTimeByMillis(THROTTLE_MILLIS);

        assertEquals("second.example.com", getController().mMediaNotificationInfo.origin);
        assertEquals("second.example.com", getDisplayedTitle());
    }

    @Test
    public void testSameDocumentNavigationDoesNotHijackActiveNotificationInSingleMode() {
        mTabHolder.simulateNavigation("https://tab1.example.com/", false);
        mTabHolder.simulateMediaSessionStateChanged(true, false);
        mTabHolder.simulateMediaSessionActionsChanged(DEFAULT_ACTIONS);
        advanceTimeByMillis(THROTTLE_MILLIS);
        assertEquals(TAB_ID_1, getController().mMediaNotificationInfo.instanceId);

        MediaNotificationTestTabHolder tab2Holder =
                createMediaNotificationTestTabHolder(
                        TAB_ID_2, "https://tab2.example.com/", "title2");
        tab2Holder.simulateMediaSessionStateChanged(true, false);
        advanceTimeByMillis(THROTTLE_MILLIS);
        assertEquals(TAB_ID_2, getController().mMediaNotificationInfo.instanceId);
        assertEquals("title2", getDisplayedTitle());

        // Same-document navigation on the non-active playing tab must not hijack the shared
        // notification when attribution did not change.
        mTabHolder.simulateNavigation("https://tab1.example.com/#section2", true);
        advanceTimeByMillis(THROTTLE_MILLIS);
        assertEquals(TAB_ID_2, getController().mMediaNotificationInfo.instanceId);
        assertEquals("title2", getDisplayedTitle());
    }

    @Test
    public void testPausedTabSameDocumentNavigationDoesNotDemoteActiveFgsInSingleMode() {
        mTabHolder.simulateNavigation("https://tab1.example.com/", false);
        mTabHolder.simulateMediaSessionStateChanged(true, false);
        mTabHolder.simulateMediaSessionActionsChanged(DEFAULT_ACTIONS);
        mTabHolder.simulateMediaSessionStateChanged(true, true);
        advanceTimeByMillis(THROTTLE_MILLIS);

        MediaNotificationTestTabHolder tab2Holder =
                createMediaNotificationTestTabHolder(
                        TAB_ID_2, "https://tab2.example.com/", "title2");
        tab2Holder.simulateMediaSessionStateChanged(true, false);
        advanceTimeByMillis(THROTTLE_MILLIS);

        MediaNotificationController controller = getController();
        mMockContext.startService(controller.mDelegate.createServiceIntent());
        assertNotNull(controller.mService);
        assertTrue(controller.isForeground());
        assertEquals(TAB_ID_2, controller.mMediaNotificationInfo.instanceId);
        clearInvocations(mMockForegroundServiceUtils);

        // Same-document navigation on the paused background tab must skip showNotification() so it
        // does not demote Tab 2's active foreground service in single-notification mode.
        mTabHolder.simulateNavigation("https://tab1.example.com/#section2", true);
        advanceTimeByMillis(THROTTLE_MILLIS);

        assertTrue(controller.isForeground());
        assertEquals(TAB_ID_2, controller.mMediaNotificationInfo.instanceId);
        verify(mMockForegroundServiceUtils, never()).stopForeground(any(), anyInt());
    }

    @Test
    public void testPausedTabAttributionChangeDoesNotDemoteActiveFgsInSingleMode() {
        MockWebContents tab1WebContents = mock(MockWebContents.class);
        MediaSession tab1MediaSession = mock(MediaSession.class);
        MediaSessionHelper.setOverriddenMediaSessionForTesting(tab1MediaSession);

        AtomicReference<Bitmap> tab1SmallIcon = new AtomicReference<>();
        MediaSessionHelper.Delegate tab1Delegate =
                new MediaSessionHelper.Delegate() {
                    @Override
                    public Intent createBringTabToFrontIntent() {
                        return new Intent();
                    }

                    @Override
                    public LargeIconBridge getLargeIconBridge() {
                        return null;
                    }

                    @Override
                    public MediaNotificationInfo.Builder createMediaNotificationInfoBuilder() {
                        return new MediaNotificationInfo.Builder()
                                .setInstanceId(TAB_ID_1)
                                .setId(R.id.media_playback_notification)
                                .setNotificationSmallIcon(1);
                    }

                    @Override
                    public boolean updateMediaNotificationInfoBuilder(
                            MediaNotificationInfo.Builder builder) {
                        Bitmap desired = tab1SmallIcon.get();
                        if (builder.getNotificationSmallIconBitmap() == desired) {
                            return false;
                        }
                        builder.setNotificationSmallIconBitmap(desired);
                        return true;
                    }

                    @Override
                    public void showMediaNotification(MediaNotificationInfo notificationInfo) {
                        ChromeMediaNotificationManager.show(notificationInfo);
                    }

                    @Override
                    public void hideMediaNotification() {}

                    @Override
                    public void activateAndroidMediaSession() {}
                };

        MediaSessionHelper tab1Helper = new MediaSessionHelper(tab1WebContents, tab1Delegate);
        tab1Helper.mMediaSessionObserver.mediaSessionActionsChanged(DEFAULT_ACTIONS);
        tab1Helper.mMediaSessionObserver.mediaSessionStateChanged(true, false);
        tab1Helper.mMediaSessionObserver.mediaSessionStateChanged(true, true);
        advanceTimeByMillis(THROTTLE_MILLIS);

        MediaNotificationTestTabHolder tab2Holder =
                createMediaNotificationTestTabHolder(
                        TAB_ID_2, "https://tab2.example.com/", "title2");
        tab2Holder.simulateMediaSessionStateChanged(true, false);
        advanceTimeByMillis(THROTTLE_MILLIS);

        MediaNotificationController controller = getController();
        mMockContext.startService(controller.mDelegate.createServiceIntent());
        assertNotNull(controller.mService);
        assertTrue(controller.isForeground());
        assertEquals(TAB_ID_2, controller.mMediaNotificationInfo.instanceId);
        clearInvocations(mMockForegroundServiceUtils);

        // Even when paused Tab 1's attribution genuinely changes
        // (updateMediaNotificationInfoBuilder
        // returns true), MediaNotificationManager must ignore the paused non-owner update instead
        // of demoting Tab 2's active foreground service.
        tab1SmallIcon.set(Bitmap.createBitmap(24, 24, Bitmap.Config.ARGB_8888));
        tab1Helper.updateNotificationAttribution();
        advanceTimeByMillis(THROTTLE_MILLIS);

        assertTrue(controller.isForeground());
        assertEquals(TAB_ID_2, controller.mMediaNotificationInfo.instanceId);
        assertNull(controller.mMediaNotificationInfo.notificationSmallIconBitmap);
        verify(mMockForegroundServiceUtils, never()).stopForeground(any(), anyInt());

        tab1Helper.destroy();
    }

    @Test
    public void testUpdateNotificationAttribution_OnlyPublishesWhenBuilderModified() {
        MockWebContents webContents = mock(MockWebContents.class);
        MediaSession mediaSession = mock(MediaSession.class);
        MediaSessionHelper.setOverriddenMediaSessionForTesting(mediaSession);

        List<MediaNotificationInfo> shownInfos = new ArrayList<>();
        AtomicReference<Bitmap> nextSmallIcon = new AtomicReference<>();
        MediaSessionHelper.Delegate delegate =
                new MediaSessionHelper.Delegate() {
                    @Override
                    public Intent createBringTabToFrontIntent() {
                        return new Intent();
                    }

                    @Override
                    public LargeIconBridge getLargeIconBridge() {
                        return null;
                    }

                    @Override
                    public MediaNotificationInfo.Builder createMediaNotificationInfoBuilder() {
                        return new MediaNotificationInfo.Builder()
                                .setInstanceId(TAB_ID_1)
                                .setId(R.id.media_playback_notification)
                                .setNotificationSmallIcon(1);
                    }

                    @Override
                    public boolean updateMediaNotificationInfoBuilder(
                            MediaNotificationInfo.Builder builder) {
                        Bitmap desired = nextSmallIcon.get();
                        if (builder.getNotificationSmallIconBitmap() == desired) {
                            return false;
                        }
                        builder.setNotificationSmallIconBitmap(desired);
                        return true;
                    }

                    @Override
                    public void showMediaNotification(MediaNotificationInfo notificationInfo) {
                        shownInfos.add(notificationInfo);
                    }

                    @Override
                    public void hideMediaNotification() {}

                    @Override
                    public void activateAndroidMediaSession() {}
                };

        MediaSessionHelper helper = new MediaSessionHelper(webContents, delegate);
        helper.mMediaSessionObserver.mediaSessionStateChanged(true, false);
        assertEquals(1, shownInfos.size());
        assertNull(shownInfos.get(0).notificationSmallIconBitmap);

        // Unchanged attribution skips showMediaNotification() on direct refresh and same-document
        // navigation.
        helper.updateNotificationAttribution();
        GURL gurl = JUnitTestGURLs.EXAMPLE_URL;
        NavigationHandle sameDocNav =
                NavigationHandle.createForTesting(
                        gurl,
                        /* isInPrimaryMainFrame= */ true,
                        /* isSameDocument= */ true,
                        /* isRendererInitiated= */ false,
                        /* transition= */ 0,
                        /* hasUserGesture= */ false,
                        /* isReload= */ false);
        sameDocNav.callDidFinishForTesting(gurl);
        helper.mWebContentsObserver.didFinishNavigationInPrimaryMainFrame(sameDocNav);
        assertEquals(1, shownInfos.size());

        // Modified attribution publishes the updated notification.
        Bitmap clientIcon = Bitmap.createBitmap(24, 24, Bitmap.Config.ARGB_8888);
        nextSmallIcon.set(clientIcon);
        helper.updateNotificationAttribution();
        assertEquals(2, shownInfos.size());
        assertSame(clientIcon, shownInfos.get(1).notificationSmallIconBitmap);

        // Re-running with the same icon is again a no-op.
        helper.updateNotificationAttribution();
        assertEquals(2, shownInfos.size());

        helper.destroy();
    }

    private CharSequence getDisplayedTitle() {
        Notification notification = getController().mNotificationBuilder.build();
        ShadowNotification shadowNotification = Shadows.shadowOf(notification);

        return shadowNotification.getContentTitle();
    }

    @Override
    int getNotificationId() {
        return R.id.media_playback_notification;
    }
}
