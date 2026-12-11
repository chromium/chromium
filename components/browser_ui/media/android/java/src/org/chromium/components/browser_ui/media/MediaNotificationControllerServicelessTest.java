// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.media;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.app.Notification;
import android.content.Intent;
import android.os.Looper;
import android.support.v4.media.MediaMetadataCompat;
import android.support.v4.media.session.MediaSessionCompat;
import android.support.v4.media.session.PlaybackStateCompat;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxyFactory;
import org.chromium.components.browser_ui.notifications.ForegroundServiceUtils;
import org.chromium.components.browser_ui.notifications.MockNotificationManagerProxy;
import org.chromium.components.browser_ui.notifications.NotificationMetadata;
import org.chromium.components.browser_ui.notifications.NotificationWrapper;
import org.chromium.components.browser_ui.notifications.NotificationWrapperBuilder;
import org.chromium.services.media_session.MediaMetadata;
import org.chromium.services.media_session.MediaPosition;

/**
 * Tests for {@link MediaNotificationController} in service-less mode (see {@link
 * MediaNotificationController.Delegate#useForegroundService()}), as used by WebView: the
 * notification is posted directly through the notification manager proxy instead of being attached
 * to a foreground service, and action intents are delivered via broadcasts.
 */
@RunWith(BaseRobolectricTestRunner.class)
public class MediaNotificationControllerServicelessTest {
    // Kept identical for notification id, MediaNotificationInfo.id, and media type id, matching
    // the single-notification configuration where the manager doesn't allocate unique ids.
    private static final int NOTIFICATION_ID = 100;
    private static final int TAB_ID = 42;

    private MockNotificationManagerProxy mMockProxy;
    private ForegroundServiceUtils mForegroundServiceUtils;
    private MediaNotificationListener mListener;
    private ServicelessDelegate mDelegate;
    private MediaNotificationController mController;

    /** A Delegate configured for service-less mode. */
    private static class ServicelessDelegate implements MediaNotificationController.Delegate {
        @Override
        public boolean useForegroundService() {
            return false;
        }

        @Override
        public @Nullable Intent createServiceIntent() {
            return null;
        }

        @Override
        public String getAppName() {
            return "TestApp";
        }

        @Override
        public String getNotificationGroupName() {
            return "TestGroup";
        }

        @Override
        public NotificationWrapperBuilder createNotificationWrapperBuilder() {
            NotificationWrapperBuilder builder = mock(NotificationWrapperBuilder.class);
            when(builder.buildNotificationWrapper())
                    .thenReturn(
                            new NotificationWrapper(
                                    new Notification(),
                                    new NotificationMetadata(
                                            /* notificationType= */ 0,
                                            /* notificationTag= */ null,
                                            NOTIFICATION_ID)));
            return builder;
        }

        @Override
        public void onMediaSessionUpdated(MediaSessionCompat session) {}

        @Override
        public void logNotificationShown(NotificationWrapper notification) {}

        @Override
        public int getNotificationId() {
            return NOTIFICATION_ID;
        }

        @Override
        public int getMediaTypeId() {
            return NOTIFICATION_ID;
        }
    }

    @Before
    public void setUp() {
        mMockProxy = spy(new MockNotificationManagerProxy());
        BaseNotificationManagerProxyFactory.setInstanceForTesting(mMockProxy);

        mForegroundServiceUtils = mock(ForegroundServiceUtils.class);
        ForegroundServiceUtils.setInstanceForTesting(mForegroundServiceUtils);

        mListener = mock(MediaNotificationListener.class);

        mDelegate = spy(new ServicelessDelegate());
        mController = new MediaNotificationController(mDelegate);
        // Normally created lazily from the UI-thread idle handler; the tests call
        // showNotification() directly, which requires it to already exist.
        mController.mPendingIntentInitializer.createPendingIntentActionSwipeIfNeeded();
    }

