// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.media;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.PendingIntent;
import android.app.Service;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ServiceInfo;
import android.graphics.drawable.Icon;
import android.os.Handler;
import android.os.MessageQueue;
import android.support.v4.media.MediaMetadataCompat;
import android.support.v4.media.session.MediaSessionCompat;
import android.support.v4.media.session.PlaybackStateCompat;
import android.text.TextUtils;
import android.util.SparseArray;
import android.view.KeyEvent;

import androidx.annotation.VisibleForTesting;
import androidx.core.app.NotificationCompat;

import org.chromium.base.CollectionUtil;
import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.Log;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TimeUtils;
import org.chromium.build.annotations.EnsuresNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.RequiresNonNull;
import org.chromium.components.browser_ui.media.MediaNotificationManager.MediaTypeId;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxy;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxyFactory;
import org.chromium.components.browser_ui.notifications.ForegroundServiceUtils;
import org.chromium.components.browser_ui.notifications.NotificationWrapper;
import org.chromium.components.browser_ui.notifications.NotificationWrapperBuilder;
import org.chromium.components.browser_ui.notifications.PendingIntentProvider;
import org.chromium.media_session.mojom.MediaSessionAction;
import org.chromium.services.media_session.MediaMetadata;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/**
 * A class that manages the notification, foreground service, and {@link MediaSessionCompat} for a
 * specific type of media.
 */
@NullMarked
public class MediaNotificationController {
    private static final String TAG = "MediaNotification";

    // The maximum number of actions in CompactView media notification.
    private static final int COMPACT_VIEW_ACTIONS_COUNT = 3;

    // The maximum number of actions in BigView media notification.
    private static final int BIG_VIEW_ACTIONS_COUNT = 5;

    // Pending intent for `ACTION_SWIPE`. This intent is scheduled to be created when the UI thread
    // message queue is idle, the first time it is needed, with the goal of reducing input handling
    // delay.
    @VisibleForTesting public @Nullable PendingIntentProvider mPendingIntentActionSwipe;

    // Used to help initialize `mPendingIntentActionSwipe`.
    @VisibleForTesting public @Nullable PendingIntentInitializer mPendingIntentInitializer;

    // In service-less mode, identifies which controller an action broadcast is addressed to, so
    // multiple live controllers don't process each other's actions.
    @VisibleForTesting
    public static final String EXTRA_NOTIFICATION_ID =
            "org.chromium.components.browser_ui.media.EXTRA_NOTIFICATION_ID";

    public static final String ACTION_PLAY = "org.chromium.components.browser_ui.media.ACTION_PLAY";
    public static final String ACTION_PAUSE =
            "org.chromium.components.browser_ui.media.ACTION_PAUSE";
    public static final String ACTION_STOP = "org.chromium.components.browser_ui.media.ACTION_STOP";
    public static final String ACTION_SWIPE =
            "org.chromium.components.browser_ui.media.ACTION_SWIPE";
    public static final String ACTION_CANCEL =
            "org.chromium.components.browser_ui.media.ACTION_CANCEL";
    public static final String ACTION_PREVIOUS_TRACK =
            "org.chromium.components.browser_ui.media.ACTION_PREVIOUS_TRACK";
    public static final String ACTION_NEXT_TRACK =
            "org.chromium.components.browser_ui.media.ACTION_NEXT_TRACK";
    public static final String ACTION_SEEK_FORWARD =
            "org.chromium.components.browser_ui.media.ACTION_SEEK_FORWARD";
    public static final String ACTION_SEEK_BACKWARD =
            "MediaNotificationmanager.ListenerService.SEEK_BACKWARD";

    // TODO(xingliu): These must match NotificationUmaTracker's action id. Remove these when
    // notification code is modularized.
    public static final int MEDIA_ACTION_PLAY = 17;
    public static final int MEDIA_ACTION_PAUSE = 18;
    public static final int MEDIA_ACTION_STOP = 19;
    public static final int MEDIA_ACTION_PREVIOUS_TRACK = 20;
    public static final int MEDIA_ACTION_NEXT_TRACK = 21;
    public static final int MEDIA_ACTION_SEEK_FORWARD = 22;
    public static final int MEDIA_ACTION_SEEK_BACKWARD = 23;

    // ListenerService running for the notification. Only non-null when showing.
    @VisibleForTesting public @Nullable Service mService;

    // In service-less mode (see Delegate#useForegroundService()), receives the notification
    // action broadcasts. Only non-null while the notification is showing.
    private @Nullable BroadcastReceiver mActionReceiver;

    // In service-less mode, tracks whether the notification has been posted. This substitutes for
    // the `mService != null` checks that gate the service-based lifecycle.
    private boolean mServicelessNotificationShown;

    @VisibleForTesting public Delegate mDelegate;

    private final SparseArray<MediaButtonInfo> mActionToButtonInfo;

    @VisibleForTesting public @Nullable NotificationWrapperBuilder mNotificationBuilder;

    // |mMediaNotificationInfo| should be not null if and only if the notification is showing.
    @VisibleForTesting public @Nullable MediaNotificationInfo mMediaNotificationInfo;

    @VisibleForTesting public long mTimeOfLastPauseMs = -1;

    private boolean mIsForeground;

    // Number of in-flight BaseNotificationManagerProxy#notify() calls for this controller.
    private int mPendingNotifyCount;

    @VisibleForTesting public @Nullable MediaSessionCompat mMediaSession;

    @VisibleForTesting public Throttler mThrottler;

    /** Helper class to prevent spamming notification updates. */
    @VisibleForTesting
    public static class Throttler {
        @VisibleForTesting public static final int THROTTLE_MILLIS = 500;

        @VisibleForTesting public MediaNotificationController mController;

        private final Handler mHandler;

        @VisibleForTesting
        public Throttler(MediaNotificationController manager) {
            mController = manager;
            mHandler = new Handler();
        }

        // When |mThrottleTask| is non-null, it will always be queued in mHandler. When
        // |mThrottleTask| is non-null, all notification updates will be throttled and their info
        // will be stored as mLastPendingInfo. When |mThrottleTask| fires, it will call {@link
        // showNotification()} with the latest queued notification info.
        @VisibleForTesting public @Nullable Runnable mThrottleTask;

        // The last pending info. If non-null, it will be the latest notification info.
        // Otherwise, the latest notification info will be |mController.mMediaNotificationInfo|.
        //
        // If `mLastPendingInfo` or `mPendingIntentActionSwipe` are null, no notification will be
        // shown. When `mThrottleTask` fires and `mLastPendingInfo` is null, the throttled state
        // will end.
        @VisibleForTesting public @Nullable MediaNotificationInfo mLastPendingInfo;

        /**
         * Queue `mediaNotificationInfo` for update.
         *
         * @param mediaNotificationInfo The notification info to be queued.
         */
        public void queueNotification(MediaNotificationInfo mediaNotificationInfo) {
            assert mediaNotificationInfo != null;
            mController.schedulePendingIntentConstructionIfNeeded();
            if (mController.shouldIgnoreMediaNotificationInfo(mediaNotificationInfo)) {
                return;
            }

            showNotificationImmediately(mediaNotificationInfo);
        }

        /**
         * Clears the pending notification and `PendingIntentInitializer` tasks, and enters the
         * unthrottled state.
         */
        public void clearPendingNotifications() {
            if (mThrottleTask != null) {
                mHandler.removeCallbacks(mThrottleTask);
            }
            mLastPendingInfo = null;
            mThrottleTask = null;

            if (mController.mPendingIntentInitializer != null) {
                mController.mPendingIntentInitializer.clearPendingTasks();
            }
        }

