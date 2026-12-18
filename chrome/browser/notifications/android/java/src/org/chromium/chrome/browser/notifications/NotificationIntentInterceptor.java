// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.notifications;

import static org.chromium.build.NullUtil.assertNonNull;

import android.app.Activity;
import android.app.Notification;
import android.app.PendingIntent;
import android.app.RemoteInput;
import android.app.assist.AssistContent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.os.Build;
import android.os.Bundle;
import android.view.MotionEvent;

import androidx.annotation.IntDef;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.Log;
import org.chromium.base.TimeUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.base.SplitCompatIntentService;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.components.browser_ui.notifications.NotificationMetadata;
import org.chromium.components.browser_ui.notifications.PendingIntentProvider;
import org.chromium.ui.widget.Toast;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/**
 * Class to intercept {@link PendingIntent}s from notifications, including {@link
 * Notification#contentIntent}, {@link Notification.Action#actionIntent} and {@link
 * Notification#deleteIntent} with broadcast receivers.
 */
@NullMarked
public class NotificationIntentInterceptor {
    private static final String TAG = "IntentInterceptor";
    private static final String EXTRA_PENDING_INTENT =
            "notifications.NotificationIntentInterceptor.EXTRA_PENDING_INTENT";
    private static final String EXTRA_INTENT_TYPE =
            "notifications.NotificationIntentInterceptor.EXTRA_INTENT_TYPE";
    private static final String EXTRA_NOTIFICATION_TYPE =
            "notifications.NotificationIntentInterceptor.EXTRA_NOTIFICATION_TYPE";
    private static final String EXTRA_ACTION_TYPE =
            "notifications.NotificationIntentInterceptor.EXTRA_ACTION_TYPE";
    private static final String EXTRA_CREATE_TIME =
            "notifications.NotificationIntentInterceptor.EXTRA_CREATE_TIME";
    public static final String INTENT_ACTION =
            "notifications.NotificationIntentInterceptor.INTENT_ACTION";
    public static final long INVALID_CREATE_TIME = -1;

