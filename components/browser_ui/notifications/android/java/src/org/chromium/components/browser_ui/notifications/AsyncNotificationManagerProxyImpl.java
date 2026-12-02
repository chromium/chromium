// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.notifications;

import android.app.NotificationChannel;
import android.app.NotificationChannelGroup;

import androidx.core.app.NotificationManagerCompat;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.TraceEvent;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.SequencedTaskRunner;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.NullUnmarked;
import org.chromium.build.annotations.Nullable;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.Callable;
import java.util.function.Function;

/**
 * Default implementation of the AsyncNotificationManagerProxy, which passes through all calls to
 * the normal Android Notification Manager.
 */
@NullMarked
/* package */ class AsyncNotificationManagerProxyImpl implements BaseNotificationManagerProxy {
    private static final String TAG = "AsyncNotifManager";

    private final NotificationManagerCompat mNotificationManager;
    private final SequencedTaskRunner mTaskRunner =
            PostTask.createSequencedTaskRunner(TaskTraits.USER_VISIBLE_MAY_BLOCK);

    private static @Nullable AsyncNotificationManagerProxyImpl sInstance;

    public static AsyncNotificationManagerProxyImpl getInstance() {
        if (sInstance == null) {
            sInstance = new AsyncNotificationManagerProxyImpl();
            ResettersForTesting.register(() -> sInstance = null);
        }
        return sInstance;
    }

    private AsyncNotificationManagerProxyImpl() {
        mNotificationManager = NotificationManagerCompat.from(ContextUtils.getApplicationContext());
    }

    @Override
    public void cancel(int id) {
        runAsync(
                "AsyncNotificationManagerProxyImpl.cancel(id)",
                () -> mNotificationManager.cancel(id));
    }

    @Override
    public void cancel(@Nullable String tag, int id) {
        runAsync(
                "AsyncNotificationManagerProxyImpl.cancel(tag, id)",
                () -> mNotificationManager.cancel(tag, id));
    }

    @Override
    public void cancelAll() {
        runAsync(
                "AsyncNotificationManagerProxyImpl.cancelAll",
                () -> mNotificationManager.cancelAll());
    }

    @Override
    public void createNotificationChannel(NotificationChannel channel) {
        try (TraceEvent te =
                TraceEvent.scoped("AsyncNotificationManagerProxyImpl.createNotificationChannel")) {
            mNotificationManager.createNotificationChannel(channel);
        } catch (Exception e) {
            Log.e(TAG, "Unable to create notification channel.", e);
        }
    }

    @Override
    public void createNotificationChannelGroup(NotificationChannelGroup channelGroup) {
        try (TraceEvent te =
                TraceEvent.scoped(
                        "AsyncNotificationManagerProxyImpl.createNotificationChannelGroup")) {
            mNotificationManager.createNotificationChannelGroup(channelGroup);
        } catch (Exception e) {
            Log.e(TAG, "Unable to create notification channel group.", e);
        }
    }

    @Override
    public void getNotificationChannels(Callback<List<NotificationChannel>> callback) {
        runCallableAndReply(
                "AsyncNotificationManagerProxyImpl.getNotificationChannels",
                () -> mNotificationManager.getNotificationChannels(),
                callback,
                Collections.emptyList());
    }

    @Override
    public void getNotificationChannelGroups(Callback<List<NotificationChannelGroup>> callback) {
        runCallableAndReply(
                "AsyncNotificationManagerProxyImpl.getNotificationChannelGroups",
                () -> mNotificationManager.getNotificationChannelGroups(),
                callback,
                Collections.emptyList());
    }

    @Override
    public void deleteNotificationChannel(String id) {
        runRunnable(
                "AsyncNotificationManagerProxyImpl.deleteNotificationChannel",
                () -> mNotificationManager.deleteNotificationChannel(id));
    }

    @Override
    public void deleteAllNotificationChannels(Function<String, Boolean> func) {
        runRunnable(
                "AsyncNotificationManagerProxyImpl.deleteAllNotificationChannels",
                () -> {
                    for (NotificationChannel channel :
                            mNotificationManager.getNotificationChannels()) {
                        if (func.apply(channel.getId())) {
                            mNotificationManager.deleteNotificationChannel(channel.getId());
                        }
                    }
                });
    }

    @Override
    public void notify(NotificationWrapper notification) {
        notify(notification, null);
    }

    /**
     * Post an Android notification to the notification bar and run {@code callback} on completion.
     *
     * @param notification A NotificationWrapper object containing all the information about the
     *     notification.
     * @param callback Optional runnable invoked on the UI thread once the notification call
     *     finishes.
     */
    @Override
    public void notify(NotificationWrapper notification, @Nullable Runnable callback) {
        if (notification == null
                || notification.getNotification() == null
                || notification.getMetadata() == null) {
            Log.e(TAG, "Failed to create notification.");
            if (callback != null) {
                PostTask.postTask(TaskTraits.UI_DEFAULT, callback);
            }
            return;
        }

        runAsync(
                "AsyncNotificationManagerProxyImpl.notify",
                () ->
                        mNotificationManager.notify(
                                notification.getMetadata().tag,
                                notification.getMetadata().id,
                                notification.getNotification()),
                callback);
    }

    @Override
    public void getNotificationChannel(String channelId, Callback<NotificationChannel> callback) {
        runCallableAndReply(
                "AsyncNotificationManagerProxyImpl.getNotificationChannel",
                () -> mNotificationManager.getNotificationChannel(channelId),
                callback,
                null);
    }

    @Override
    public @Nullable NotificationChannel getNotificationChannel(String channelId) {
        try (TraceEvent te =
                TraceEvent.scoped("AsyncNotificationManagerProxyImpl.getNotificationChannel")) {
            return mNotificationManager.getNotificationChannel(channelId);
        } catch (Exception e) {
            Log.e(TAG, "Unable to get notification channel.", e);
            return null;
        }
    }

    @Override
    public void deleteNotificationChannelGroup(String groupId) {
        runRunnable(
                "AsyncNotificationManagerProxyImpl.deleteNotificationChannelGroup",
                () -> mNotificationManager.deleteNotificationChannelGroup(groupId));
    }

    @Override
    public void getActiveNotifications(
            Callback<List<? extends StatusBarNotificationProxy>> callback) {
        runAsyncAndReply(
                "AsyncNotificationManagerProxyImpl.getActiveNotifications",
                () -> {
                    List<StatusBarNotificationAdaptor> result = new ArrayList<>();
                    for (var notification : mNotificationManager.getActiveNotifications()) {
                        result.add(new StatusBarNotificationAdaptor(notification));
                    }
                    return result;
                },
                callback,
                Collections.emptyList());
    }

    /** Helper method to run a runnable inside a scoped event synchronously. */
    @SuppressWarnings("NoDynamicStringsInTraceEventCheck")
    private void runRunnable(String eventName, Runnable runnable) {
        try (TraceEvent te = TraceEvent.scoped(eventName)) {
            runnable.run();
        } catch (Exception e) {
            Log.e(TAG, "unable to run a runnable.", e);
        }
    }

    /**
     * Helper method to run a callable inside a scoped event synchronously, and execute callback on
     * the UI thread.
     */
    @SuppressWarnings("NoDynamicStringsInTraceEventCheck")
    @NullUnmarked // https://github.com/uber/NullAway/issues/1075
    private <T extends @Nullable Object> void runCallableAndReply(
            String eventName, Callable<T> callable, Callback<T> callback, T defaultValue) {
        T result;
        try (TraceEvent te = TraceEvent.scoped(eventName)) {
            result = callable.call();
        } catch (Exception e) {
            Log.e(TAG, "Unable to call method.", e);
            result = defaultValue;
        }
        T finalResult = result;
        PostTask.postTask(TaskTraits.UI_DEFAULT, callback.bind(finalResult));
    }

    /** Helper method to run a runnable inside a scoped event in background. */
    private void runAsync(String eventName, Runnable runnable) {
        runAsync(eventName, runnable, null);
    }

    /** Helper method to run a runnable inside a scoped event in background. */
    @SuppressWarnings("NoDynamicStringsInTraceEventCheck")
    private void runAsync(String eventName, Runnable runnable, @Nullable Runnable callback) {
        mTaskRunner.execute(
                () -> {
                    try (TraceEvent te = TraceEvent.scoped(eventName)) {
                        runnable.run();
                    } catch (Exception e) {
                        Log.e(TAG, "unable to run a runnable.", e);
                    } finally {
                        if (callback != null) {
                            PostTask.postTask(TaskTraits.UI_DEFAULT, callback);
                        }
                    }
                });
    }

    /**
     * Helper method to run a callable inside a scoped event in background, and execute callback on
     * the UI thread.
     */
    @SuppressWarnings("NoDynamicStringsInTraceEventCheck")
    @NullUnmarked // https://github.com/uber/NullAway/issues/1075
    private <T extends @Nullable Object> void runAsyncAndReply(
            String eventName, Callable<T> callable, Callback<T> callback, T defaultValue) {
        mTaskRunner.execute(
                () -> {
                    T result;
                    try (TraceEvent te = TraceEvent.scoped(eventName)) {
                        result = callable.call();
                    } catch (Exception e) {
                        Log.e(TAG, "Unable to call method.", e);
                        result = defaultValue;
                    }
                    T finalResult = result;
                    PostTask.postTask(TaskTraits.UI_DEFAULT, callback.bind(finalResult));
                });
    }
}