        /**
         * Shows notification immediately if no notification has been updated in the last
         * THROTTLE_MILLIS, and queue a task for blocking further updates.
         *
         * <p>In unthrottled state (i.e. `mThrottleTask` == null), the notification will be updated
         * immediately and enter the throttled state. In throttled state, the method will only
         * update the pending notification info, which will be used for updating the notification
         * when `mThrottleTask` is fired.
         */
        @VisibleForTesting
        public void showNotificationImmediately(MediaNotificationInfo mediaNotificationInfo) {
            // Keep `mLastPendingInfo` up to date with the latest notification info.
            mLastPendingInfo = mediaNotificationInfo;

            // Return if we are in a throttled state.
            if (mThrottleTask != null) {
                return;
            }

            // Show the notification and clear `mLastPendingInfo` to prevent the next scheduled task
            // from showing a notification, if no new notifications are received.
            if (mController.mPendingIntentActionSwipe != null) {
                mController.showNotification(mediaNotificationInfo);
                mLastPendingInfo = null;
            }

            // Create a task to show a notification for the latest `mLastPendingInfo` that is queued
            // while the task is waiting to run. The task will fire after `THROTTLE_MILLIS` has
            // elapsed.
            //
            // `mThrottleTask` takes care of clearing itself and `mLastPendingInfo` controls when to
            // exit the throttled state.
            mThrottleTask =
                    () -> {
                        mThrottleTask = null;
                        if (mLastPendingInfo != null) {
                            showNotificationImmediately(mLastPendingInfo);
                        }
                    };

            // Enter throttled state.
            if (!mHandler.postDelayed(mThrottleTask, THROTTLE_MILLIS)) {
                Log.w(TAG, "Failed to post the throttler task.");
                mThrottleTask = null;
            }
        }
    }

    /**
     * Helper class to initialize the `mPendingIntentActionSwipe` pending intent when the UI thread
     * message queue is idle.
     *
     * <p>This class will add an `IdleHandler` to the UI thread message queue and schedule a delayed
     * task. If the UI thread is not idle before `MAX_INIT_WAIT_TIME_MILLIS`, then
     * `mPendingIntentActionSwipe` will be initialized by the delayed task.
     *
     * <p>If the idle task runs before `MAX_INIT_WAIT_TIME_MILLIS`, it will cancel the delayed task.
     */
    public static class PendingIntentInitializer {
        @VisibleForTesting public static final int MAX_INIT_WAIT_TIME_MILLIS = 2000;

        @VisibleForTesting public MediaNotificationController mController;

        private final Handler mHandler;

        // Task to perform initialization if the pending intent has not been initialized after
        // `MAX_INIT_WAIT_TIME_MILLIS`.
        @VisibleForTesting public @Nullable Runnable mSwipeInitTask;

        // Idle handler to initialize the pending intent when the UI thread message queue is idle.
        @VisibleForTesting public MessageQueue.@Nullable IdleHandler mIdleHandler;

        // Indicates whether the tasks to initialize the pending intent have been scheduled or not.
        private boolean mTasksScheduled;

        @VisibleForTesting
        public PendingIntentInitializer(MediaNotificationController controller) {
            mController = controller;
            mHandler = new Handler();
        }

        /** Schedules the `mPendingIntentActionSwipe` construction if needed. */
        @VisibleForTesting
        public void schedulePendingIntentConstructionIfNeeded() {
            if (mController.mPendingIntentActionSwipe != null || mTasksScheduled) {
                return;
            }

            postDelayedTask();
            scheduleIdleTask();

            mTasksScheduled = true;
        }

        @VisibleForTesting
        public void createPendingIntentActionSwipeIfNeeded() {
            if (mController.mPendingIntentActionSwipe != null) {
                return;
            }

            clearPendingTasks();
            mController.mPendingIntentActionSwipe = mController.createPendingIntent(ACTION_SWIPE);
            mController.mPendingIntentInitializer = null;
        }

        /**
         * Schedules a delayed task to initialize `mPendingIntentActionSwipe`, if the pending intent
         * has not been initialized after `MAX_INIT_WAIT_TIME_MILLIS`.
         */
        @VisibleForTesting
        public void postDelayedTask() {
            mSwipeInitTask = () -> createPendingIntentActionSwipeIfNeeded();
            mHandler.postDelayed(mSwipeInitTask, MAX_INIT_WAIT_TIME_MILLIS);
        }

        /**
         * Adds a new `IdleHandler` to initialize `mPendingIntentActionSwipe` whenever the UI thread
         * message queue is idle.
         */
        @VisibleForTesting
        public void scheduleIdleTask() {
            mIdleHandler =
                    () -> {
                        mIdleHandler = null;
                        createPendingIntentActionSwipeIfNeeded();
                        return false;
                    };
            mHandler.getLooper().getQueue().addIdleHandler(mIdleHandler);
        }

        /**
         * Cancels any scheduled delayed task and idle handler so initialization can be rescheduled.
         */
        @VisibleForTesting
        public void clearPendingTasks() {
            if (mSwipeInitTask != null) {
                mHandler.removeCallbacks(mSwipeInitTask);
                mSwipeInitTask = null;
            }
            if (mIdleHandler != null) {
                mHandler.getLooper().getQueue().removeIdleHandler(mIdleHandler);
                mIdleHandler = null;
            }
            mTasksScheduled = false;
        }
    }

    private final MediaSessionCompat.Callback mMediaSessionCallback =
            new MediaSessionCompat.Callback() {
                @Override
                public boolean onMediaButtonEvent(Intent mediaButtonIntent) {
                    if (mediaButtonIntent == null) {
                        return super.onMediaButtonEvent(mediaButtonIntent);
                    }
                    KeyEvent event =
                            IntentUtils.safeGetParcelableExtra(
                                    mediaButtonIntent, Intent.EXTRA_KEY_EVENT);
                    if (event != null
                            && event.getAction() == KeyEvent.ACTION_DOWN
                            && mMediaNotificationInfo != null
                            && mMediaNotificationInfo.isPaused) {
                        long timeSincePauseMs =
                                mTimeOfLastPauseMs >= 0
                                        ? TimeUtils.elapsedRealtimeMillis() - mTimeOfLastPauseMs
                                        : -1;
                        MediaSessionUma.recordMediaButtonWhilePaused(
                                event.getKeyCode(), timeSincePauseMs);
                    }
                    return super.onMediaButtonEvent(mediaButtonIntent);
                }

                @Override
                public void onPlay() {
                    MediaNotificationController.this.onPlay(
                            MediaNotificationListener.ACTION_SOURCE_MEDIA_SESSION);
                }

                @Override
                public void onPause() {
                    MediaNotificationController.this.onPause(
                            MediaNotificationListener.ACTION_SOURCE_MEDIA_SESSION);
                }

                @Override
                public void onSkipToPrevious() {
                    MediaNotificationController.this.onMediaSessionAction(
                            MediaSessionAction.PREVIOUS_TRACK);
                }

                @Override
                public void onSkipToNext() {
                    MediaNotificationController.this.onMediaSessionAction(
                            MediaSessionAction.NEXT_TRACK);
                }

                @Override
                public void onFastForward() {
                    MediaNotificationController.this.onMediaSessionAction(
                            MediaSessionAction.SEEK_FORWARD);
                }

                @Override
                public void onRewind() {
                    MediaNotificationController.this.onMediaSessionAction(
                            MediaSessionAction.SEEK_BACKWARD);
                }

                @Override
                public void onSeekTo(long pos) {
                    MediaNotificationController.this.onMediaSessionSeekTo(pos);
                }
            };

    public MediaSessionCompat.Callback getMediaSessionCallbackForTesting() {
        return mMediaSessionCallback;
    }