    private MediaNotificationInfo.Builder createInfoBuilder(boolean isPaused) {
        return new MediaNotificationInfo.Builder()
                .setMetadata(new MediaMetadata("title", "artist", "album"))
                .setOrigin("https://example.com")
                .setInstanceId(TAB_ID)
                .setId(NOTIFICATION_ID)
                .setPaused(isPaused)
                .setListener(mListener);
    }

    private void sendActionBroadcast(String action, int targetNotificationId) {
        Intent intent =
                new Intent(action)
                        .setPackage(ContextUtils.getApplicationContext().getPackageName())
                        .putExtra(
                                MediaNotificationController.EXTRA_NOTIFICATION_ID,
                                targetNotificationId);
        ContextUtils.getApplicationContext().sendBroadcast(intent);
        shadowOf(Looper.getMainLooper()).idle();
    }

    @Test
    public void testShowPostsNotificationWithoutForegroundService() {
        mController.showNotification(createInfoBuilder(/* isPaused= */ false).build());

        assertEquals(1, mMockProxy.getNotifications().size());
        assertEquals(NOTIFICATION_ID, mMockProxy.getNotifications().get(0).getId());
        // The whole point of service-less mode: the foreground service machinery is never used.
        verifyNoInteractions(mForegroundServiceUtils);
    }

    @Test
    public void testInitiallyPausedMediaShowsNoNotification() {
        mController.showNotification(createInfoBuilder(/* isPaused= */ true).build());

        assertTrue(mMockProxy.getNotifications().isEmpty());
    }

    @Test
    public void testPauseAfterShowingKeepsNotification() {
        mController.showNotification(createInfoBuilder(/* isPaused= */ false).build());
        mController.showNotification(createInfoBuilder(/* isPaused= */ true).build());

        // The paused update replaces the notification rather than removing it, so the user can
        // resume or dismiss it.
        assertEquals(1, mMockProxy.getNotifications().size());
    }

    @Test
    public void testClearNotificationCancels() {
        mController.showNotification(createInfoBuilder(/* isPaused= */ false).build());
        mController.clearNotification();

        assertTrue(mMockProxy.getNotifications().isEmpty());
    }

    @Test
    public void testActionBroadcastReachesListener() {
        mController.showNotification(createInfoBuilder(/* isPaused= */ false).build());

        sendActionBroadcast(MediaNotificationController.ACTION_PAUSE, NOTIFICATION_ID);

        verify(mListener).onPause(MediaNotificationListener.ACTION_SOURCE_MEDIA_NOTIFICATION);
    }

    @Test
    public void testSwipeBroadcastStopsPlayback() {
        mController.showNotification(createInfoBuilder(/* isPaused= */ false).build());

        sendActionBroadcast(MediaNotificationController.ACTION_SWIPE, NOTIFICATION_ID);

        verify(mListener).onStop(MediaNotificationListener.ACTION_SOURCE_MEDIA_NOTIFICATION);
    }

    @Test
    public void testBroadcastForOtherControllerIsIgnored() {
        mController.showNotification(createInfoBuilder(/* isPaused= */ false).build());

        sendActionBroadcast(MediaNotificationController.ACTION_PAUSE, NOTIFICATION_ID + 1);

        verify(mListener, never()).onPause(anyInt());
    }

    @Test
    public void testNoBroadcastsHandledAfterClear() {
        mController.showNotification(createInfoBuilder(/* isPaused= */ false).build());
        mController.clearNotification();

        sendActionBroadcast(MediaNotificationController.ACTION_PAUSE, NOTIFICATION_ID);

        verify(mListener, never()).onPause(anyInt());
    }

