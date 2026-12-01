// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.notifications;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.robolectric.Shadows.shadowOf;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationChannelGroup;
import android.app.NotificationManager;
import android.content.Context;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.shadows.ShadowLooper;
import org.robolectric.shadows.ShadowNotificationManager;

import org.chromium.base.task.PostTask;
import org.chromium.base.test.BaseRobolectricTestRunner;

import java.util.ArrayDeque;
import java.util.List;
import java.util.Queue;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;

/** Robolectric unit tests for {@link AsyncNotificationManagerProxyImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AsyncNotificationManagerProxyImplTest {
    private static final String CHANNEL_ID_1 = "test_channel_1";
    private static final String CHANNEL_ID_2 = "test_channel_2";
    private static final String GROUP_ID_1 = "test_group_1";

    private ShadowNotificationManager mShadowNotificationManager;
    private AsyncNotificationManagerProxyImpl mProxy;
    private Queue<Runnable> mPendingBackgroundTasks;

    @Before
    public void setUp() {
        mPendingBackgroundTasks = new ArrayDeque<>();
        PostTask.setPrenativeThreadPoolExecutorForTesting(mPendingBackgroundTasks::add);

        Context context = ApplicationProvider.getApplicationContext();
        NotificationManager notificationManager =
                (NotificationManager) context.getSystemService(Context.NOTIFICATION_SERVICE);
        mShadowNotificationManager = shadowOf(notificationManager);
        mProxy = AsyncNotificationManagerProxyImpl.getInstance();
    }

    private void drainBackgroundTasks() {
        while (!mPendingBackgroundTasks.isEmpty()) {
            mPendingBackgroundTasks.poll().run();
        }
        ShadowLooper.idleMainLooper();
    }

    @Test
    public void testChannelCrudOperationsRunSynchronously() {
        NotificationChannelGroup group = new NotificationChannelGroup(GROUP_ID_1, "Group 1");
        mProxy.createNotificationChannelGroup(group);

        NotificationChannel channel1 =
                new NotificationChannel(
                        CHANNEL_ID_1, "Channel 1", NotificationManager.IMPORTANCE_DEFAULT);
        NotificationChannel channel2 =
                new NotificationChannel(
                        CHANNEL_ID_2, "Channel 2", NotificationManager.IMPORTANCE_DEFAULT);
        mProxy.createNotificationChannel(channel1);
        mProxy.createNotificationChannel(channel2);

        // No background tasks should be queued for channel CRUD.
        assertTrue(mPendingBackgroundTasks.isEmpty());

        AtomicReference<List<NotificationChannel>> channelsRef = new AtomicReference<>();
        mProxy.getNotificationChannels(channelsRef::set);
        ShadowLooper.idleMainLooper();
        assertNotNull(channelsRef.get());
        assertEquals(2, channelsRef.get().size());

        AtomicReference<List<NotificationChannelGroup>> groupsRef = new AtomicReference<>();
        mProxy.getNotificationChannelGroups(groupsRef::set);
        ShadowLooper.idleMainLooper();
        assertNotNull(groupsRef.get());
        assertEquals(1, groupsRef.get().size());

        // Delete a single channel and immediately read it back without draining background tasks.
        mProxy.deleteNotificationChannel(CHANNEL_ID_1);
        assertTrue(mPendingBackgroundTasks.isEmpty());

        AtomicReference<NotificationChannel> deletedChannelRef = new AtomicReference<>();
        mProxy.getNotificationChannel(CHANNEL_ID_1, deletedChannelRef::set);
        ShadowLooper.idleMainLooper();
        assertNull(deletedChannelRef.get());

        // Delete remaining channels matching predicate synchronously.
        mProxy.deleteAllNotificationChannels(id -> id.equals(CHANNEL_ID_2));
        mProxy.deleteNotificationChannelGroup(GROUP_ID_1);
        assertTrue(mPendingBackgroundTasks.isEmpty());

        mProxy.getNotificationChannels(channelsRef::set);
        mProxy.getNotificationChannelGroups(groupsRef::set);
        ShadowLooper.idleMainLooper();
        assertTrue(channelsRef.get().isEmpty());
        assertTrue(groupsRef.get().isEmpty());
    }

    @Test
    public void testNotifyAndCancelRunAsynchronouslyInOrder() {
        NotificationWrapper wrapper =
                new NotificationWrapper(
                        new Notification(),
                        new NotificationMetadata(
                                /* notificationType= */ 0, "tag", /* notificationId= */ 42));
        AtomicBoolean callbackRan = new AtomicBoolean(false);

        mProxy.notify(wrapper, () -> callbackRan.set(true));

        // Should not have executed synchronously before background tasks run.
        assertFalse(mPendingBackgroundTasks.isEmpty());
        assertTrue(mShadowNotificationManager.getAllNotifications().isEmpty());
        assertFalse(callbackRan.get());

        drainBackgroundTasks();
        assertEquals(1, mShadowNotificationManager.getAllNotifications().size());
        assertTrue(callbackRan.get());

        mProxy.cancel("tag", 42);
        assertFalse(mPendingBackgroundTasks.isEmpty());
        assertEquals(1, mShadowNotificationManager.getAllNotifications().size());

        drainBackgroundTasks();
        assertTrue(mShadowNotificationManager.getAllNotifications().isEmpty());
    }
}