    /**
     * Finishes starting the service on O+.
     *
     * <p>If startForegroundService() was called, the app MUST call startForeground on the created
     * service no matter what or it will crash.
     *
     * @param service the {@link Service} on which {@link Context#startForegroundService()} has been
     *     called.
     * @param notification a minimal version of the notification associated with the service.
     * @return true if {@link Service#startForeground()} succeeded, false otherwise.
     */
    public static boolean finishStartingForegroundServiceOnO(
            Service service, NotificationWrapper notification) {
        if (service == null || notification == null || notification.getNotification() == null) {
            return false;
        }
        try {
            // Binds `service` in Android OS to `notification.getMetadata().id` and marks that
            // notification with `FLAG_FOREGROUND_SERVICE` (ignoring `cancel(id)` until
            // `stopForeground()` is called), without updating any controller's `mIsForeground`.
            ForegroundServiceUtils.getInstance()
                    .startForeground(
                            service,
                            notification.getMetadata().id,
                            notification.getNotification(),
                            ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK);
            return true;
        } catch (RuntimeException e) {
            Log.e(TAG, "Unable to start media foreground service", e);
            return false;
        }
    }

    @VisibleForTesting
    public PendingIntentProvider createPendingIntent(String action) {
        if (!mDelegate.useForegroundService()) {
            // Deliver the action as a broadcast to the receiver registered in
            // registerActionReceiverIfNeeded(). The explicit package keeps the broadcast within
            // the app. The notification id, both as an extra and as the request code, keeps
            // concurrent controllers' PendingIntents and broadcasts apart.
            Intent intent =
                    new Intent(action)
                            .setPackage(getContext().getPackageName())
                            .putExtra(EXTRA_NOTIFICATION_ID, mDelegate.getNotificationId());
            return PendingIntentProvider.getBroadcast(
                    getContext(),
                    /* requestCode= */ mDelegate.getNotificationId(),
                    intent,
                    PendingIntent.FLAG_CANCEL_CURRENT
                            | IntentUtils.getPendingIntentMutabilityFlag(false));
        }
        Intent intent = assumeNonNull(mDelegate.createServiceIntent()).setAction(action);
        int notificationId = mDelegate.getNotificationId();
        intent.putExtra(EXTRA_NOTIFICATION_ID, notificationId);
        return PendingIntentProvider.getService(
                getContext(),
                notificationId,
                intent,
                PendingIntent.FLAG_CANCEL_CURRENT
                        | IntentUtils.getPendingIntentMutabilityFlag(false));
    }

    /**
     * The class containing all the information for adding a button in the notification for an
     * action.
     */
    private static final class MediaButtonInfo {
        /** The resource ID of this media button icon. */
        public final int iconResId;

        /** The resource ID of this media button description. */
        public final int descriptionResId;

        /** The intent string to be fired when this media button is clicked. */
        public final String intentString;

        /** The ID to identify the notification button. */
        public final int buttonId;

        public MediaButtonInfo(
                int buttonResId, int descriptionResId, String intentString, int buttonId) {
            this.iconResId = buttonResId;
            this.descriptionResId = descriptionResId;
            this.intentString = intentString;
            this.buttonId = buttonId;
        }
    }

    /** An interface for separating embedder-specific logic. */
    public interface Delegate {
        /**
         * Whether the notification is attached to a foreground Service started via {@link
         * #createServiceIntent()}. Embedders that cannot declare a Service in the app manifest
         * (e.g. WebView, which is loaded into the host app at runtime) return false; the
         * notification is then posted directly and its action intents are delivered via a broadcast
         * receiver registered by the controller, at the cost of the process-lifetime guarantees a
         * foreground service provides.
         */
        default boolean useForegroundService() {
            return true;
        }

        /**
         * Returns an intent that will start a Service which listens to notification actions, or
         * null if {@link #useForegroundService()} is false.
         */
        @Nullable Intent createServiceIntent();

        /** Returns the name of the embedding app. */
        String getAppName();

        /** Returns the notification group name used to prevent automatic grouping. */
        String getNotificationGroupName();

        /** Returns a builder suitable as a starting point for creating the notification. */
        NotificationWrapperBuilder createNotificationWrapperBuilder();

        /** Called when the Android MediaSession has been updated. */
        void onMediaSessionUpdated(MediaSessionCompat session);

        /** Called when a notification has been shown and should be logged in UMA. */
        void logNotificationShown(NotificationWrapper notification);

        /** Returns the media type ID associated with this delegate. */
        @MediaTypeId
        int getMediaTypeId();

        /** Returns the unique notification ID associated with this delegate. */
        int getNotificationId();
    }

    public MediaNotificationController(Delegate delegate) {
        mDelegate = delegate;

        mActionToButtonInfo = new SparseArray<>();

        mActionToButtonInfo.put(
                MediaSessionAction.PLAY,
                new MediaButtonInfo(
                        R.drawable.ic_play_arrow_white_24dp,
                        R.string.accessibility_play,
                        ACTION_PLAY,
                        MEDIA_ACTION_PLAY));
        mActionToButtonInfo.put(
                MediaSessionAction.PAUSE,
                new MediaButtonInfo(
                        R.drawable.ic_pause_white_24dp,
                        R.string.accessibility_pause,
                        ACTION_PAUSE,
                        MEDIA_ACTION_PAUSE));
        mActionToButtonInfo.put(
                MediaSessionAction.STOP,
                new MediaButtonInfo(
                        R.drawable.ic_stop_white_24dp,
                        R.string.accessibility_stop,
                        ACTION_STOP,
                        MEDIA_ACTION_STOP));
        mActionToButtonInfo.put(
                MediaSessionAction.PREVIOUS_TRACK,
                new MediaButtonInfo(
                        R.drawable.ic_skip_previous_white_24dp,
                        R.string.accessibility_previous_track,
                        ACTION_PREVIOUS_TRACK,
                        MEDIA_ACTION_PREVIOUS_TRACK));
        mActionToButtonInfo.put(
                MediaSessionAction.NEXT_TRACK,
                new MediaButtonInfo(
                        R.drawable.ic_skip_next_white_24dp,
                        R.string.accessibility_next_track,
                        ACTION_NEXT_TRACK,
                        MEDIA_ACTION_NEXT_TRACK));
        mActionToButtonInfo.put(
                MediaSessionAction.SEEK_FORWARD,
                new MediaButtonInfo(
                        R.drawable.ic_fast_forward_white_24dp,
                        R.string.accessibility_seek_forward,
                        ACTION_SEEK_FORWARD,
                        MEDIA_ACTION_SEEK_FORWARD));
        mActionToButtonInfo.put(
                MediaSessionAction.SEEK_BACKWARD,
                new MediaButtonInfo(
                        R.drawable.ic_fast_rewind_white_24dp,
                        R.string.accessibility_seek_backward,
                        ACTION_SEEK_BACKWARD,
                        MEDIA_ACTION_SEEK_BACKWARD));

        mThrottler = new Throttler(this);

        // Create `mPendingIntentInitializer`, which will be used to help initialize
        // `mPendingIntentActionSwipe`.
        mPendingIntentInitializer = new PendingIntentInitializer(this);
    }

    /**
     * Registers the started {@link Service} with the manager and creates the notification.
     *
     * @param service the service that was started
     */
    public void onServiceStarted(Service service) {
        if (mService == service) return;

        mService = service;
        MediaNotificationManager.setService(getMediaTypeId(), service);

        if (mMediaNotificationInfo == null) {
            finishStartingForegroundServiceOnO(
                    mService,
                    mDelegate.createNotificationWrapperBuilder().buildNotificationWrapper());
            ForegroundServiceUtils.getInstance()
                    .stopForeground(mService, Service.STOP_FOREGROUND_REMOVE);
            return;
        }

        // Record UMA metrics for the show event.
        if (shouldBeForeground() && !mIsForeground) {
            promote(/* shouldLogNotification= */ true);
        } else {
            // Android O+ requires startForeground() after startForegroundService(), even if this
            // controller is now paused or another tab took over as the active FGS owner while the
            // service was starting.
            updateMediaSession();
            updateNotificationBuilder();
            NotificationWrapper notification = mNotificationBuilder.buildNotificationWrapper();
            finishStartingForegroundServiceOnO(mService, notification);

            // Detach immediately so this notification doesn't stay stuck with
            // FLAG_FOREGROUND_SERVICE while mIsForeground is false (which would prevent
            // clearNotification() from canceling it).
            demoteInternal();
            updateNotification(/* shouldLogNotification= */ true);

            // If there was an active controller that got detached above, we need to attach it now.
            MediaNotificationController activeController =
                    MediaNotificationManager.getActiveOrFallbackControllerByMediaTypeId(
                            getMediaTypeId());
            if (activeController != null && activeController.isForeground()) {
                activeController.updateNotification(/* shouldLogNotification= */ false);
            }
        }
    }