    @Test
    @EnableFeatures(MediaFeatureList.OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID)
    public void testPositionOnlyUpdate_Optimized_SkipsNotificationRebuildAndNotify() {
        MediaPosition initialPosition = new MediaPosition(1000L, 100L, 1.0f, 1000L);
        mController.showNotification(
                createInfoBuilder(/* isPaused= */ false)
                        .setPrivate(false)
                        .setMediaPosition(initialPosition)
                        .build());
        mController.mMediaSession = spy(mController.mMediaSession);
        clearInvocations(mDelegate, mMockProxy, mController.mMediaSession);

        MediaPosition updatedPosition = new MediaPosition(1000L, 500L, 1.0f, 1400L);
        mController.showNotification(
                createInfoBuilder(/* isPaused= */ false)
                        .setPrivate(false)
                        .setMediaPosition(updatedPosition)
                        .build());

        ArgumentCaptor<PlaybackStateCompat> stateCaptor =
                ArgumentCaptor.forClass(PlaybackStateCompat.class);
        verify(mController.mMediaSession).setPlaybackState(stateCaptor.capture());
        assertEquals(500L, stateCaptor.getValue().getPosition());
        verify(mController.mMediaSession, never()).setMetadata(any(MediaMetadataCompat.class));
        verify(mDelegate, never()).createNotificationWrapperBuilder();
        verify(mMockProxy, never()).notify(any(), any());
    }

    @Test
    @EnableFeatures(MediaFeatureList.OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID)
    public void testPositionOnlyUpdate_Optimized_DurationChangeUpdatesMetadataOnly() {
        MediaPosition initialPosition = new MediaPosition(1000L, 100L, 1.0f, 1000L);
        mController.showNotification(
                createInfoBuilder(/* isPaused= */ false)
                        .setPrivate(false)
                        .setMediaPosition(initialPosition)
                        .build());
        mController.mMediaSession = spy(mController.mMediaSession);
        clearInvocations(mDelegate, mMockProxy, mController.mMediaSession);

        MediaPosition updatedPosition = new MediaPosition(2000L, 500L, 1.0f, 1400L);
        mController.showNotification(
                createInfoBuilder(/* isPaused= */ false)
                        .setPrivate(false)
                        .setMediaPosition(updatedPosition)
                        .build());

        ArgumentCaptor<MediaMetadataCompat> metadataCaptor =
                ArgumentCaptor.forClass(MediaMetadataCompat.class);
        ArgumentCaptor<PlaybackStateCompat> stateCaptor =
                ArgumentCaptor.forClass(PlaybackStateCompat.class);
        verify(mController.mMediaSession).setMetadata(metadataCaptor.capture());
        verify(mController.mMediaSession).setPlaybackState(stateCaptor.capture());
        assertEquals(
                2000L,
                metadataCaptor.getValue().getLong(MediaMetadataCompat.METADATA_KEY_DURATION));
        assertEquals(500L, stateCaptor.getValue().getPosition());
        verify(mDelegate, never()).createNotificationWrapperBuilder();
        verify(mMockProxy, never()).notify(any(), any());
    }

    @Test
    @EnableFeatures(MediaFeatureList.OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID)
    public void testPositionOnlyUpdate_Optimized_PrivateDurationChangeSkipsMetadata() {
        MediaPosition initialPosition = new MediaPosition(1000L, 100L, 1.0f, 1000L);
        mController.showNotification(
                createInfoBuilder(/* isPaused= */ false)
                        .setPrivate(true)
                        .setMediaPosition(initialPosition)
                        .build());
        mController.mMediaSession = spy(mController.mMediaSession);
        clearInvocations(mDelegate, mMockProxy, mController.mMediaSession);

        MediaPosition updatedPosition = new MediaPosition(2000L, 500L, 1.0f, 1400L);
        mController.showNotification(
                createInfoBuilder(/* isPaused= */ false)
                        .setPrivate(true)
                        .setMediaPosition(updatedPosition)
                        .build());

        ArgumentCaptor<PlaybackStateCompat> stateCaptor =
                ArgumentCaptor.forClass(PlaybackStateCompat.class);
        verify(mController.mMediaSession).setPlaybackState(stateCaptor.capture());
        assertEquals(500L, stateCaptor.getValue().getPosition());
        verify(mController.mMediaSession, never()).setMetadata(any(MediaMetadataCompat.class));
        verify(mDelegate, never()).createNotificationWrapperBuilder();
        verify(mMockProxy, never()).notify(any(), any());
    }

