// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.actor.notifications;

import android.app.Notification;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.os.Bundle;

import androidx.core.app.NotificationCompat;

import org.chromium.base.ContextUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.foreground_service.ActorForegroundServiceController;
import org.chromium.chrome.browser.actor.ui.R;
import org.chromium.chrome.browser.notifications.NotificationConstants;
import org.chromium.chrome.browser.notifications.NotificationUmaTracker;
import org.chromium.chrome.browser.notifications.NotificationWrapperBuilderFactory;
import org.chromium.chrome.browser.notifications.channels.ChromeChannelDefinitions;
import org.chromium.components.browser_ui.notifications.NotificationMetadata;
import org.chromium.components.browser_ui.notifications.NotificationWrapper;
import org.chromium.components.browser_ui.notifications.NotificationWrapperBuilder;
import org.chromium.components.browser_ui.notifications.PendingIntentProvider;

/** Builds all types of notifications for Actor tasks. */
@NullMarked
public class ActorNotificationFactory {
    /** Extra for the Intent to show the actor control bottom sheet. */
    public static final String EXTRA_SHOW_ACTOR_CONTROL =
            "org.chromium.chrome.browser.actor.SHOW_ACTOR_CONTROL";

    // Constants for Android 16 (API 36) Promoted Ongoing (Live Updates) notifications.
    public static final String EXTRA_REQUEST_PROMOTED_ONGOING =
            Notification.EXTRA_REQUEST_PROMOTED_ONGOING;
    public static final String EXTRA_SHORT_CRITICAL_TEXT =
            NotificationCompat.EXTRA_SHORT_CRITICAL_TEXT;

    public static final int TASK_STARTS_SOON_NOTIFICATION_ID = 101;
    public static final int OPT_IN_NOTIFICATION_ID = 102;

    /**
     * Builds the notification described by {@code config}.
     *
     * @param config The resolved {@link ActorNotificationConfig} of the notification.
     * @return The built {@link NotificationWrapper}.
     */
    static NotificationWrapper buildNotification(ActorNotificationConfig config) {
        Context context = ContextUtils.getApplicationContext();
        NotificationWrapperBuilder builder =
                NotificationWrapperBuilderFactory.createNotificationWrapperBuilder(
                                ChromeChannelDefinitions.ChannelId.ACTOR,
                                new NotificationMetadata(
                                        NotificationUmaTracker.SystemNotificationType.ACTOR,
                                        config.getNotificationTag(),
                                        config.getNotificationId()))
                        .setSmallIcon(R.drawable.ic_chrome)
                        .setSilent(config.isSilent())
                        .setContentTitle(context.getString(config.getTitleRes()));
        if (config.isOnlyAlertOnce()) {
            builder.setOnlyAlertOnce(true);
        }
        if (config.isHighPriority()) {
            builder.setPriorityBeforeO(Notification.PRIORITY_HIGH);
        }
        String body = config.getBody();
        builder.setContentText(body).setBigTextStyle(body);
        addTaskContent(builder, context, config);
        return builder.buildNotificationWrapper();
    }

    private static void addTaskContent(
            NotificationWrapperBuilder builder, Context context, ActorNotificationConfig config) {
        builder.setLocalOnly(true);
        boolean isOngoing = config.isOngoing();
        if (isOngoing) {
            Bundle extras = new Bundle();
            extras.putBoolean(EXTRA_REQUEST_PROMOTED_ONGOING, true);
            if (config.getChipRes() != 0) {
                extras.putCharSequence(
                        EXTRA_SHORT_CRITICAL_TEXT, context.getString(config.getChipRes()));
            }
            builder.addExtras(extras);
        }
        if (config.isTerminal()) {
            builder.setAutoCancel(true).setOngoing(isOngoing);
        } else {
            builder.setOngoing(true);
        }

        // TODO(crbug.com/564644170): Reuse one routing intent for the content and the action once
        // tests stop expecting one createTrustedBringTabToFrontIntent() call for each.
        builder.setContentIntent(createTabRoutingIntent(context, config));
        @Nullable PendingIntentProvider actionIntent = createTabRoutingIntent(context, config);
        if (actionIntent == null) return;
        builder.addAction(
                R.drawable.ic_chrome,
                context.getString(R.string.actor_notification_button_go_to_chrome),
                actionIntent,
                NotificationUmaTracker.ActionType.ACTOR_VIEW);
    }