    /** Handles the service destruction. */
    public void onServiceDestroyed() {
        mService = null;
        mIsForeground = false;
        MediaNotificationManager.setService(getMediaTypeId(), null);
    }

    public boolean processIntent(Service service, @Nullable Intent intent) {
        if (intent == null || mMediaNotificationInfo == null) return false;

        if (intent.getAction() == null) {
            // The intent comes from  {@link AppHooks#startForegroundService}.
            onServiceStarted(service);
        } else {
            // In multiple-notification mode, a paused notification outlives its service when
            // Android stops the idle background service (onServiceDestroyed() nulls mService
            // without hiding the notification). When the user later triggers a notification
            // action (e.g. Play or Swipe), PendingIntent.getService() launches a new service
            // instance with a non-null action, bypassing onServiceStarted(). Re-bind mService
            // and the shared service map when null or stale so stopListenerService() can stop
            // it on Swipe/Stop and showNotification() can directly promote it on Play without
            // a redundant startForegroundService() call.
            if (mService != service) {
                mService = service;
                MediaNotificationManager.setService(getMediaTypeId(), service);
            }
            processAction(intent.getAction());
        }
        return true;
    }

    public void processAction(String action) {
        if (ACTION_STOP.equals(action)
                || ACTION_SWIPE.equals(action)
                || ACTION_CANCEL.equals(action)) {
            onStop(MediaNotificationListener.ACTION_SOURCE_MEDIA_NOTIFICATION);
            stopListenerService();
        } else if (ACTION_PLAY.equals(action)) {
            onPlay(MediaNotificationListener.ACTION_SOURCE_MEDIA_NOTIFICATION);
        } else if (ACTION_PAUSE.equals(action)) {
            onPause(MediaNotificationListener.ACTION_SOURCE_MEDIA_NOTIFICATION);
        } else if (ACTION_PREVIOUS_TRACK.equals(action)) {

            onMediaSessionAction(MediaSessionAction.PREVIOUS_TRACK);
        } else if (ACTION_NEXT_TRACK.equals(action)) {
            onMediaSessionAction(MediaSessionAction.NEXT_TRACK);
        } else if (ACTION_SEEK_FORWARD.equals(action)) {
            onMediaSessionAction(MediaSessionAction.SEEK_FORWARD);
        } else if (ACTION_SEEK_BACKWARD.equals(action)) {
            onMediaSessionAction(MediaSessionAction.SEEK_BACKWARD);
        }
    }

    @VisibleForTesting
    public void onPlay(int actionSource) {
        // MediaSessionCompat calls this sometimes when `mMediaNotificationInfo`
        // is no longer available. It's unclear if it is a Support Library issue
        // or something that isn't properly cleaned up but given that the
        // crashes are rare and the fix is simple, null check was enough.
        if (mMediaNotificationInfo == null || !mMediaNotificationInfo.isPaused) return;

        mMediaNotificationInfo.listener.onPlay(actionSource);
    }

    @VisibleForTesting
    public void onPause(int actionSource) {
        // MediaSessionCompat calls this sometimes when `mMediaNotificationInfo`
        // is no longer available. It's unclear if it is a Support Library issue
        // or something that isn't properly cleaned up but given that the
        // crashes are rare and the fix is simple, null check was enough.
        if (mMediaNotificationInfo == null || mMediaNotificationInfo.isPaused) return;

        mMediaNotificationInfo.listener.onPause(actionSource);
    }

    @VisibleForTesting
    public void onStop(int actionSource) {
        // MediaSessionCompat calls this sometimes when `mMediaNotificationInfo`
        // is no longer available. It's unclear if it is a Support Library issue
        // or something that isn't properly cleaned up but given that the
        // crashes are rare and the fix is simple, null check was enough.
        if (mMediaNotificationInfo == null) return;
        mMediaNotificationInfo.listener.onStop(actionSource);
    }

    @VisibleForTesting
    public void onMediaSessionAction(int action) {
        // MediaSessionCompat calls this sometimes when `mMediaNotificationInfo`
        // is no longer available. It's unclear if it is a Support Library issue
        // or something that isn't properly cleaned up but given that the
        // crashes are rare and the fix is simple, null check was enough.
        if (mMediaNotificationInfo == null) return;
        mMediaNotificationInfo.listener.onMediaSessionAction(action);
    }

    @VisibleForTesting
    void onMediaSessionSeekTo(long pos) {
        // MediaSessionCompat calls this sometimes when `mMediaNotificationInfo`
        // is no longer available. It's unclear if it is a Support Library issue
        // or something that isn't properly cleaned up but given that the
        // crashes are rare and the fix is simple, null check was enough.
        if (mMediaNotificationInfo == null) return;
        mMediaNotificationInfo.listener.onMediaSessionSeekTo(pos);
    }

    @VisibleForTesting
    public void showNotification(MediaNotificationInfo mediaNotificationInfo) {
        if (shouldIgnoreMediaNotificationInfo(mMediaNotificationInfo, mediaNotificationInfo)) {
            return;
        }

        updateTimeOfLastPause(mediaNotificationInfo.isPaused);

        MediaNotificationInfo oldInfo = mMediaNotificationInfo;
        mMediaNotificationInfo = mediaNotificationInfo;

        if (MediaFeatureList.sOptimizeMediaNotificationUpdatesAndroid.isEnabled()
                && tryUpdatePositionOnly(oldInfo, mediaNotificationInfo)) {
            return;
        }

        if (!mDelegate.useForegroundService()) {
            // Mirror the service path below: don't show a notification for media that starts out
            // paused. Once shown, keep updating it so pausing makes it dismissible.
            if (!mServicelessNotificationShown && mediaNotificationInfo.isPaused) return;
            updateNotification(/* shouldLogNotification= */ !mServicelessNotificationShown);
            return;
        }

        if (mService == null && mediaNotificationInfo.isPaused) return;

        if (mService == null) {
            updateMediaSession();
            updateNotificationBuilder();
            // If a foreground service is already running for another tab, reuse it instead
            // of starting a new one. Android only permits one active FGS instance of this
            // class, and starting another from the background would crash on Android S+.
            Service sharedService = MediaNotificationManager.getService(getMediaTypeId());
            if (sharedService != null) {
                mService = sharedService;
                // Reusing an existing service means this notification is newly shown for this
                // controller. Record UMA metrics for the show event.
                if (shouldBeForeground() && !mIsForeground) {
                    promote(/* shouldLogNotification= */ true);
                } else {
                    updateNotification(/* shouldLogNotification= */ true);
                }
            } else {
                // This is not allowed from the background, and there is no workaround on S+. If it
                // fails, `mService` will remain null for us to try again later.
                try {
                    // Do not set an action on this intent: processIntent() and
                    // ListenerServiceImpl.onStartCommand() rely on a null action to distinguish a
                    // startForegroundService() launch from a notification action PendingIntent.
                    Intent intent = assertNonNull(mDelegate.createServiceIntent());
                    intent.putExtra(EXTRA_NOTIFICATION_ID, mediaNotificationInfo.id);
                    ForegroundServiceUtils.getInstance().startForegroundService(intent);
                } catch (RuntimeException e) {
                    Log.e(TAG, "Failed to start foreground service", e);
                }
            }
        } else {
            // The service is already running for this controller. This is just an update to
            // an existing notification, so do not record the UMA show event again.
            if (shouldBeForeground() && !mIsForeground) {
                promote(/* shouldLogNotification= */ false);
            } else {
                updateNotification(/* shouldLogNotification= */ false);
            }
        }
    }

