// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.notifications;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationChannelGroup;

import org.chromium.base.Callback;
import org.chromium.build.annotations.MockedInTests;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.List;
import java.util.function.Function;

/**
 * Base interface for NofificationManagerProxy that only supports simple functionalities. Remove
 * this once AsyncNofificationManagerProxy is set to default.
 */
@MockedInTests // Needed due to R8's computeDelayedInterfaceMethodSyntheticBridges. b/147584922
@NullMarked
public interface BaseNotificationManagerProxy {
    /**
     * @see <a
     *     href="https://developer.android.com/reference/android/app/NotificationManager#cancel(int)">
     *     https://developer.android.com/reference/android/app/NotificationManager#cancel(int)</a>
     */
    void cancel(int id);

    /**
     * @see <a
     *     href="https://developer.android.com/reference/android/app/NotificationManager#cancel(java.lang.String,%20int)">
     *     https://developer.android.com/reference/android/app/NotificationManager#cancel(java.lang.String,%20int)</a>
     */
    void cancel(@Nullable String tag, int id);

    /**
     * @see <a
     *     href="https://developer.android.com/reference/android/app/NotificationManager#cancelAll()">
     *     https://developer.android.com/reference/android/app/NotificationManager#cancelAll()</a>
     */
    void cancelAll();

    /**
     * @see <a
     *     href="https://developer.android.com/reference/android/app/NotificationManager#createNotificationChannel(android.app.NotificationChannel)">
     *     https://developer.android.com/reference/android/app/NotificationManager#createNotificationChannel(android.app.NotificationChannel)</a>
     */
    void createNotificationChannel(NotificationChannel channel);

    /**
     * @see <a
     *     href="https://developer.android.com/reference/android/app/NotificationManager#createNotificationChannelGroup(android.app.NotificationChannelGroup)">
     *     https://developer.android.com/reference/android/app/NotificationManager#createNotificationChannelGroup(android.app.NotificationChannelGroup)</a>
     */
    void createNotificationChannelGroup(NotificationChannelGroup channelGroup);

    /**
     * @see <a
     *     href="https://developer.android.com/reference/android/app/NotificationManager#deleteNotificationChannel(java.lang.String)">
     *     https://developer.android.com/reference/android/app/NotificationManager#deleteNotificationChannel(java.lang.String)</a>
     */
    void deleteNotificationChannel(String id);

    /**
     * Delete all notification channels that satisfies a given function.
     *
     * @param func Function to determine whether a channel Id needs to be deleted.
     */
    void deleteAllNotificationChannels(Function<String, Boolean> func);

    /**
     * Post a Android notification to the notification bar.
     *
     * @param notification A NotificationWrapper object containing all the information about the
     *     notification.
     */
    void notify(NotificationWrapper notification);

    /**
     * Post an Android notification to the notification bar and run {@code callback} on completion.
     *
     * @param notification A NotificationWrapper object containing all the information about the
     *     notification.
     * @param callback Optional runnable invoked once the notification call finishes.
     */
    default void notify(NotificationWrapper notification, @Nullable Runnable callback) {
        notify(notification);
        if (callback != null) callback.run();
    }

    /**
     * @see <a
     *     href=https://developer.android.com/reference/android/app/NotificationManager#deleteNotificationChannelGroup(java.lang.String)">
     *     https://developer.android.com/reference/android/app/NotificationManager#deleteNotificationChannelGroup(java.lang.String)</a>
     */
    void deleteNotificationChannelGroup(String groupId);

    /**
     * @see <a
     *     href="https://developer.android.com/reference/android/app/NotificationManager#getNotificationChannelGroups()">
     *     https://developer.android.com/reference/android/app/NotificationManager#getNotificationChannelGroups()</a>
     */
    void getNotificationChannelGroups(Callback<List<NotificationChannelGroup>> callback);

    /**
     * @see <a
     *     href="https://developer.android.com/reference/android/app/NotificationManager#getNotificationChannels()">
     *     https://developer.android.com/reference/android/app/NotificationManager#getNotificationChannels()</a>
     */
    void getNotificationChannels(Callback<List<NotificationChannel>> callback);

    /**
     * @see <a
     *     href="https://developer.android.com/reference/android/app/NotificationManager#getNotificationChannel()">
     *     https://developer.android.com/reference/android/app/NotificationManager#getNotificationChannel()</a>
     */
    void getNotificationChannel(String channelId, Callback<NotificationChannel> callback);

    /**
     * Synchronously retrieves a notification channel by ID. This is a blocking call into Android's
     * NotificationManager (backed by an in-process cache on newer Android versions).
     *
     * @see <a
     *     href="https://developer.android.com/reference/android/app/NotificationManager#getNotificationChannel(java.lang.String)">
     *     https://developer.android.com/reference/android/app/NotificationManager#getNotificationChannel(java.lang.String)</a>
     */
    @Nullable NotificationChannel getNotificationChannel(String channelId);

    /**
     * A proxy for Android's StatusBarNotification.
     *
     * <p>Instead of returning real StatusBarNotification instances through getActiveNotifications()
     * below, we need this layer of indirection, as the constructor for creating real
     * StatusBarNotification instances is deprecated for non-system apps, making life hard for the
     * MockNotificationManagerProxy implementation.
     */
    interface StatusBarNotificationProxy {
        int getId();

        String getTag();

        Notification getNotification();
    }

    /**
     * @see <a
     *     href="https://developer.android.com/reference/android/app/NotificationManager#getActiveNotifications()">
     *     https://developer.android.com/reference/android/app/NotificationManager#getActiveNotifications()</a>
     */
    void getActiveNotifications(Callback<List<? extends StatusBarNotificationProxy>> callback);
}