    private static @Nullable PendingIntentProvider createTabRoutingIntent(
            Context context, ActorNotificationConfig config) {
        Intent intent =
                ActorForegroundServiceController.get()
                        .createTrustedBringTabToFrontIntent(
                                config.getNotificationId(),
                                config.getTargetTabId(),
                                config.getGlicConversationId(),
                                config.getTaskState());
        if (intent == null) return null;
        return PendingIntentProvider.getActivity(
                context, config.getNotificationId(), intent, PendingIntent.FLAG_UPDATE_CURRENT);
    }

    /**
     * Builds a notification to show that the foreground service has started and the task will start
     * soon.
     *
     * @param isSilent Whether the notification should be silent.
     * @return The built {@link NotificationWrapper}.
     */
    public static NotificationWrapper buildTaskStartsSoonNotification(boolean isSilent) {
        Context context = ContextUtils.getApplicationContext();
        NotificationMetadata metadata =
                new NotificationMetadata(
                        NotificationUmaTracker.SystemNotificationType.ACTOR,
                        /* notificationTag= */ null,
                        TASK_STARTS_SOON_NOTIFICATION_ID);
        return NotificationWrapperBuilderFactory.createNotificationWrapperBuilder(
                        ChromeChannelDefinitions.ChannelId.ACTOR, metadata)
                .setSmallIcon(R.drawable.ic_chrome)
                .setSilent(isSilent)
                .setContentTitle(
                        context.getString(
                                R.string.actor_notification_title_preparing_to_start_task))
                .buildNotificationWrapper();
    }

    /**
     * Builds the system notification shown when a remote experimental triggering opt-in request
     * arrives while Chrome is in the background.
     *
     * @param isPinned Whether the notification is pinned to the foreground service (untagged) or
     *     posted unpinned (tagged under {@link
     *     ActorNotificationService#UNPINNED_NOTIFICATION_TAG}).
     * @param isSilent Whether the notification should be silent (e.g. when transitioning between
     *     pinned and unpinned states after already alerting the user).
     * @return The built {@link NotificationWrapper}.
     */
    public static NotificationWrapper buildOptInNotification(boolean isPinned, boolean isSilent) {
        Intent intent =
                ActorForegroundServiceController.get().createTrustedPendingActorTaskNewTabIntent();
        Context context = ContextUtils.getApplicationContext();
        PendingIntentProvider contentIntent =
                PendingIntentProvider.getActivity(
                        context, OPT_IN_NOTIFICATION_ID, intent, PendingIntent.FLAG_UPDATE_CURRENT);
        Intent cancelIntent =
                new Intent(context, ActorBroadcastReceiver.class)
                        .setAction(NotificationConstants.ACTION_ACTOR_CANCEL);
        PendingIntentProvider cancelPendingIntent =
                PendingIntentProvider.getBroadcast(
                        context,
                        OPT_IN_NOTIFICATION_ID,
                        cancelIntent,
                        PendingIntent.FLAG_UPDATE_CURRENT);

        String title = context.getString(R.string.glic_experimental_opt_in_notification_title);
        String body = context.getString(R.string.glic_experimental_opt_in_notification_body);

        String notificationTag =
                isPinned ? null : ActorNotificationService.UNPINNED_NOTIFICATION_TAG;
        NotificationMetadata metadata =
                new NotificationMetadata(
                        NotificationUmaTracker.SystemNotificationType.ACTOR,
                        notificationTag,
                        OPT_IN_NOTIFICATION_ID);
        NotificationWrapperBuilder builder =
                NotificationWrapperBuilderFactory.createNotificationWrapperBuilder(
                                ChromeChannelDefinitions.ChannelId.ACTOR, metadata)
                        .setSmallIcon(R.drawable.ic_chrome)
                        .setLocalOnly(true)
                        .setAutoCancel(!isPinned)
                        .setOngoing(isPinned)
                        .setSilent(isSilent)
                        .setPriorityBeforeO(Notification.PRIORITY_HIGH)
                        .setCategory(Notification.CATEGORY_RECOMMENDATION)
                        .setContentTitle(title)
                        .setContentText(body)
                        .setBigTextStyle(body)
                        .setContentIntent(contentIntent)
                        .setDeleteIntent(cancelPendingIntent)
                        .addAction(
                                R.drawable.ic_chrome,
                                context.getString(
                                        R.string.glic_experimental_opt_in_notification_action),
                                contentIntent,
                                NotificationUmaTracker.ActionType.ACTOR_VIEW)
                        .addAction(
                                /* icon= */ 0,
                                context.getString(R.string.no_thanks),
                                cancelPendingIntent,
                                NotificationUmaTracker.ActionType.ACTOR_CANCEL);
        if (isSilent) {
            builder.setOnlyAlertOnce(true);
        }
        return builder.buildNotificationWrapper();
    }
}