    /**
     * Fast path for position-only updates on an already-displayed notification whose foreground
     * state is unchanged: skips Notification/PendingIntent rebuilds and notify()/startForeground().
     */
    @RequiresNonNull("mMediaNotificationInfo")
    private boolean tryUpdatePositionOnly(
            @Nullable MediaNotificationInfo oldInfo, MediaNotificationInfo newInfo) {
        boolean useForegroundService = mDelegate.useForegroundService();
        boolean isNotificationShown =
                useForegroundService
                        ? (mService != null && mIsForeground == shouldBeForeground())
                        : mServicelessNotificationShown;
        if (oldInfo == null
                || mMediaSession == null
                || !newInfo.supportsPlayPause()
                || !isNotificationShown
                || !newInfo.equalsExceptPosition(oldInfo)) {
            return false;
        }

        boolean durationChanged =
                (oldInfo.mediaPosition == null) != (newInfo.mediaPosition == null)
                        || (oldInfo.mediaPosition != null
                                && newInfo.mediaPosition != null
                                && oldInfo.mediaPosition.getDuration()
                                        != newInfo.mediaPosition.getDuration());
        if (!newInfo.isPrivate && durationChanged) {
            mMediaSession.setMetadata(createMetadata());
        }
        mMediaSession.setPlaybackState(createPlaybackState());
        return true;
    }

    boolean shouldIgnoreMediaNotificationInfo(MediaNotificationInfo newInfo) {
        MediaNotificationInfo latestInfo =
                mThrottler.mLastPendingInfo != null
                        ? mThrottler.mLastPendingInfo
                        : mMediaNotificationInfo;
        return shouldIgnoreMediaNotificationInfo(latestInfo, newInfo);
    }

    boolean willShowNotificationImmediately() {
        return mThrottler.mThrottleTask == null && mPendingIntentActionSwipe != null;
    }

    private static boolean shouldIgnoreMediaNotificationInfo(
            @Nullable MediaNotificationInfo oldInfo, MediaNotificationInfo newInfo) {
        // If this is a web MediaSession notification, but we haven't yet gotten actions, then we
        // shouldn't display the notification.
        if (newInfo.mediaSessionActions != null && newInfo.mediaSessionActions.isEmpty()) {
            return true;
        }

        return newInfo.equals(oldInfo)
                || (newInfo.isPaused
                        && oldInfo != null
                        && newInfo.instanceId != oldInfo.instanceId);
    }

    public void clearNotification() {
        mThrottler.clearPendingNotifications();
        if (mMediaNotificationInfo != null) {
            BaseNotificationManagerProxyFactory.create().cancel(mMediaNotificationInfo.id);
            mMediaNotificationInfo = null;
        }
        mTimeOfLastPauseMs = -1;

        if (mMediaSession != null) {
            mMediaSession.setCallback(null);
            mMediaSession.setActive(false);
            mMediaSession.release();
            mMediaSession = null;
        }
        stopListenerService();
        unregisterActionReceiver();
        mServicelessNotificationShown = false;
        mNotificationBuilder = null;
    }

    private void updateTimeOfLastPause(boolean isPaused) {
        if (isPaused) {
            if (mTimeOfLastPauseMs < 0) {
                mTimeOfLastPauseMs = TimeUtils.elapsedRealtimeMillis();
            }
        } else {
            mTimeOfLastPauseMs = -1;
        }
    }

    /**
     * In service-less mode, registers the (non-exported) receiver that the notification's action
     * {@link PendingIntent}s deliver to. No-op if already registered.
     */
    private void registerActionReceiverIfNeeded() {
        if (mActionReceiver != null) return;

        mActionReceiver =
                new BroadcastReceiver() {
                    @Override
                    public void onReceive(Context context, Intent intent) {
                        String action = intent == null ? null : intent.getAction();
                        if (action == null) return;
                        // Every live service-less controller receives every action broadcast;
                        // only handle the ones addressed to this controller's notification.
                        if (intent.getIntExtra(EXTRA_NOTIFICATION_ID, -1)
                                != mDelegate.getNotificationId()) {
                            return;
                        }
                        processAction(action);
                    }
                };
        IntentFilter filter = new IntentFilter();
        filter.addAction(ACTION_PLAY);
        filter.addAction(ACTION_PAUSE);
        filter.addAction(ACTION_STOP);
        filter.addAction(ACTION_SWIPE);
        filter.addAction(ACTION_CANCEL);
        filter.addAction(ACTION_PREVIOUS_TRACK);
        filter.addAction(ACTION_NEXT_TRACK);
        filter.addAction(ACTION_SEEK_FORWARD);
        filter.addAction(ACTION_SEEK_BACKWARD);
        ContextUtils.registerNonExportedBroadcastReceiver(getContext(), mActionReceiver, filter);
    }

    private void unregisterActionReceiver() {
        if (mActionReceiver == null) return;
        getContext().unregisterReceiver(mActionReceiver);
        mActionReceiver = null;
    }

    public void queueNotification(MediaNotificationInfo mediaNotificationInfo) {
        // Record pause timestamp immediately at the time the pause event is received,
        // preventing the timestamp from being delayed by Throttler (up to 500ms).
        updateTimeOfLastPause(mediaNotificationInfo.isPaused);
        mThrottler.queueNotification(mediaNotificationInfo);
    }

    /**
     * Hides the notification for {@code instanceId} and cancels any pending throttled update or
     * initialization tasks owned by it.
     *
     * @return True if the controller was cleared and may be removed by the manager; false if
     *     another instance still owns the active or pending notification.
     */
    public boolean hideNotification(int instanceId) {
        MediaNotificationInfo pendingInfo = mThrottler.mLastPendingInfo;

        // Another tab owns the pending notification: keep it queued, unless the closing tab is
        // currently shown and needs to hand off (or clear if the pending tab is already paused).
        if (pendingInfo != null && pendingInfo.instanceId != instanceId) {
            if (mMediaNotificationInfo != null && mMediaNotificationInfo.instanceId == instanceId) {
                if (pendingInfo.isPaused) {
                    clearNotification();
                    return true;
                }
                mThrottler.clearPendingNotifications();
                queueNotification(pendingInfo);
            }
            return false;
        }

        // If pendingInfo is non-null here, it belongs to instanceId. When another tab owns the
        // shown notification, drop instanceId's queued replacement and re-sync the pause timestamp
        // without clearing the shown notification.
        if (mMediaNotificationInfo != null && mMediaNotificationInfo.instanceId != instanceId) {
            if (pendingInfo != null) {
                mThrottler.mLastPendingInfo = null;
                updateTimeOfLastPause(mMediaNotificationInfo.isPaused);
            }
            return false;
        }

        clearNotification();
        return true;
    }

    /** Schedules the `mPendingIntentActionSwipe` construction if needed. */
    @VisibleForTesting
    public void schedulePendingIntentConstructionIfNeeded() {
        if (mPendingIntentInitializer == null) {
            return;
        }
        mPendingIntentInitializer.schedulePendingIntentConstructionIfNeeded();
    }