    @Test
    @EnableFeatures(MediaFeatureList.OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID)
    public void testPositionOnlyUpdate_Optimized_NullToNonNullPositionUpdatesMetadata() {
        mController.showNotification(
                createInfoBuilder(/* isPaused= */ false)
                        .setPrivate(false)
                        .setMediaPosition(null)
                        .build());
        mController.mMediaSession = spy(mController.mMediaSession);
        clearInvocations(mDelegate, mMockProxy, mController.mMediaSession);

        MediaPosition updatedPosition = new MediaPosition(1000L, 500L, 1.0f, 1400L);
        mController.showNotification(
                createInfoBuilder(/* isPaused= */ false)
                        .setPrivate(false)
                        .setMediaPosition(updatedPosition)
                        .build());

        ArgumentCaptor<MediaMetadataCompat> metadataCaptor =
                ArgumentCaptor.forClass(MediaMetadataCompat.class);
        ArgumentCaptor<PlaybackStateCompat> stateCaptor =
                ArgumentCaptor.forClass(PlaybackStateCompat.class);
        verify(mController.mMediaSession).setMetadata(metadataCaptor.capture());
        verify(mController.mMediaSession).setPlaybackState(stateCaptor.capture());
        assertEquals(
                1000L,
                metadataCaptor.getValue().getLong(MediaMetadataCompat.METADATA_KEY_DURATION));
        assertEquals(500L, stateCaptor.getValue().getPosition());
        verify(mDelegate, never()).createNotificationWrapperBuilder();
        verify(mMockProxy, never()).notify(any(), any());
    }

    @Test
    @EnableFeatures(MediaFeatureList.OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID)
    public void testPositionOnlyUpdate_Optimized_NonNullToNullPositionUpdatesMetadata() {
        MediaPosition initialPosition = new MediaPosition(1000L, 100L, 1.0f, 1000L);
        mController.showNotification(
                createInfoBuilder(/* isPaused= */ false)
                        .setPrivate(false)
                        .setMediaPosition(initialPosition)
                        .build());
        mController.mMediaSession = spy(mController.mMediaSession);
        clearInvocations(mDelegate, mMockProxy, mController.mMediaSession);

        mController.showNotification(
                createInfoBuilder(/* isPaused= */ false)
                        .setPrivate(false)
                        .setMediaPosition(null)
                        .build());

        ArgumentCaptor<MediaMetadataCompat> metadataCaptor =
                ArgumentCaptor.forClass(MediaMetadataCompat.class);
        ArgumentCaptor<PlaybackStateCompat> stateCaptor =
                ArgumentCaptor.forClass(PlaybackStateCompat.class);
        verify(mController.mMediaSession).setMetadata(metadataCaptor.capture());
        verify(mController.mMediaSession).setPlaybackState(stateCaptor.capture());
        assertFalse(
                metadataCaptor.getValue().containsKey(MediaMetadataCompat.METADATA_KEY_DURATION));
        assertEquals(
                PlaybackStateCompat.PLAYBACK_POSITION_UNKNOWN,
                stateCaptor.getValue().getPosition());
        verify(mDelegate, never()).createNotificationWrapperBuilder();
        verify(mMockProxy, never()).notify(any(), any());
    }

    @Test
    @DisableFeatures(MediaFeatureList.OPTIMIZE_MEDIA_NOTIFICATION_UPDATES_ANDROID)
    public void testPositionOnlyUpdate_Disabled_RebuildsAndNotifies() {
        MediaPosition initialPosition = new MediaPosition(1000L, 100L, 1.0f, 1000L);
        mController.showNotification(
                createInfoBuilder(/* isPaused= */ false).setMediaPosition(initialPosition).build());
        clearInvocations(mDelegate, mMockProxy);

        MediaPosition updatedPosition = new MediaPosition(1000L, 500L, 1.0f, 1400L);
        mController.showNotification(
                createInfoBuilder(/* isPaused= */ false).setMediaPosition(updatedPosition).build());

        verify(mDelegate).createNotificationWrapperBuilder();
        verify(mMockProxy).notify(any(), any());
    }
}