    /** Enum that defines type of notification intent. */
    @IntDef({
        IntentType.UNKNOWN,
        IntentType.CONTENT_INTENT,
        IntentType.ACTION_INTENT,
        IntentType.DELETE_INTENT
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface IntentType {
        int UNKNOWN = -1;
        int CONTENT_INTENT = 0;
        int ACTION_INTENT = 1;
        int DELETE_INTENT = 2;

        int NUM_ENTRIES = 3;
    }

    /**
     * Receives the event when the user dismisses notification. {@link Notification#deleteIntent}
     * will be delivered to this broadcast receiver. Starting from Android S, the click events and
     * action click events must be handled by activity. Starting from Android Q, the dismiss event
     * can't be handled by {@link TrampolineActivity} due to background activity start restriction.
     */
    public static final class Receiver extends BroadcastReceiver {
        @Override
        public void onReceive(Context context, Intent intent) {
            processIntent(intent);
        }
    }

    public static final class ServiceImpl extends SplitCompatIntentService.Impl {
        @Override
        protected void onHandleIntent(@Nullable Intent intent) {
            processIntent(assertNonNull(intent));
        }
    }

    private static boolean processIntent(Intent intent) {
        @IntentType int intentType = intent.getIntExtra(EXTRA_INTENT_TYPE, IntentType.UNKNOWN);
        @NotificationUmaTracker.SystemNotificationType
        int notificationType =
                intent.getIntExtra(
                        EXTRA_NOTIFICATION_TYPE,
                        NotificationUmaTracker.SystemNotificationType.UNKNOWN);

        long createTime = intent.getLongExtra(EXTRA_CREATE_TIME, INVALID_CREATE_TIME);

        switch (intentType) {
            case IntentType.UNKNOWN:
                break;
            case IntentType.CONTENT_INTENT:
                NotificationUmaTracker.getInstance()
                        .onNotificationContentClick(notificationType, createTime);
                break;
            case IntentType.DELETE_INTENT:
                NotificationUmaTracker.getInstance()
                        .onNotificationDismiss(notificationType, createTime);
                break;
            case IntentType.ACTION_INTENT:
                int actionType =
                        intent.getIntExtra(
                                EXTRA_ACTION_TYPE, NotificationUmaTracker.ActionType.UNKNOWN);
                NotificationUmaTracker.getInstance()
                        .onNotificationActionClick(actionType, notificationType, createTime);
                break;
        }
        return forwardPendingIntent(intent);
    }

    /**
     * A trampoline activity that handles logging metrics for click events and action click events.
     */
    public static class TrampolineActivity extends Activity {
        // These values are persisted to logs. Entries should not be renumbered and
        // numeric values should never be reused.
        @IntDef({TrampolineActivityEvent.CREATED, TrampolineActivityEvent.DESTROYED})
        @Retention(RetentionPolicy.SOURCE)
        private @interface TrampolineActivityEvent {
            int CREATED = 0;
            int DESTROYED = 1;
            int COUNT = 2;
        }

        private static void recordTrampolineActivityEvent(@TrampolineActivityEvent int event) {
            RecordHistogram.recordEnumeratedHistogram(
                    "Notifications.Android.TrampolineActivity",
                    event,
                    TrampolineActivityEvent.COUNT);
        }

        private long mCreateTime;

        @Override
        protected void onCreate(@Nullable Bundle savedInstanceState) {
            super.onCreate(savedInstanceState);
            mCreateTime = TimeUtils.elapsedRealtimeMillis();
            recordTrampolineActivityEvent(TrampolineActivityEvent.CREATED);

            if (Build.VERSION.SDK_INT < Build.VERSION_CODES.VANILLA_ICE_CREAM
                    || hasVisibleActivities()) {
                handleNotificationIntent();
                finish();
                return;
            }

            if (!ChromeFeatures.ForceTranslucentNotificationTrampoline.isEnabled()
                    && getApplicationContext().getApplicationInfo().targetSdkVersion
                            < Build.VERSION_CODES.VANILLA_ICE_CREAM) {
                handleNotificationIntent();
                finish();
                return;
            }

            // If there is already a trampoline activity, finish this instance so that the current
            // tracked activity will continue to be shown.
            if (!TrampolineActivityTracker.getInstance().tryTrackActivity(this)) {
                handleNotificationIntent();
                finish();
                return;
            }

            setContentView(R.layout.notification_trampoline);
            if (!handleNotificationIntent()) {
                TrampolineActivityTracker.getInstance().finishTrackedActivity();
            }
        }

        @Override
        protected void onDestroy() {
            long duration = TimeUtils.elapsedRealtimeMillis() - mCreateTime;
            RecordHistogram.recordTimesHistogram(
                    "Notifications.Android.TrampolineActivity.Duration", duration);
            recordTrampolineActivityEvent(TrampolineActivityEvent.DESTROYED);
            super.onDestroy();
        }

        @Override
        public boolean onTouchEvent(MotionEvent event) {
            if (event.getAction() == MotionEvent.ACTION_DOWN) {
                Toast.makeText(
                                this,
                                R.string.notification_trampoline_toast_message,
                                Toast.LENGTH_SHORT)
                        .show();
            }
            return super.onTouchEvent(event);
        }

        @Override
        public void onProvideAssistContent(AssistContent outContent) {
            super.onProvideAssistContent(outContent);
            IntentUtils.sanitizeAssistContentIntent(outContent);
        }

        private static boolean hasVisibleActivities() {
            for (Activity activity : ApplicationStatus.getRunningActivities()) {
                @ActivityState int state = ApplicationStatus.getStateForActivity(activity);
                if (state == ActivityState.RESUMED || state == ActivityState.PAUSED) return true;
            }
            return false;
        }

        private boolean handleNotificationIntent() {
            if (processIntent(getIntent())) {
                TrampolineActivityTracker.getInstance().onNotificationIntentStarted();
                return true;
            }
            return false;
        }
    }

    private NotificationIntentInterceptor() {}

    /**
     * Wraps the notification {@link PendingIntent} into another PendingIntent, to intercept clicks
     * and dismiss events for metrics purpose.
     *
     * @param intentType The type of the pending intent to intercept.
     * @param actionType Distinguishes actions for `ACTION_INTENT` {@link IntentType}, both for
     *     metrics recording purposes, as well as for ensuring that the wrapper {@link
     *     PendingIntent} will be unique.
     * @param metadata The metadata including notification id, tag, type, etc.
     * @param pendingIntentProvider Provides the {@link PendingIntent} to launch Chrome.
     */
    @SuppressWarnings("WrongConstant") // Triggers for |flags| on PendingIntent.getService().
    public static PendingIntent createInterceptPendingIntent(
            @IntentType int intentType,
            @NotificationUmaTracker.ActionType int actionType,
            NotificationMetadata metadata,
            @Nullable PendingIntentProvider pendingIntentProvider) {
        PendingIntent pendingIntent = null;
        int flags = IntentUtils.getPendingIntentMutabilityFlag(/* mutable= */ false);
        if (pendingIntentProvider != null) {
            pendingIntent = pendingIntentProvider.getPendingIntent();
            flags = pendingIntentProvider.getFlags();
        }
        // The delete intent, and "close incognito" content intent, need to be handled by broadcast
        // receiver from Q due to background activity start restriction.
        // TODO(crbug.com/527130820): Avoid hardcoding specific action types here. Instead,
        // add an explicit background action parameter to the notification builder layer.
        boolean shouldUseBroadcast =
                (intentType == IntentType.CONTENT_INTENT
                                && metadata.type
                                        == NotificationUmaTracker.SystemNotificationType
                                                .CLOSE_INCOGNITO)
                        || intentType == NotificationIntentInterceptor.IntentType.DELETE_INTENT
                        || actionType == NotificationUmaTracker.ActionType.PRE_UNSUBSCRIBE
                        || actionType == NotificationUmaTracker.ActionType.UNDO_UNSUBSCRIBE
                        || actionType
                                == NotificationUmaTracker.ActionType.COMMIT_UNSUBSCRIBE_IMPLICIT
                        || actionType
                                == NotificationUmaTracker.ActionType.COMMIT_UNSUBSCRIBE_EXPLICIT
                        || actionType
                                == NotificationUmaTracker.ActionType.SHOW_ORIGINAL_NOTIFICATION
                        || actionType == NotificationUmaTracker.ActionType.ALWAYS_ALLOW
                        || actionType == NotificationUmaTracker.ActionType.REPORT_AS_SAFE
                        || actionType
                                == NotificationUmaTracker.ActionType
                                        .REPORT_WARNED_NOTIFICATION_AS_SPAM
                        || actionType
                                == NotificationUmaTracker.ActionType
                                        .REPORT_UNWARNED_NOTIFICATION_AS_SPAM;

        boolean isDownloadAction =
                actionType == NotificationUmaTracker.ActionType.DOWNLOAD_PAUSE
                        || actionType == NotificationUmaTracker.ActionType.DOWNLOAD_RESUME
                        || actionType == NotificationUmaTracker.ActionType.DOWNLOAD_CANCEL
                        || actionType == NotificationUmaTracker.ActionType.DOWNLOAD_PAGE_PAUSE
                        || actionType == NotificationUmaTracker.ActionType.DOWNLOAD_PAGE_RESUME
                        || actionType == NotificationUmaTracker.ActionType.DOWNLOAD_PAGE_CANCEL;

        if (isDownloadAction && ChromeFeatureList.sNotificationTrampolineNoNewTask.isEnabled()) {
            shouldUseBroadcast = true;
        }

        Context applicationContext = ContextUtils.getApplicationContext();
        Intent intent = null;
        if (shouldUseBroadcast) {
            intent = new Intent(applicationContext, Receiver.class);
        } else {
            intent = new Intent(applicationContext, TrampolineActivity.class);
        }

        intent.setAction(INTENT_ACTION);
        intent.putExtra(EXTRA_PENDING_INTENT, pendingIntent);
        intent.putExtra(EXTRA_INTENT_TYPE, intentType);
        intent.putExtra(EXTRA_NOTIFICATION_TYPE, metadata.type);
        intent.putExtra(EXTRA_CREATE_TIME, System.currentTimeMillis());
        if (intentType == IntentType.ACTION_INTENT) {
            intent.putExtra(EXTRA_ACTION_TYPE, actionType);
        }

        // This flag ensures the TrampolineActivity won't trigger ChromeActivity's auto enter
        // picture-in-picture.
        if (!shouldUseBroadcast && Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            intent.addFlags(Intent.FLAG_ACTIVITY_NO_USER_ACTION);
        }

        // Required because we are starting an Activity from a non-Activity context.
        if (!shouldUseBroadcast) {
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        }

        // To preserve legacy behavior, FLAG_ACTIVITY_NEW_DOCUMENT and
        // FLAG_ACTIVITY_MULTIPLE_TASK are added to replicate the previous
        // documentLaunchMode="always" behavior.
        // TODO(crbug.com/445326737): remove once the experiment is fully rolled out.
        if (!shouldUseBroadcast
                && !ChromeFeatureList.sNotificationTrampolineNoNewTask.isEnabled()) {
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_DOCUMENT | Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        }

        // This flag ensures the broadcast is delivered with foreground priority to speed up the
        // broadcast delivery.
        if (shouldUseBroadcast) intent.addFlags(Intent.FLAG_RECEIVER_FOREGROUND);

        // Use request code and identifier to distinguish different PendingIntents on Android.
        int originalRequestCode =
                pendingIntentProvider != null ? pendingIntentProvider.getRequestCode() : 0;
        int requestCode = computeHashCode(metadata, intentType, actionType, originalRequestCode);
        intent.setIdentifier(
                computeIntentIdentifier(metadata, intentType, actionType, originalRequestCode));

        return shouldUseBroadcast
                ? PendingIntent.getBroadcast(applicationContext, requestCode, intent, flags)
                : PendingIntent.getActivity(applicationContext, requestCode, intent, flags);
    }

    /**
     * Get the default delete PendingIntent used to track the notification metrics.
     *
     * @param metadata The metadata including notification id, tag, type, etc.
     * @return The {@link PendingIntent} triggered when the user dismiss the notification.
     */
    public static PendingIntent getDefaultDeletePendingIntent(NotificationMetadata metadata) {
        return NotificationIntentInterceptor.createInterceptPendingIntent(
                NotificationIntentInterceptor.IntentType.DELETE_INTENT,
                /* actionType= */ NotificationUmaTracker.ActionType.UNKNOWN,
                metadata,
                /* pendingIntentProvider= */ null);
    }

    /**
     * Launches the notification's pending intent, which will perform Chrome feature related tasks.
     *
     * @param intent The intent that owns the PendingIntent to be launched.
     * @return Whether the intent was successfully launched.
     */
    private static boolean forwardPendingIntent(Intent intent) {
        if (intent == null) {
            Log.e(TAG, "Intent to forward is null.");
            return false;
        }

        // If the notification action was a text action, add the reply to the PendingIntent
        Intent replyIntent = new Intent();
        Bundle remoteInputResults = RemoteInput.getResultsFromIntent(intent);
        if (remoteInputResults != null) {
            CharSequence reply =
                    remoteInputResults.getCharSequence(NotificationConstants.KEY_TEXT_REPLY);
            if (reply != null) {
                replyIntent.putExtra(
                        NotificationConstants.EXTRA_NOTIFICATION_REPLY, reply.toString());
            }
        }

        PendingIntent pendingIntent =
                (PendingIntent) intent.getParcelableExtra(EXTRA_PENDING_INTENT);
        if (pendingIntent == null) {
            Log.d(TAG, "The notification's PendingIntent is null.");
            return false;
        }

        Context applicationContext = ContextUtils.getApplicationContext();

        try {
            pendingIntent.send(
                    applicationContext,
                    NotificationConstants.PENDING_INTENT_REQUEST_CODE,
                    replyIntent);
            return true;
        } catch (PendingIntent.CanceledException e) {
            Log.e(TAG, "The PendingIntent to fire is canceled.");
            e.printStackTrace();
        }
        return false;
    }

    /**
     * Computes a unique identifier for the intercept {@link Intent} so that {@link
     * Intent#filterEquals} distinguishes intents with different metadata.
     *
     * @param metadata Notification metadata including notification id, tag, etc.
     * @param intentType The type of the {@link PendingIntent}.
     * @param actionType Distinguishes actions for `ACTION_INTENT` {@link IntentType}.
     * @param requestCode The request code of the wrapped {@link PendingIntent}.
     * @return The unique identifier string for the intercept {@link Intent}.
     */
    private static String computeIntentIdentifier(
            NotificationMetadata metadata,
            @IntentType int intentType,
            @NotificationUmaTracker.ActionType int actionType,
            int requestCode) {
        StringBuilder sb = new StringBuilder();
        sb.append(metadata.type).append(':');
        sb.append(intentType).append(':');
        sb.append(actionType).append(':');
        sb.append(metadata.id).append(':');
        sb.append(requestCode).append(':');
        if (metadata.tag == null) {
            sb.append("null");
        } else {
            sb.append(metadata.tag.length()).append(':').append(metadata.tag);
        }
        return sb.toString();
    }

    /**
     * Computes an unique hash code to identify the intercept {@link PendingIntent} that wraps the
     * notification's {@link PendingIntent}.
     *
     * @param metadata Notification metadata including notification id, tag, etc.
     * @param intentType The type of the {@link PendingIntent}.
     * @param actionType Distinguishes actions for `ACTION_INTENT` {@link IntentType}, both for
     *     metrics recording purposes, as well as for ensuring that the wrapper {@link
     *     PendingIntent} will be unique.
     * @param requestCode The request code of the {@link PendingIntent}.
     * @return The hashcode for the intercept {@link PendingIntent}.
     */
    private static int computeHashCode(
            NotificationMetadata metadata,
            @IntentType int intentType,
            @NotificationUmaTracker.ActionType int actionType,
            int requestCode) {
        assert metadata != null;
        // Use perfect hashing on the first three, low-entropy, attributes to avoid collisions.
        int hashcode = metadata.type;
        hashcode = hashcode * (IntentType.NUM_ENTRIES + 1) + intentType;
        hashcode = hashcode * (NotificationUmaTracker.ActionType.NUM_ENTRIES + 1) + actionType;
        hashcode = hashcode * 31 + (metadata.tag == null ? 0 : metadata.tag.hashCode());
        hashcode = hashcode * 31 + metadata.id;
        hashcode = hashcode * 31 + requestCode;
        return hashcode;
    }

    /** Allows tests to read pending intent with the private extra name. */
    public static @Nullable PendingIntent getPendingIntentForTesting(Intent trampolineIntent) {
        return trampolineIntent.getParcelableExtra(EXTRA_PENDING_INTENT);
    }
}