    @VisibleForTesting
    public void stopListenerService() {
        if (mService == null) return;

        if (MediaNotificationManager.isServiceNeeded(
                getMediaTypeId(), mDelegate.getNotificationId())) {
            if (mIsForeground) {
                ForegroundServiceUtils.getInstance()
                        .stopForeground(mService, Service.STOP_FOREGROUND_REMOVE);
                // Clear mIsForeground before handleFallbackOnStop() so
                // tryFallbackPromotion() -> oldController.demote() is a no-op and does not
                // call stopForeground(STOP_FOREGROUND_DETACH) or re-post the notification via
                // updateNotification().
                mIsForeground = false;
                MediaNotificationManager.handleFallbackOnStop(
                        getMediaTypeId(), mDelegate.getNotificationId());
            }
            mService = null;
            return;
        }

        ForegroundServiceUtils.getInstance()
                .stopForeground(mService, Service.STOP_FOREGROUND_REMOVE);
        mService.stopSelf();
        mService = null;
        mIsForeground = false;
        MediaNotificationManager.onServiceDestroyed(getMediaTypeId());
    }

    @VisibleForTesting
    public MediaMetadataCompat createMetadata() {
        assumeNonNull(mMediaNotificationInfo);
        // Can't return null as {@link MediaSessionCompat#setMetadata()} will crash in some versions
        // of the Android compat library.
        MediaMetadataCompat.Builder metadataBuilder = new MediaMetadataCompat.Builder();
        if (mMediaNotificationInfo.isPrivate) return metadataBuilder.build();

        metadataBuilder.putString(
                MediaMetadataCompat.METADATA_KEY_TITLE, getSafeNotificationTitle());
        metadataBuilder.putString(
                MediaMetadataCompat.METADATA_KEY_ARTIST, mMediaNotificationInfo.origin);

        if (!TextUtils.isEmpty(mMediaNotificationInfo.metadata.getArtist())) {
            metadataBuilder.putString(
                    MediaMetadataCompat.METADATA_KEY_ARTIST,
                    mMediaNotificationInfo.metadata.getArtist());
        }
        if (!TextUtils.isEmpty(mMediaNotificationInfo.metadata.getAlbum())) {
            metadataBuilder.putString(
                    MediaMetadataCompat.METADATA_KEY_ALBUM,
                    mMediaNotificationInfo.metadata.getAlbum());
        }
        if (mMediaNotificationInfo.mediaSessionImage != null) {
            metadataBuilder.putBitmap(
                    MediaMetadataCompat.METADATA_KEY_ALBUM_ART,
                    mMediaNotificationInfo.mediaSessionImage);
        }
        if (mMediaNotificationInfo.mediaPosition != null) {
            metadataBuilder.putLong(
                    MediaMetadataCompat.METADATA_KEY_DURATION,
                    mMediaNotificationInfo.mediaPosition.getDuration());
        }

        return metadataBuilder.build();
    }

    @VisibleForTesting
    public boolean updateNotification(boolean shouldLogNotification) {
        if (mMediaNotificationInfo == null) return false;
        boolean useForegroundService = mDelegate.useForegroundService();
        if (useForegroundService && mService == null) return false;

        updateMediaSession();
        updateNotificationBuilder();
        if (!useForegroundService) registerActionReceiverIfNeeded();

        NotificationWrapper notification = mNotificationBuilder.buildNotificationWrapper();

        boolean success = false;
        if (mIsForeground && useForegroundService) {
            // promoteInternal() calls startForeground() synchronously. Only enqueue an async
            // notify() if a prior notify() (e.g. from demote()) is still in flight, so the
            // promoted notification runs last and wins once the async queue drains.
            boolean hasPendingNotify = mPendingNotifyCount > 0;
            success = promoteInternal(notification);
            if (success && hasPendingNotify) {
                notifyNotificationManager(notification);
            }
        } else {
            notifyNotificationManager(notification);
            success = true;
        }
        if (!useForegroundService) mServicelessNotificationShown = true;
        if (shouldLogNotification) {
            mDelegate.logNotificationShown(notification);
        }
        return success;
    }

    @VisibleForTesting
    @EnsuresNonNull("mNotificationBuilder")
    public void updateNotificationBuilder() {
        assert (mMediaNotificationInfo != null);

        mNotificationBuilder = mDelegate.createNotificationWrapperBuilder();
        setMediaStyleLayoutForNotificationBuilder(mNotificationBuilder);

        mNotificationBuilder.setShowWhen(false);
        if (mMediaNotificationInfo.notificationSmallIconBitmap != null
                && !mMediaNotificationInfo.isPrivate) {
            mNotificationBuilder.setSmallIcon(
                    Icon.createWithBitmap(mMediaNotificationInfo.notificationSmallIconBitmap));
        } else {
            mNotificationBuilder.setSmallIcon(mMediaNotificationInfo.notificationSmallIcon);
        }
        mNotificationBuilder.setAutoCancel(false);
        mNotificationBuilder.setLocalOnly(true);
        // Do not group notifications when multiple media notifications are enabled.
        // Otherwise, Android SystemUI will group them and the media carousel may
        // only show a single card for the group instead of individual cards for each tab.
        if (MediaNotificationManager.isMultipleMediaNotificationsEnabled()) {
            mNotificationBuilder.setGroup(Integer.toString(mMediaNotificationInfo.id));
        } else {
            mNotificationBuilder.setGroup(mDelegate.getNotificationGroupName());
            mNotificationBuilder.setGroupSummary(true);
        }

        if (mMediaNotificationInfo.supportsSwipeAway()) {
            mNotificationBuilder.setOngoing(!mMediaNotificationInfo.isPaused);
            assert (mPendingIntentActionSwipe != null);
            mNotificationBuilder.setDeleteIntent(mPendingIntentActionSwipe);
        }

        // The intent will currently only be null when using a custom tab.
        // TODO(avayvod) work out what we should do in this case. See https://crbug.com/585395.
        if (mMediaNotificationInfo.contentIntent != null) {
            mNotificationBuilder.setContentIntent(
                    PendingIntentProvider.getActivity(
                            getContext(),
                            mMediaNotificationInfo.instanceId,
                            mMediaNotificationInfo.contentIntent,
                            PendingIntent.FLAG_UPDATE_CURRENT
                                    | IntentUtils.getPendingIntentMutabilityFlag(false)));
            // Set FLAG_UPDATE_CURRENT so that the intent extras is updated, otherwise the
            // intent extras will stay the same for the same tab.
        }

        mNotificationBuilder.setVisibility(
                mMediaNotificationInfo.isPrivate
                        ? NotificationCompat.VISIBILITY_PRIVATE
                        : NotificationCompat.VISIBILITY_PUBLIC);
    }

    @VisibleForTesting
    @RequiresNonNull("mMediaNotificationInfo")
    public void updateMediaSession() {
        if (!mMediaNotificationInfo.supportsPlayPause()) return;

        if (mMediaSession == null) mMediaSession = createMediaSession();

        activateAndroidMediaSession(mMediaNotificationInfo.instanceId);

        mDelegate.onMediaSessionUpdated(mMediaSession);

        mMediaSession.setMetadata(createMetadata());

        mMediaSession.setPlaybackState(createPlaybackState());
    }

    @VisibleForTesting
    @RequiresNonNull("mMediaNotificationInfo")
    public PlaybackStateCompat createPlaybackState() {
        PlaybackStateCompat.Builder playbackStateBuilder =
                new PlaybackStateCompat.Builder().setActions(computeMediaSessionActions());

        int state =
                mMediaNotificationInfo.isPaused
                        ? PlaybackStateCompat.STATE_PAUSED
                        : PlaybackStateCompat.STATE_PLAYING;

        if (mMediaNotificationInfo.mediaPosition != null) {
            playbackStateBuilder.setState(
                    state,
                    mMediaNotificationInfo.mediaPosition.getPosition(),
                    mMediaNotificationInfo.mediaPosition.getPlaybackRate(),
                    mMediaNotificationInfo.mediaPosition.getLastUpdatedTime());
        } else {
            playbackStateBuilder.setState(
                    state, PlaybackStateCompat.PLAYBACK_POSITION_UNKNOWN, 1.0f);
        }

        return playbackStateBuilder.build();
    }

    private long computeMediaSessionActions() {
        assert mMediaNotificationInfo != null;

        long actions = PlaybackStateCompat.ACTION_PLAY | PlaybackStateCompat.ACTION_PAUSE;

        Set<Integer> availableActions = mMediaNotificationInfo.mediaSessionActions;
        if (availableActions != null) {
            if (availableActions.contains(MediaSessionAction.PREVIOUS_TRACK)) {
                actions |= PlaybackStateCompat.ACTION_SKIP_TO_PREVIOUS;
            }
            if (availableActions.contains(MediaSessionAction.NEXT_TRACK)) {
                actions |= PlaybackStateCompat.ACTION_SKIP_TO_NEXT;
            }
            if (availableActions.contains(MediaSessionAction.SEEK_FORWARD)) {
                actions |= PlaybackStateCompat.ACTION_FAST_FORWARD;
            }
            if (availableActions.contains(MediaSessionAction.SEEK_BACKWARD)) {
                actions |= PlaybackStateCompat.ACTION_REWIND;
            }
            if (availableActions.contains(MediaSessionAction.SEEK_TO)) {
                actions |= PlaybackStateCompat.ACTION_SEEK_TO;
            }
        }
        return actions;
    }

    private MediaSessionCompat createMediaSession() {
        MediaSessionCompat mediaSession =
                new MediaSessionCompat(getContext(), mDelegate.getAppName());
        mediaSession.setCallback(mMediaSessionCallback);
        mediaSession.setActive(true);
        return mediaSession;
    }

    /**
     * Activates the media session.
     * @param instanceId the instance of the notification to activate. If it doesn't match the
     *         active notification, this method will no-op.
     */
    public void activateAndroidMediaSession(int instanceId) {
        if (mMediaNotificationInfo == null) return;
        if (mMediaNotificationInfo.instanceId != instanceId) return;
        if (!mMediaNotificationInfo.supportsPlayPause() || mMediaNotificationInfo.isPaused) return;
        if (mMediaSession == null) return;
        mMediaSession.setActive(true);
    }

    @RequiresNonNull("mMediaNotificationInfo")
    private void setMediaStyleLayoutForNotificationBuilder(NotificationWrapperBuilder builder) {
        setMediaStyleNotificationText(builder);
        if (!mMediaNotificationInfo.supportsPlayPause()) {
            // Non-playback (Cast) notification will not use MediaStyle, so not
            // setting the large icon is fine.
            builder.setLargeIcon(null);
            // Notifications in incognito shouldn't show an icon to avoid leaking information.
        } else if (mMediaNotificationInfo.notificationLargeIcon != null
                && !mMediaNotificationInfo.isPrivate) {
            builder.setLargeIcon(mMediaNotificationInfo.notificationLargeIcon);
        }
        addNotificationButtons(builder);
    }

    @RequiresNonNull("mMediaNotificationInfo")
    private void addNotificationButtons(NotificationWrapperBuilder builder) {
        Set<Integer> actions = new HashSet<>();

        // TODO(cchen): The action icons added below are resources of this component. In
        // embedders whose resources live in the shared-library resource space (WebView), the
        // system UI cannot resolve them against the host app's package. On Android 13+ this is
        // masked because the system media controls derive their buttons from the PlaybackState
        // instead, but on older releases the shade renders these action views directly and
        // would fail. For service-less mode (see Delegate#useForegroundService()), convert the
        // action icons to bitmap-backed icons in a follow-up.

        // TODO(zqzhang): handle other actions when play/pause is not supported? See
        // https://crbug.com/667500
        if (mMediaNotificationInfo.supportsPlayPause()) {
            if (mMediaNotificationInfo.mediaSessionActions != null) {
                actions.addAll(mMediaNotificationInfo.mediaSessionActions);
            }
            if (mMediaNotificationInfo.isPaused) {
                actions.remove(MediaSessionAction.PAUSE);
                actions.add(MediaSessionAction.PLAY);
            } else {
                actions.remove(MediaSessionAction.PLAY);
                actions.add(MediaSessionAction.PAUSE);
            }
        }

        if (mMediaNotificationInfo.supportsStop()) {
            actions.add(MediaSessionAction.STOP);
        } else {
            actions.remove(MediaSessionAction.STOP);
        }

        List<Integer> bigViewActions = computeBigViewActions(actions);

        for (int action : bigViewActions) {
            MediaButtonInfo buttonInfo = mActionToButtonInfo.get(action);
            assumeNonNull(buttonInfo);
            builder.addAction(
                    buttonInfo.iconResId,
                    getContext().getString(buttonInfo.descriptionResId),
                    createPendingIntent(buttonInfo.intentString),
                    buttonInfo.buttonId);
        }

        // Only apply MediaStyle when NotificationInfo supports play/pause.
        if (mMediaNotificationInfo.supportsPlayPause()) {
            assert mMediaSession != null;
            builder.setMediaStyle(mMediaSession, computeCompactViewActionIndices(bigViewActions));
        }
    }

    @RequiresNonNull("mMediaNotificationInfo")
    private void setMediaStyleNotificationText(NotificationWrapperBuilder builder) {
        if (mMediaNotificationInfo.isPrivate) {
            // Notifications in incognito shouldn't show what is playing to avoid leaking
            // information.
            builder.setContentTitle(getContext().getString(R.string.media_notification_incognito));
            builder.setSubText(getContext().getString(R.string.notification_incognito_tab));
            return;
        }

        builder.setContentTitle(getSafeNotificationTitle());
        String artistAndAlbumText = getArtistAndAlbumText(mMediaNotificationInfo.metadata);
        builder.setContentText(artistAndAlbumText);
        builder.setSubText(mMediaNotificationInfo.origin);
    }

    private static String getArtistAndAlbumText(MediaMetadata metadata) {
        String artist = (metadata.getArtist() == null) ? "" : metadata.getArtist();
        String album = (metadata.getAlbum() == null) ? "" : metadata.getAlbum();
        if (artist.isEmpty() || album.isEmpty()) {
            return artist + album;
        }
        return artist + " - " + album;
    }

    /**
     * Compute the actions to be shown in BigView media notification.
     *
     * The method assumes PLAY and PAUSE cannot coexist.
     */
    private static List<Integer> computeBigViewActions(Set<Integer> actions) {
        // PLAY and PAUSE cannot coexist.
        assert !actions.contains(MediaSessionAction.PLAY)
                || !actions.contains(MediaSessionAction.PAUSE);

        int[] actionByOrder = {
            MediaSessionAction.PREVIOUS_TRACK,
            MediaSessionAction.SEEK_BACKWARD,
            MediaSessionAction.PLAY,
            MediaSessionAction.PAUSE,
            MediaSessionAction.SEEK_FORWARD,
            MediaSessionAction.NEXT_TRACK,
            MediaSessionAction.STOP,
        };

        // Sort the actions based on the expected ordering in the UI.
        List<Integer> sortedActions = new ArrayList<>();
        for (int action : actionByOrder) {
            if (actions.contains(action)) sortedActions.add(action);
            // Actions are not prioritized ,so when total actions are more then
            // {@link BIG_VIEW_ACTIONS_COUNT} ACTION_STOP will be dropped per the decided order.
            if (sortedActions.size() == BIG_VIEW_ACTIONS_COUNT) break;
        }

        return sortedActions;
    }

    /**
     * Compute the actions to be shown in CompactView media notification.
     *
     * The method assumes PLAY and PAUSE cannot coexist. This method also assumes that it is only
     * called when at least play or pause is supported.
     *
     * Actions in pairs are preferred if there are more actions than |COMPACT_VIEW_ACTIONS_COUNT|.
     */
    @VisibleForTesting
    static int[] computeCompactViewActionIndices(List<Integer> actions) {
        // PLAY and PAUSE cannot coexist.
        assert !actions.contains(MediaSessionAction.PLAY)
                || !actions.contains(MediaSessionAction.PAUSE);

        if (actions.size() <= COMPACT_VIEW_ACTIONS_COUNT) {
            // If the number of actions is less than |COMPACT_VIEW_ACTIONS_COUNT|, just return an
            // array of 0, 1, ..., |actions.size()|-1.
            int[] actionsArray = new int[actions.size()];
            for (int i = 0; i < actions.size(); ++i) actionsArray[i] = i;
            return actionsArray;
        }

        // The rest of this method is broken if |COMPACT_VIEW_ACTIONS_COUNT| changes from 3.
        assert COMPACT_VIEW_ACTIONS_COUNT == 3;

        // If we have both PREVIOUS_TRACK and NEXT_TRACK, then show those with PLAY or PAUSE in the
        // middle.
        if (actions.contains(MediaSessionAction.PREVIOUS_TRACK)
                && actions.contains(MediaSessionAction.NEXT_TRACK)) {
            int[] actionsArray = new int[COMPACT_VIEW_ACTIONS_COUNT];
            actionsArray[0] = actions.indexOf(MediaSessionAction.PREVIOUS_TRACK);
            if (actions.contains(MediaSessionAction.PLAY)) {
                actionsArray[1] = actions.indexOf(MediaSessionAction.PLAY);
            } else {
                actionsArray[1] = actions.indexOf(MediaSessionAction.PAUSE);
            }
            actionsArray[2] = actions.indexOf(MediaSessionAction.NEXT_TRACK);
            return actionsArray;
        }

        // If we have both SEEK_FORWARD and SEEK_BACKWARD, then show those with PLAY or PAUSE in the
        // middle.
        if (actions.contains(MediaSessionAction.SEEK_BACKWARD)
                && actions.contains(MediaSessionAction.SEEK_FORWARD)) {
            int[] actionsArray = new int[COMPACT_VIEW_ACTIONS_COUNT];
            actionsArray[0] = actions.indexOf(MediaSessionAction.SEEK_BACKWARD);
            if (actions.contains(MediaSessionAction.PLAY)) {
                actionsArray[1] = actions.indexOf(MediaSessionAction.PLAY);
            } else {
                actionsArray[1] = actions.indexOf(MediaSessionAction.PAUSE);
            }
            actionsArray[2] = actions.indexOf(MediaSessionAction.SEEK_FORWARD);
            return actionsArray;
        }

        // Only show STOP with PLAY and not with PAUSE.
        List<Integer> compactActions = new ArrayList<>();
        if (actions.contains(MediaSessionAction.PAUSE)) {
            compactActions.add(actions.indexOf(MediaSessionAction.PAUSE));
        } else {
            compactActions.add(actions.indexOf(MediaSessionAction.PLAY));
            if (actions.contains(MediaSessionAction.STOP)) {
                compactActions.add(actions.indexOf(MediaSessionAction.STOP));
            }
        }

        return CollectionUtil.integerCollectionToIntArray(compactActions);
    }

    public boolean isPaused() {
        return mMediaNotificationInfo == null || mMediaNotificationInfo.isPaused;
    }

    public @MediaTypeId int getMediaTypeId() {
        return mDelegate.getMediaTypeId();
    }

    /**
     * Internal helper to detach FGS status and update state without re-entering
     * updateNotification().
     */
    private void demoteInternal() {
        if (mService == null) return;
        ForegroundServiceUtils.getInstance()
                .stopForeground(mService, Service.STOP_FOREGROUND_DETACH);
        mIsForeground = false;
    }

    /** Internal helper to start FGS and update state using a pre-built notification wrapper. */
    private boolean promoteInternal(NotificationWrapper notification) {
        if (mService == null || mMediaNotificationInfo == null) return false;
        if (notification == null || notification.getNotification() == null) return false;

        try {
            ForegroundServiceUtils.getInstance()
                    .startForeground(
                            mService,
                            mMediaNotificationInfo.id,
                            notification.getNotification(),
                            ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK);
            mIsForeground = true;
            return true;
        } catch (RuntimeException e) {
            // Android S+ background execution restrictions or OEM-specific rules may throw an
            // exception if trying to start a foreground service from the background. Fall back to
            // showing a normal background notification so media controls remain visible.
            mIsForeground = false;
            notifyNotificationManager(notification);
            return false;
        }
    }

    /**
     * Posts the notification via {@link BaseNotificationManagerProxy} and tracks in-flight calls.
     * This should be the only way {@code notify()} is called in this class to avoid a stale {@link
     * #mPendingNotifyCount}.
     */
    private void notifyNotificationManager(NotificationWrapper notification) {
        ThreadUtils.assertOnUiThread();
        mPendingNotifyCount++;
        BaseNotificationManagerProxy manager = BaseNotificationManagerProxyFactory.create();
        manager.notify(notification, () -> mPendingNotifyCount--);
    }

    /**
     * Promotes this controller's notification to own the Foreground Service (FGS). This transitions
     * the shared service to the foreground and displays this notification as the active,
     * non-swipeable FGS notification to protect playback.
     */
    public boolean promote() {
        return promote(false);
    }

    public boolean promote(boolean shouldLogNotification) {
        if (mService == null || mMediaNotificationInfo == null) return false;
        if (mIsForeground) return true;

        mIsForeground = true;
        boolean success = updateNotification(shouldLogNotification);
        if (!success) {
            mIsForeground = false;
        }
        return success;
    }

    private boolean detachForegroundService() {
        if (!mIsForeground) return false;
        mIsForeground = false;
        if (mService == null) return false;

        demoteInternal();
        return true;
    }

    /**
     * Detaches the controller from the Foreground Service without re-posting the notification, used
     * when the caller immediately queues an updated notification.
     */
    void demoteWithoutNotify() {
        detachForegroundService();
    }

    /**
     * Demotes this controller's notification from the Foreground Service (FGS). This detaches the
     * notification from the shared foreground service, making it a normal background notification
     * that the user can swipe away or cancel.
     */
    public void demote() {
        if (!detachForegroundService()) return;
        updateNotification(/* shouldLogNotification= */ false);
    }

    public boolean isForeground() {
        return mIsForeground;
    }

    /**
     * Checks if this controller's notification should be attached to the Foreground Service (FGS).
     *
     * <p>A notification should be in the foreground if:
     *
     * <ul>
     *   <li>It has active notification info, AND
     *   <li>It is not paused (unless it is non-swipeable, in which case it remains in FGS even when
     *       paused), AND
     *   <li>It is the active notification for its media type (or multiple notifications are
     *       disabled).
     * </ul>
     *
     * @return True if the notification should be in the foreground, false otherwise.
     */
    private boolean shouldBeForeground() {
        if (mMediaNotificationInfo == null) {
            return false;
        }
        if (mMediaNotificationInfo.supportsSwipeAway() && mMediaNotificationInfo.isPaused) {
            return false;
        }
        if (!MediaNotificationManager.isMultipleMediaNotificationsEnabled()) {
            return true;
        }
        return MediaNotificationManager.isNotificationActive(mDelegate.getNotificationId());
    }

    public void setIsForegroundForTesting(boolean isForeground) {
        mIsForeground = isForeground;
    }

    private static Context getContext() {
        return ContextUtils.getApplicationContext();
    }

    // Return a non-blank string for use as the notification title, to avoid issues on some
    // versions of Android.
    @RequiresNonNull("mMediaNotificationInfo")
    private String getSafeNotificationTitle() {
        String title = mMediaNotificationInfo.metadata.getTitle();
        if (title != null && title.trim().length() > 0) {
            return title;
        }
        return getContext().getPackageName();
    }
}
