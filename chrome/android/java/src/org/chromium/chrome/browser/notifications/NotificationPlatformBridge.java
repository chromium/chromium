// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.notifications;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.notifications.NotificationConstants.ACTION_REPORT_AS_SAFE;
import static org.chromium.chrome.browser.notifications.NotificationConstants.ACTION_REPORT_UNWARNED_NOTIFICATION_AS_SPAM;
import static org.chromium.chrome.browser.notifications.NotificationConstants.ACTION_REPORT_WARNED_NOTIFICATION_AS_SPAM;
import static org.chromium.chrome.browser.notifications.NotificationConstants.PENDING_INTENT_REQUEST_CODE;
import static org.chromium.components.content_settings.PrefNames.NOTIFICATIONS_VIBRATE_ENABLED;

import android.app.Notification;
import android.app.PendingIntent;
import android.app.RemoteInput;
import android.content.Context;
import android.content.Intent;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Bundle;
import android.os.SystemClock;
import android.text.Spannable;
import android.text.SpannableStringBuilder;
import android.text.TextUtils;
import android.text.style.StyleSpan;

import androidx.annotation.VisibleForTesting;
import androidx.preference.PreferenceFragmentCompat;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.Promise;
import org.chromium.base.library_loader.LibraryLoader;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browserservices.TrustedWebActivityClient;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.init.ChromeBrowserInitializer;
import org.chromium.chrome.browser.notifications.NotificationContentDetectionManager.SuspiciousNotificationWarningInteractions;
import org.chromium.chrome.browser.notifications.NotificationUmaTracker.SystemNotificationLifecycleEvent;
import org.chromium.chrome.browser.notifications.NotificationUmaTracker.SystemNotificationType;
import org.chromium.chrome.browser.notifications.channels.ChromeChannelDefinitions;
import org.chromium.chrome.browser.notifications.channels.SiteChannelsManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.usage_stats.UsageStatsService;
import org.chromium.chrome.browser.webapps.ChromeWebApkHost;
import org.chromium.chrome.browser.webapps.WebApkServiceClient;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxy;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxy.StatusBarNotificationProxy;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxyFactory;
import org.chromium.components.browser_ui.notifications.NotificationMetadata;
import org.chromium.components.browser_ui.notifications.NotificationProxyUtils;
import org.chromium.components.browser_ui.notifications.NotificationWrapper;
import org.chromium.components.browser_ui.notifications.PendingIntentProvider;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.browser_ui.site_settings.SingleCategorySettings;
import org.chromium.components.browser_ui.site_settings.SingleWebsiteSettings;
import org.chromium.components.browser_ui.site_settings.SiteSettingsCategory;
import org.chromium.components.url_formatter.SchemeDisplay;
import org.chromium.components.url_formatter.UrlFormatter;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.webapk.lib.client.WebApkValidator;
import org.chromium.content_public.browser.BrowserStartupController;
import org.chromium.url.URI;
import org.chromium.webapk.lib.client.WebApkIdentityServiceClient;

import java.net.URISyntaxException;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.CompletableFuture;

/**
 * Provides the ability for the NotificationPlatformBridgeAndroid to talk to the Android platform
 * notification system.
 *
 * <p>This class should only be used on the UI thread.
 */
@NullMarked
public class NotificationPlatformBridge {
    private static final String TAG = NotificationPlatformBridge.class.getSimpleName();

    // We always use the same integer id when showing and closing notifications. The notification
    // tag is always set, which is a safe and sufficient way of identifying a notification, so the
    // integer id is not needed anymore except it must not vary in an uncontrolled way.
    public static final int PLATFORM_ID = -1;

    static final int[] EMPTY_VIBRATION_PATTERN = new int[0];

    // The duration after which the "provisionally unsubscribed" service notification is auto-closed
    // and the permission revocation commits.
    // TODO(crbug.com/41494393): Fine tune this duration, and possibly turn it off for A11Y users.
    private static final long PROVISIONAL_UNSUBSCRIBE_DURATION_MS = 10 * 1000;

    // The new duration after which the "provisionally unsubscribed" service notification is
    // auto-closed and the permission revocation commits. Updating this to give users a longer
    // opportunity to consider reporting their notification to Chrome.
    private static final long NEW_PROVISIONAL_UNSUBSCRIBE_DURATION_MS = 20 * 1000;

    private static @Nullable NotificationPlatformBridge sInstance;

    private final long mNativeNotificationPlatformBridge;

    private final BaseNotificationManagerProxy mNotificationManager;

    private final NotificationContentDetectionManager mNotificationContentDetectionManager;

    // Tracks device connection notification tags posted during this process lifetime so async
    // startup cleanup (`getActiveNotifications`) never cancels a notification from the active
    // session.
    private final Set<String> mActiveDeviceNotificationIds = new HashSet<>();

    private boolean mDestroyed;

    private long mLastNotificationClickMs;

    // The keys are origins that are currently showing the "provisionally unsubscribed" service
    // notification. For these origins we will revoke the permission after a grace period of
    // `PROVISIONAL_UNSUBSCRIBE_DURATION_MS`, unless the user hits the `ACTION_UNDO_UNSUBSCRIBE`.
    //
    // Each value in the map is a nested map that contains, as values, a "best-effort backup" of
    // notifications that the corresponding origin used to display, except the very notification
    // whose "Unsubscribe" action was clicked, as that notification is backed up reliably as
    // metadata on the "provisionally unsubscribed" notification. The keys in this nested map are
    // the `notificationId`s (i.e. tags).
    //
    // This map will be wiped empty if the application process is killed and then restarted.
    // However, this is unlikely during the brief `PROVISIONAL_UNSUBSCRIBE_DURATION_MS` period.
    // Even if it happens, it is not catastrophic, namely:
    //  a) the revocation will still happen as that is wired up to the provisionally unsubscribed
    //     notification getting closed,
    //  b) however, we won't suppress new notifications from this origin anymore,
    //  c) in the case the user choses to "Undo", we will only be able to restore the notification
    //     they originally clicked "Unsubscribe" on.
    private static final Map<String, Map<String, Notification>>
            sOriginsWithProvisionallyRevokedPermissions = new HashMap<>();

    // The `realtimeMillis` timestamp corresponding to the last time the pre-native processing for
    // the `PRE_UNSUBSCRIBE` intent was started. Used to measure the time, as perceived by the user,
    // that elapses until we see a duplicate intent being dispatched.
    private static long sLastPreUnsubscribePreNativeTaskStartRealMillis = -1;

    /** Encapsulates attributes that identify a notification and where it originates from. */
    private static class NotificationIdentifyingAttributes {
        public final String notificationId;
        public final @NotificationType int notificationType;
        public final String origin;
        public final String scopeUrl;
        public final @Nullable String profileId;
        public final boolean incognito;
        public final String webApkPackage;
        public final @Nullable String channelId;

        NotificationIdentifyingAttributes(
                String notificationId,
                @NotificationType int notificationType,
                String origin,
                String scopeUrl,
                @Nullable String profileId,
                boolean incognito,
                String webApkPackage,
                @Nullable String channelId) {
            this.notificationId = notificationId;
            this.notificationType = notificationType;
            this.origin = origin;
            this.scopeUrl = scopeUrl;
            this.profileId = profileId;
            this.incognito = incognito;
            this.webApkPackage = webApkPackage;
            this.channelId = channelId;
        }

        /** Extracts a notification's identifying attributes from `intent` extras. */
        public static NotificationIdentifyingAttributes extractFromIntent(Intent intent) {
            return new NotificationIdentifyingAttributes(
                    /* notificationId= */ assumeNonNull(
                            intent.getStringExtra(NotificationConstants.EXTRA_NOTIFICATION_ID)),
                    /* notificationType= */ intent.getIntExtra(
                            NotificationConstants.EXTRA_NOTIFICATION_TYPE,
                            NotificationType.WEB_PERSISTENT),
                    /* origin= */ assumeNonNull(
                            intent.getStringExtra(
                                    NotificationConstants.EXTRA_NOTIFICATION_INFO_ORIGIN)),
                    /* scopeUrl= */ getStringExtraOrEmpty(
                            intent, NotificationConstants.EXTRA_NOTIFICATION_INFO_SCOPE),
                    /* profileId= */ intent.getStringExtra(
                            NotificationConstants.EXTRA_NOTIFICATION_INFO_PROFILE_ID),
                    /* incognito= */ intent.getBooleanExtra(
                            NotificationConstants.EXTRA_NOTIFICATION_INFO_PROFILE_INCOGNITO, false),
                    /* webApkPackage= */ getStringExtraOrEmpty(
                            intent, NotificationConstants.EXTRA_NOTIFICATION_INFO_WEBAPK_PACKAGE),
                    /* channelId= */ intent.getStringExtra(
                            NotificationConstants.EXTRA_NOTIFICATION_INFO_CHANNEL_ID));
        }

        private static String getStringExtraOrEmpty(Intent intent, String key) {
            String value = intent.getStringExtra(key);
            return value == null ? "" : value;
        }
    }

    /**
     * Creates a new instance of the NotificationPlatformBridge.
     *
     * @param nativeNotificationPlatformBridge Instance of the NotificationPlatformBridgeAndroid
     *     class.
     */
    @CalledByNative
    @VisibleForTesting
    static NotificationPlatformBridge create(long nativeNotificationPlatformBridge) {
        if (sInstance != null) {
            throw new IllegalStateException(
                    "There must only be a single NotificationPlatformBridge.");
        }

        sInstance = new NotificationPlatformBridge(nativeNotificationPlatformBridge);
        return sInstance;
    }

    /**
     * Returns the current instance of the NotificationPlatformBridge.
     *
     * @return The instance of the NotificationPlatformBridge, if any.
     */
    static @Nullable NotificationPlatformBridge getInstanceForTests() {
        return sInstance;
    }

    private NotificationPlatformBridge(long nativeNotificationPlatformBridge) {
        mNativeNotificationPlatformBridge = nativeNotificationPlatformBridge;
        mNotificationManager = BaseNotificationManagerProxyFactory.create();
        mNotificationContentDetectionManager =
                NotificationContentDetectionManager.create(mNotificationManager);
        cleanupStaleDeviceNotifications();
    }

    private void cleanupStaleDeviceNotifications() {
        mNotificationManager.getActiveNotifications(
                (activeNotifications) -> {
                    if (mDestroyed) return;
                    for (StatusBarNotificationProxy proxy : activeNotifications) {
                        String tag = proxy.getTag();
                        if (proxy.getId() == PLATFORM_ID
                                && tag != null
                                && tag.startsWith(
                                        NotificationConstants
                                                .DEVICE_INDICATOR_NOTIFICATION_TAG_PREFIX)
                                && !mActiveDeviceNotificationIds.contains(tag)) {
                            mNotificationManager.cancel(tag, PLATFORM_ID);
                        }
                    }
                });
    }

    /**
     * Marks the current instance as being freed, allowing for a new NotificationPlatformBridge
     * object to be initialized.
     */
    @CalledByNative
    @VisibleForTesting
    void destroy() {
        assert sInstance == this;
        mDestroyed = true;
        sInstance = null;
    }

    /**
     * Invoked by the NotificationService immediately after a Notification intent has been received
     * and before scheduling a background job to perform the heavy lifting to handle it.
     *
     * <p>This method must work without native libraries loaded and/or assuming that all Java-side
     * global state exists.
     *
     * @param intent The intent as received by the Notification service.
     * @return `true` if the `intent` requires further native processing, `false` otherwise.
     */
    static boolean dispatchNotificationEventPreNative(Intent intent) {
        NotificationIdentifyingAttributes attributes =
                NotificationIdentifyingAttributes.extractFromIntent(intent);
        BaseNotificationManagerProxy notificationManager =
                BaseNotificationManagerProxyFactory.create();
        switch (assumeNonNull(intent.getAction())) {
            case NotificationConstants.ACTION_CLOSE_NOTIFICATION:
                NotificationContentDetectionManager.dismissNotification(
                        attributes.origin, attributes.notificationId);
                return true;
            case NotificationConstants.ACTION_PRE_UNSUBSCRIBE:
                onNotificationPreUnsubcribe(attributes);
                return false;
            case NotificationConstants.ACTION_UNDO_UNSUBSCRIBE:
                onNotificationUndoUnsubscribe(attributes);
                return false;
            case NotificationConstants.ACTION_COMMIT_UNSUBSCRIBE:
                // Cancel notification immediately so that the user perceives the action to have
                // been recognized; but return `true` as we still need native processing later to
                // actually revoke the permission. Also keep the
                // `sOriginsWithProvisionallyRevokedPermissions` in place until native processing
                // finishes in case there are other user interactions racing with this intent.
                notificationManager.cancel(attributes.notificationId, PLATFORM_ID);
                // Check if the committed unsubscribe action is facilitated by a notification
                // warning. If it is, then log metrics and cleanup static maps.
                NotificationContentDetectionManager.onPreUnsubscribeMaybeCommittedAfterWarning(
                        attributes.notificationId, attributes.origin);
                return true;
            case NotificationConstants.ACTION_SHOW_ORIGINAL_NOTIFICATION:
                NotificationContentDetectionManager.showOriginalNotifications(
                        attributes.notificationId, attributes.origin);
                return true;
            case NotificationConstants.ACTION_ALWAYS_ALLOW:
                NotificationContentDetectionManager.onNotificationPreAlwaysAllow(
                        attributes.notificationId,
                        attributes.origin,
                        attributes.scopeUrl,
                        attributes.profileId,
                        attributes.incognito,
                        attributes.webApkPackage,
                        attributes.channelId);
                return true;
            case NotificationConstants.ACTION_REPORT_AS_SAFE:
                NotificationContentDetectionManager.reportNotification(
                        attributes.notificationId,
                        SuspiciousNotificationWarningInteractions.REPORT_AS_SAFE);
                return true;
            case NotificationConstants.ACTION_REPORT_WARNED_NOTIFICATION_AS_SPAM:
                NotificationContentDetectionManager.reportNotification(
                        attributes.notificationId,
                        SuspiciousNotificationWarningInteractions
                                .REPORT_WARNED_NOTIFICATION_AS_SPAM);
                // Reporting a warned notification also commits the unsubscribe action that is
                // facilitated by the warning, so call this to log metrics.
                NotificationContentDetectionManager.onPreUnsubscribeMaybeCommittedAfterWarning(
                        attributes.notificationId, attributes.origin);
                return true;
            case NotificationConstants.ACTION_REPORT_UNWARNED_NOTIFICATION_AS_SPAM:
                NotificationContentDetectionManager.reportNotification(
                        attributes.notificationId,
                        SuspiciousNotificationWarningInteractions
                                .REPORT_UNWARNED_NOTIFICATION_AS_SPAM);
                return true;
            default:
                // All other intents handled from native.
                return true;
        }
    }

    /**
     * Invoked by the NotificationService when a Notification intent has been received. There may
     * not be an active instance of the NotificationPlatformBridge at this time, so inform the
     * native side through a static method, initializing both ends if needed.
     *
     * @param intent The intent as received by the Notification service.
     * @return Whether the event could be handled by the native Notification bridge.
     */
    static boolean dispatchNotificationEvent(Intent intent) {
        if (sInstance == null) {
            NotificationPlatformBridgeJni.get().initializeNotificationPlatformBridge();
            if (sInstance == null) {
                Log.e(TAG, "Unable to initialize the native NotificationPlatformBridge.");
                reportTrampolineTrackerJobCompleted(intent);
                return false;
            }
        }
        recordJobStartDelayUMA(intent);
        recordJobNativeStartupDuration(intent);

        NotificationIdentifyingAttributes attributes =
                NotificationIdentifyingAttributes.extractFromIntent(intent);
        Log.i(
                TAG,
                String.format(
                        "Dispatching notification event to native: id=%s action=%s",
                        attributes.notificationId, intent.getAction()));

        if (NotificationConstants.ACTION_CLICK_NOTIFICATION.equals(intent.getAction())) {
            int actionIndex =
                    intent.getIntExtra(
                            NotificationConstants.EXTRA_NOTIFICATION_INFO_ACTION_INDEX, -1);
            sInstance.onNotificationClicked(attributes, actionIndex, getNotificationReply(intent));
            return true;
        } else if (NotificationConstants.ACTION_CLOSE_NOTIFICATION.equals(intent.getAction())) {
            // Notification deleteIntent is executed only "when the notification is explicitly
            // dismissed by the user, either with the 'Clear All' button or by swiping it away
            // individually" (though a third-party NotificationListenerService may also trigger it).
            sInstance.onNotificationClosed(attributes, /* byUser= */ true);
            return true;
        } else if (NotificationConstants.ACTION_COMMIT_UNSUBSCRIBE.equals(intent.getAction())) {
            sInstance.onNotificationCommitUnsubscribe(attributes);
            // No activity needs to be launched when unsubscribing a notification, report the job
            // as completed.
            reportTrampolineTrackerJobCompleted(intent);
            return true;
        } else if (NotificationConstants.ACTION_SHOW_ORIGINAL_NOTIFICATION.equals(
                intent.getAction())) {
            sInstance.onNotificationShowOriginalNotification(attributes);
            return true;
        } else if (NotificationConstants.ACTION_ALWAYS_ALLOW.equals(intent.getAction())) {
            sInstance.onNotificationCommitAlwaysAllow(attributes);
            return true;
        } else if (ACTION_REPORT_AS_SAFE.equals(intent.getAction())) {
            sInstance.onNotificationReport(attributes, ACTION_REPORT_AS_SAFE);
            return true;
        } else if (ACTION_REPORT_WARNED_NOTIFICATION_AS_SPAM.equals(intent.getAction())) {
            sInstance.onNotificationCommitUnsubscribe(attributes);
            // No activity needs to be launched when unsubscribing a notification, report the job
            // as completed.
            reportTrampolineTrackerJobCompleted(intent);
            sInstance.onNotificationReport(attributes, ACTION_REPORT_WARNED_NOTIFICATION_AS_SPAM);
            return true;
        } else if (ACTION_REPORT_UNWARNED_NOTIFICATION_AS_SPAM.equals(intent.getAction())) {
            sInstance.onNotificationCommitUnsubscribe(attributes);
            // No activity needs to be launched when unsubscribing a notification, report the job
            // as completed.
            reportTrampolineTrackerJobCompleted(intent);
            sInstance.onNotificationReport(attributes, ACTION_REPORT_UNWARNED_NOTIFICATION_AS_SPAM);
            return true;
        }

        reportTrampolineTrackerJobCompleted(intent);
        Log.e(TAG, "Unrecognized Notification action: " + intent.getAction());
        return false;
    }

    private static void recordJobStartDelayUMA(Intent intent) {
        if (intent.hasExtra(NotificationConstants.EXTRA_JOB_SCHEDULED_TIME_MS)
                && intent.hasExtra(NotificationConstants.EXTRA_JOB_STARTED_TIME_MS)) {
            long duration =
                    intent.getLongExtra(NotificationConstants.EXTRA_JOB_STARTED_TIME_MS, -1)
                            - intent.getLongExtra(
                                    NotificationConstants.EXTRA_JOB_SCHEDULED_TIME_MS, -1);
            if (duration < 0) return; // Possible if device rebooted before job started.
            RecordHistogram.deprecatedRecordMediumTimesHistogram(
                    "Notifications.Android.JobStartDelay", duration);
            if (NotificationConstants.ACTION_PRE_UNSUBSCRIBE.equals(intent.getAction())) {
                RecordHistogram.deprecatedRecordMediumTimesHistogram(
                        "Notifications.Android.JobStartDelay.PreUnsubscribe", duration);
            }
        }
    }

    private static void recordJobNativeStartupDuration(Intent intent) {
        if (intent.hasExtra(NotificationConstants.EXTRA_JOB_STARTED_TIME_MS)) {
            long duration =
                    SystemClock.elapsedRealtime()
                            - intent.getLongExtra(
                                    NotificationConstants.EXTRA_JOB_STARTED_TIME_MS, -1);
            RecordHistogram.deprecatedRecordMediumTimesHistogram(
                    "Notifications.Android.JobNativeStartupDuration", duration);
            if (NotificationConstants.ACTION_PRE_UNSUBSCRIBE.equals(intent.getAction())) {
                RecordHistogram.deprecatedRecordMediumTimesHistogram(
                        "Notifications.Android.JobNativeStartupDuration.PreUnsubscribe", duration);
            }
        }
    }

    static @Nullable String getNotificationReply(Intent intent) {
        if (intent.getStringExtra(NotificationConstants.EXTRA_NOTIFICATION_REPLY) != null) {
            // If the notification click went through the job scheduler, we will have set
            // the reply as a standard string extra.
            return intent.getStringExtra(NotificationConstants.EXTRA_NOTIFICATION_REPLY);
        }
        Bundle remoteInputResults = RemoteInput.getResultsFromIntent(intent);
        if (remoteInputResults != null) {
            CharSequence reply =
                    remoteInputResults.getCharSequence(NotificationConstants.KEY_TEXT_REPLY);
            if (reply != null) {
                return reply.toString();
            }
        }
        return null;
    }

    /**
     * Launches the notifications preferences screen. If the received intent indicates it came from
     * the gear button on a flipped notification, this launches the site specific preferences
     * screen.
     *
     * @param incomingIntent The received intent.
     */
    public static void launchNotificationPreferences(Intent incomingIntent) {
        // This method handles an intent fired by the Android system. There is no guarantee that the
        // native library is loaded at this point. The native library is needed for the preferences
        // activity, and it loads the library, but there are some native calls even before that
        // activity is started: from RecordUserAction.record and (indirectly) from
        // UrlFormatter.formatUrlForSecurityDisplay.
        ChromeBrowserInitializer.getInstance().handleSynchronousStartup();

        // Use the application context because it lives longer. When using the given context, it
        // may be stopped before the preferences intent is handled.
        Context applicationContext = ContextUtils.getApplicationContext();

        // If we can read an origin from the intent, use it to open the settings screen for that
        // origin.
        String origin = getOriginFromIntent(incomingIntent);
        boolean launchSingleWebsitePreferences = origin != null;

        Bundle fragmentArguments;
        if (launchSingleWebsitePreferences) {
            // Record that the user has clicked on the [Site Settings] button.
            RecordUserAction.record("Notifications.ShowSiteSettings");

            // All preferences for a specific origin.
            fragmentArguments =
                    SingleWebsiteSettings.createFragmentArgsForSite(assumeNonNull(origin));
        } else {
            // Notification preferences for all origins.
            fragmentArguments = new Bundle();
            fragmentArguments.putString(
                    SingleCategorySettings.EXTRA_CATEGORY,
                    SiteSettingsCategory.preferenceKey(SiteSettingsCategory.Type.NOTIFICATIONS));
            fragmentArguments.putString(
                    SingleCategorySettings.EXTRA_TITLE,
                    applicationContext.getString(R.string.push_notifications_permission_title));
        }

        Class<? extends PreferenceFragmentCompat> fragment =
                launchSingleWebsitePreferences
                        ? SingleWebsiteSettings.class
                        : SingleCategorySettings.class;
        SettingsNavigation settingsNavigation =
                SettingsNavigationFactory.createSettingsNavigation();
        settingsNavigation.startSettings(applicationContext, fragment, fragmentArguments);
    }

    /**
     * Returns a bogus Uri used to make each intent unique according to Intent#filterEquals. Without
     * this, the pending intents derived from the intent may be reused, because extras are not taken
     * into account for the filterEquals comparison.
     *
     * @param notificationId The id of the notification.
     * @param origin The origin to whom the notification belongs.
     * @param actionIndex The zero-based index of the action button, or -1 if not applicable.
     */
    static Uri makeIntentData(String notificationId, String origin, int actionIndex) {
        return Uri.parse(origin)
                .buildUpon()
                .appendPath(notificationId)
                .appendQueryParameter("actionIndex", String.valueOf(actionIndex))
                .build();
    }

    /**
     * Returns the PendingIntent for completing {@code action} on the notification identified by the
     * data in the other parameters.
     *
     * <p>All parameters set here should also be set in {@link
     * NotificationJobServiceImpl#getJobExtrasFromIntent(Intent)}.
     *
     * @param attributes Attributes identifying the notification and its source.
     * @param action The action this pending intent will represent.
     * @param actionIndex The zero-based index of the action button, or -1 if not applicable.
     * @param mutable Whether the pending intent is mutable, see {@link
     *     PendingIntent#FLAG_IMMUTABLE}.
     */
    private static PendingIntentProvider makePendingIntent(
            NotificationIdentifyingAttributes attributes,
            String action,
            int actionIndex,
            boolean mutable) {
        Context context = ContextUtils.getApplicationContext();
        Uri intentData = makeIntentData(attributes.notificationId, attributes.origin, actionIndex);
        // TODO(crbug.com/359909538): Telemetry shows that startService-type intents are even more
        // unreliable than broadcasts. Furthermore, checking the feature state is currently the only
        // place in this method that in theory requires native startup. In practice, we will only
        // ever get called with ACTION_PRE_UNSUBSCRIBE when displaying a web notification, which
        // implies native is running, making this a non-issue. Neverthelerss, removing support for
        // startService-type intents would be the cleanest solution here.
        Intent intent = new Intent(action, intentData);
        intent.setClass(
                context,
                NotificationServiceImpl.Receiver.class);

        // Make sure to update NotificationJobService.getJobExtrasFromIntent() when changing any
        // of the extras included with the |intent|.
        intent.putExtra(NotificationConstants.EXTRA_NOTIFICATION_ID, attributes.notificationId);
        intent.putExtra(NotificationConstants.EXTRA_NOTIFICATION_TYPE, attributes.notificationType);
        intent.putExtra(NotificationConstants.EXTRA_NOTIFICATION_INFO_ORIGIN, attributes.origin);
        intent.putExtra(NotificationConstants.EXTRA_NOTIFICATION_INFO_SCOPE, attributes.scopeUrl);
        intent.putExtra(
                NotificationConstants.EXTRA_NOTIFICATION_INFO_PROFILE_ID, attributes.profileId);
        intent.putExtra(
                NotificationConstants.EXTRA_NOTIFICATION_INFO_PROFILE_INCOGNITO,
                attributes.incognito);
        intent.putExtra(
                NotificationConstants.EXTRA_NOTIFICATION_INFO_WEBAPK_PACKAGE,
                attributes.webApkPackage);
        intent.putExtra(
                NotificationConstants.EXTRA_NOTIFICATION_INFO_CHANNEL_ID, attributes.channelId);
        intent.putExtra(NotificationConstants.EXTRA_NOTIFICATION_INFO_ACTION_INDEX, actionIndex);

        // This flag ensures the broadcast is delivered with foreground priority. It also means the
        // receiver gets a shorter timeout interval before it may be killed, but this is ok because
        // we schedule a job to handle the intent in NotificationService.Receiver.
        intent.addFlags(Intent.FLAG_RECEIVER_FOREGROUND);
        return PendingIntentProvider.getBroadcast(
                context,
                actionIndex >= 0 ? actionIndex : PENDING_INTENT_REQUEST_CODE,
                intent,
                PendingIntent.FLAG_UPDATE_CURRENT,
                mutable);
    }

    /**
     * Attempts to extract an origin from the tag extras in the given intent.
     *
     * There are two tags that are relevant, either or none of them may be set, but not both:
     *   1. Notification.EXTRA_CHANNEL_ID - set by Android on the 'Additional settings in the app'
     *      button intent from individual channel settings screens in Android O.
     *   2. NotificationConstants.EXTRA_NOTIFICATION_TAG - set by us on browser UI that should
     *     launch specific site settings, e.g. the web notifications Site Settings button.
     *
     * See {@link SiteChannelsManager#createChannelId} and {@link SiteChannelsManager#toSiteOrigin}
     * for how we convert origins to and from channel ids.
     *
     * @param intent The incoming intent.
     * @return The origin string. Returns null if there was no relevant tag extra in the given
     * intent, or if a relevant notification tag value did not match the expected format.
     */
    private static @Nullable String getOriginFromIntent(Intent intent) {
        String originFromChannelId =
                getOriginFromChannelId(intent.getStringExtra(Notification.EXTRA_CHANNEL_ID));
        return originFromChannelId != null
                ? originFromChannelId
                : getOriginFromNotificationTag(
                        intent.getStringExtra(NotificationConstants.EXTRA_NOTIFICATION_TAG));
    }

    /**
     * Gets origin from the notification tag.
     * If the user touched the settings cog on a flipped notification originating from this
     * class, there will be a notification tag extra in a specific format. From the tag we can
     * read the origin of the notification.
     *
     * @param tag The notification tag to extract origin from.
     * @return The origin string. Return null if there was no tag extra in the given notification
     * tag, or if the notification tag didn't match the expected format.
     */
    public static @Nullable String getOriginFromNotificationTag(@Nullable String tag) {
        if (tag == null
                || !tag.startsWith(
                        NotificationConstants.PERSISTENT_NOTIFICATION_TAG_PREFIX
                                + NotificationConstants.NOTIFICATION_TAG_SEPARATOR)) {
            return null;
        }

        // This code parses the notification id that was generated in notification_id_generator.cc
        String[] parts = tag.split(NotificationConstants.NOTIFICATION_TAG_SEPARATOR);
        assert parts.length >= 3;
        try {
            URI uri = new URI(parts[1]);
            if (uri.getHost() != null) return parts[1];
        } catch (URISyntaxException e) {
            Log.e(TAG, "Expected to find a valid url in the notification tag extra.", e);
            return null;
        }
        return null;
    }

    @VisibleForTesting
    static @Nullable String getOriginFromChannelId(@Nullable String channelId) {
        if (channelId == null || !SiteChannelsManager.isValidSiteChannelId(channelId)) {
            return null;
        }
        return SiteChannelsManager.toSiteOrigin(channelId);
    }

    /**
     * Generates the notification defaults from vibrationPattern's size and silent.
     *
     * Use the system's default ringtone, vibration and indicator lights unless the notification
     * has been marked as being silent.
     * If a vibration pattern is set, the notification should use the provided pattern
     * rather than defaulting to the system settings.
     *
     * @param vibrationPatternLength Vibration pattern's size for the Notification.
     * @param silent Whether the default sound, vibration and lights should be suppressed.
     * @param vibrateEnabled Whether vibration is enabled in preferences.
     * @return The generated notification's default value.
     */
    @VisibleForTesting
    static int makeDefaults(int vibrationPatternLength, boolean silent, boolean vibrateEnabled) {
        assert !silent || vibrationPatternLength == 0;

        if (silent) return 0;

        int defaults = Notification.DEFAULT_ALL;
        if (vibrationPatternLength > 0 || !vibrateEnabled) {
            defaults &= ~Notification.DEFAULT_VIBRATE;
        }
        return defaults;
    }

    /**
     * Generates the vibration pattern used in Android notification.
     *
     * Android takes a long array where the first entry indicates the number of milliseconds to wait
     * prior to starting the vibration, whereas Chrome follows the syntax of the Web Vibration API.
     *
     * @param vibrationPattern Vibration pattern following the Web Vibration API syntax.
     * @return Vibration pattern following the Android syntax.
     */
    @VisibleForTesting
    static long[] makeVibrationPattern(int[] vibrationPattern) {
        long[] pattern = new long[vibrationPattern.length + 1];
        for (int i = 0; i < vibrationPattern.length; ++i) {
            pattern[i + 1] = vibrationPattern[i];
        }
        return pattern;
    }

    /**
     * Displays a notification with the given details.
     *
     * @param notificationId The id of the notification.
     * @param notificationType The type of the notification, such as a web persistent or web
     *     non-persistent notification.
     * @param origin Full text of the origin, including the protocol, owning this notification.
     * @param scopeUrl The scope of the service worker registered by the site where the notification
     *     comes from.
     * @param profileId Id of the profile that showed the notification.
     * @param profile The profile that showed the notification.
     * @param title Title to be displayed in the notification.
     * @param body Message to be displayed in the notification. Will be trimmed to one line of text
     *     by the Android notification system.
     * @param image Content image to be prominently displayed when the notification is expanded.
     * @param icon Icon to be displayed in the notification. Valid Bitmap icons will be scaled to
     *     the platforms, whereas a default icon will be generated for invalid Bitmaps.
     * @param badge An image to represent the notification in the status bar. It is also displayed
     *     inside the notification.
     * @param vibrationPattern Vibration pattern following the Web Vibration syntax.
     * @param timestamp The timestamp of the event for which the notification is being shown.
     * @param renotify Whether the sound, vibration, and lights should be replayed if the
     *     notification is replacing another notification.
     * @param silent Whether the default sound, vibration and lights should be suppressed.
     * @param actions Action buttons to display alongside the notification.
     * @param isSuspicious Whether the notification is suspicious, and should be replaced by a
     *     warning notification.
     * @param skipUAButtons Whether to skip appending UA buttons such as "Unsubscribe" and "Site
     *     Settings". Developer buttons are unaffected.
     * @see <a href="https://developer.android.com/reference/android/app/Notification.html">Android
     *     Notification API</a>
     */
    @CalledByNative
    @VisibleForTesting
    void displayNotification(
            @JniType("std::string") final String notificationId,
            @NotificationType final int notificationType,
            @JniType("std::string") final String origin,
            @JniType("std::string") final String scopeUrl,
            @JniType("std::string") final String profileId,
            final Profile profile,
            @JniType("std::u16string") final String title,
            @JniType("std::u16string") final String body,
            @JniType("SkBitmap") final @Nullable Bitmap image,
            @JniType("SkBitmap") final @Nullable Bitmap icon,
            @JniType("SkBitmap") final @Nullable Bitmap badge,
            @JniType("std::vector<int32_t>") final int[] vibrationPattern,
            final long timestamp,
            final boolean renotify,
            final boolean silent,
            @JniType("std::vector<message_center::ButtonInfo>") final ActionInfo[] actions,
            final boolean isSuspicious,
            final boolean skipUAButtons) {
        final boolean vibrateEnabled =
                UserPrefs.get(profile.getOriginalProfile())
                        .getBoolean(NOTIFICATIONS_VIBRATE_ENABLED);
        final boolean incognito = profile.isOffTheRecord();

        if (notificationType == NotificationType.DEVICE_CONNECTION) {
            mActiveDeviceNotificationIds.add(notificationId);
        }

        // TODO(peter): by-pass this check for non-Web Notification types.
        CompletableFuture<String> webApkPackage = getWebApkPackage(scopeUrl);
        CompletableFuture<String> channelId =
                getChannelIdForOrigin(origin, notificationType, notificationId);

        CompletableFuture.allOf(webApkPackage, channelId)
                .thenRun(
                        () -> {
                            if (mDestroyed || profile.shutdownStarted()) return;
                            if (notificationType == NotificationType.DEVICE_CONNECTION
                                    && !mActiveDeviceNotificationIds.contains(notificationId)) {
                                return;
                            }
                            try {
                                displayNotificationInternal(
                                        new NotificationIdentifyingAttributes(
                                                notificationId,
                                                notificationType,
                                                origin,
                                                scopeUrl,
                                                profileId,
                                                incognito,
                                                webApkPackage.get(),
                                                channelId.get()),
                                        profile,
                                        vibrateEnabled,
                                        title,
                                        body,
                                        image,
                                        icon,
                                        badge,
                                        vibrationPattern,
                                        timestamp,
                                        renotify,
                                        silent,
                                        actions,
                                        isSuspicious,
                                        skipUAButtons);
                            } catch (Exception e) {
                                Log.e(TAG, "Failed to display notification.", e);
                            }
                        })
                .whenComplete(
                        (unused, error) -> {
                            if (error != null) {
                                Log.e(TAG, "Error occured when displaying notification.", error);
                            }
                        });
    }

    private CompletableFuture<String> getWebApkPackage(String scopeUrl) {
        String webApkPackage =
                WebApkValidator.queryFirstWebApkPackage(
                        ContextUtils.getApplicationContext(), scopeUrl);

        if (webApkPackage == null) {
            return CompletableFuture.completedFuture("");
        }

        CompletableFuture<String> future = new CompletableFuture<>();

        ChromeWebApkHost.checkChromeBacksWebApkAsync(
                webApkPackage,
                (doesBrowserBackWebApk, _) -> {
                    try {
                        future.complete(doesBrowserBackWebApk ? webApkPackage : "");
                    } catch (Throwable t) {
                        future.completeExceptionally(t);
                    }
                });
        return future;
    }

    private CompletableFuture<String> getChannelIdForOrigin(
            String origin, @NotificationType int notificationType, String notificationId) {
        CompletableFuture<String> future = new CompletableFuture<>();
        // For DEVICE_CONNECTION notifications, `origin` is expected to be empty; route them to
        // the matching device channel instead of querying SiteChannelsManager.
        if (notificationType == NotificationType.DEVICE_CONNECTION) {
            String deviceChannelId = getDeviceConnectionChannelId(notificationId);
            PostTask.postTask(TaskTraits.UI_DEFAULT, () -> future.complete(deviceChannelId));
            return future;
        }
        SiteChannelsManager.getInstance()
                .getChannelIdForOriginAsync(
                        origin,
                        (channelId) -> {
                            try {
                                future.complete(channelId);
                            } catch (Throwable t) {
                                future.completeExceptionally(t);
                            }
                        });
        return future;
    }

    @VisibleForTesting
    @ChromeChannelDefinitions.ChannelId
    static String getDeviceConnectionChannelId(String notificationId) {
        if (notificationId.startsWith(
                NotificationConstants.HID_INDICATOR_NOTIFICATION_TAG_PREFIX)) {
            return ChromeChannelDefinitions.ChannelId.HID;
        }
        if (notificationId.startsWith(
                NotificationConstants.USB_INDICATOR_NOTIFICATION_TAG_PREFIX)) {
            return ChromeChannelDefinitions.ChannelId.USB;
        }
        if (notificationId.startsWith(
                NotificationConstants.SERIAL_INDICATOR_NOTIFICATION_TAG_PREFIX)) {
            return ChromeChannelDefinitions.ChannelId.SERIAL;
        }
        if (notificationId.startsWith(
                NotificationConstants.BLUETOOTH_INDICATOR_NOTIFICATION_TAG_PREFIX)) {
            return ChromeChannelDefinitions.ChannelId.BLUETOOTH;
        }
        assert false : "Unknown device connection notification ID: " + notificationId;
        return ChromeChannelDefinitions.ChannelId.BROWSER;
    }

    @VisibleForTesting
    @SystemNotificationType
    static int getDeviceConnectionSystemNotificationType(@Nullable String channelId) {
        if (channelId == null) {
            return SystemNotificationType.UNKNOWN;
        }
        switch (channelId) {
            case ChromeChannelDefinitions.ChannelId.HID:
                return SystemNotificationType.HID;
            case ChromeChannelDefinitions.ChannelId.USB:
                return SystemNotificationType.USB;
            case ChromeChannelDefinitions.ChannelId.SERIAL:
                return SystemNotificationType.SERIAL;
            case ChromeChannelDefinitions.ChannelId.BLUETOOTH:
                return SystemNotificationType.BLUETOOTH;
            default:
                return SystemNotificationType.UNKNOWN;
        }
    }

    /** Called after querying whether the browser backs the given WebAPK. */
    private void displayNotificationInternal(
            NotificationIdentifyingAttributes identifyingAttributes,
            Profile profile,
            boolean vibrateEnabled,
            String title,
            String body,
            @Nullable Bitmap image,
            @Nullable Bitmap icon,
            @Nullable Bitmap badge,
            int[] vibrationPattern,
            long timestamp,
            boolean renotify,
            boolean silent,
            ActionInfo[] actions,
            boolean isSuspicious,
            boolean skipUAButtons) {
        NotificationPlatformBridgeJni.get()
                .storeCachedWebApkPackageForNotificationId(
                        mNativeNotificationPlatformBridge,
                        identifyingAttributes.notificationId,
                        identifyingAttributes.webApkPackage);
        // Record whether it's known whether notifications can be shown to the user at all.
        NotificationSystemStatusUtil.recordAppNotificationStatusHistogram();

        NotificationBuilderBase notificationBuilder =
                prepareNotificationBuilder(
                        identifyingAttributes,
                        vibrateEnabled,
                        title,
                        body,
                        image,
                        icon,
                        badge,
                        vibrationPattern,
                        timestamp,
                        renotify,
                        silent,
                        actions);

        notificationBuilder.setContentIntent(
                makePendingIntent(
                        identifyingAttributes,
                        NotificationConstants.ACTION_CLICK_NOTIFICATION,
                        /* actionIndex= */ -1,
                        /* mutable= */ false));

        notificationBuilder.setDeleteIntent(
                makePendingIntent(
                        identifyingAttributes,
                        NotificationConstants.ACTION_CLOSE_NOTIFICATION,
                        /* actionIndex= */ -1,
                        /* mutable= */ false));

        // Delegate notification to WebAPK.
        if (!identifyingAttributes.webApkPackage.isEmpty()) {
            WebApkServiceClient.getInstance()
                    .notifyNotification(
                            identifyingAttributes.origin,
                            identifyingAttributes.webApkPackage,
                            notificationBuilder,
                            identifyingAttributes.notificationId,
                            PLATFORM_ID);
            return;
        }

        // Delegate notification to TWA.
        Uri scopeUri = Uri.parse(identifyingAttributes.scopeUrl);
        if (getTwaClient().twaExistsForScope(scopeUri)) {
            getTwaClient()
                    .notifyNotification(
                            scopeUri,
                            identifyingAttributes.notificationId,
                            PLATFORM_ID,
                            notificationBuilder,
                            NotificationUmaTracker.getInstance());
            return;
        }

        boolean shouldTreatNotificationAsSuspicious =
                isSuspicious
                        && ChromeFeatureList.isEnabled(
                                ChromeFeatureList.SHOW_WARNINGS_FOR_SUSPICIOUS_NOTIFICATIONS);
        if (identifyingAttributes.notificationType == NotificationType.WEB_PERSISTENT
                && !skipUAButtons
                && !shouldTreatNotificationAsSuspicious) {
            appendUnsubscribeButton(notificationBuilder, identifyingAttributes);
        } else if (!skipUAButtons && !shouldTreatNotificationAsSuspicious) {
            appendSiteSettingsButton(
                    notificationBuilder,
                    identifyingAttributes.notificationId,
                    identifyingAttributes.origin,
                    actions);
        }

        // If this is an "Always allow" confirmation notification, append the report button. Remove
        // the entry from the `sAlwaysAllowNotificationsMap`, since it is no longer needed.
        if (ChromeFeatures.ReportNotificationContentDetectionData.isEnabled()
                && skipUAButtons
                && NotificationContentDetectionManager.sAlwaysAllowNotificationsMap.containsKey(
                        identifyingAttributes.origin)) {
            // Don't show default icon on confirmation notification from Chrome.
            notificationBuilder.setSuppressShowingLargeIcon(true);
            NotificationContentDetectionManager.sAlwaysAllowNotificationsMap.remove(
                    identifyingAttributes.origin);
            appendReportButton(notificationBuilder, identifyingAttributes, ACTION_REPORT_AS_SAFE);
        }

        // If reporting is enabled and the user is being shown the notification rather than a
        // warning, reporting as spam should be allowed on unsubscribe.
        if (ChromeFeatures.ReportNotificationContentDetectionData.isEnabled()
                && !shouldTreatNotificationAsSuspicious) {
            Bundle extras = new Bundle();
            extras.putBoolean(
                    NotificationConstants.EXTRA_ALLOW_REPORTING_AS_SPAM_IS_NOTIFICATION_WARNED,
                    false);
            notificationBuilder.setExtras(extras);
        }

        NotificationWrapper notification =
                buildNotificationWrapper(notificationBuilder, identifyingAttributes);

        // Either display the notification right away; or, if this kind of notification is currently
        // under suspension, store the notification's resources back into the NotificationDatabase.
        // Once the suspension is over, displayNotification() will be called again.
        storeNotificationResourcesIfSuspended(identifyingAttributes, profile, notification)
                .then(
                        (suspended) -> {
                            if (mDestroyed || profile.shutdownStarted()) return;
                            if (identifyingAttributes.notificationType
                                            == NotificationType.DEVICE_CONNECTION
                                    && !mActiveDeviceNotificationIds.contains(
                                            identifyingAttributes.notificationId)) {
                                return;
                            }
                            // If the origin's notifications are suspended and the notification is
                            // not a confirmation notification from Chrome, return without sending
                            // the notification. Note Chrome confirmation notifications have
                            // `skipUAButtons` set to true.
                            if (suspended && !skipUAButtons) {
                                return;
                            }

                            // Track site notification arrival before channel blocks and Android
                            // OS dispatch to measure top-of-funnel queued volume for Chrome-handled
                            // site notifications. Excludes synthetic confirmation notifications
                            // (skipUAButtons == true).
                            if (!skipUAButtons
                                    && (identifyingAttributes.notificationType
                                                    == NotificationType.WEB_PERSISTENT
                                            || identifyingAttributes.notificationType
                                                    == NotificationType.WEB_NON_PERSISTENT)) {
                                NotificationUmaTracker.getInstance()
                                        .recordLifecycleEvent(
                                                SystemNotificationType.SITES,
                                                SystemNotificationLifecycleEvent.QUEUED);
                            }

                            // Display notification as Chrome.
                            // Android may throw an exception on
                            // INotificationManager.enqueueNotificationWithTag,
                            // see crbug.com/40688509.
                            try {
                                if (shouldTreatNotificationAsSuspicious) {
                                    mNotificationContentDetectionManager.showWarning(
                                            identifyingAttributes.notificationId,
                                            identifyingAttributes.origin,
                                            vibrateEnabled,
                                            vibrationPattern,
                                            timestamp,
                                            silent,
                                            identifyingAttributes.channelId,
                                            notification.getNotification(),
                                            identifyingAttributes.scopeUrl,
                                            identifyingAttributes.profileId,
                                            identifyingAttributes.incognito,
                                            identifyingAttributes.webApkPackage);
                                } else {
                                    mNotificationManager.notify(notification);
                                }
                                NotificationUmaTracker.getInstance()
                                        .onNotificationShown(
                                                notification.getMetadata().type,
                                                notification.getNotification());
                            } catch (RuntimeException e) {
                                Log.e(
                                        TAG,
                                        "Failed to send notification, the IPC message might be"
                                                + " corrupted.");
                            }
                        });

        // If Chrome has no app-level notifications permission, check if an origin-level permission
        // should be revoked.
        // Notifications permission is not allowed for incognito profile.
        if (!identifyingAttributes.origin.isEmpty() && !identifyingAttributes.incognito) {
            PushMessagingServiceBridge.getInstance()
                    .verify(
                            identifyingAttributes.origin,
                            identifyingAttributes.profileId,
                            NotificationProxyUtils.areNotificationsEnabled());
        }
    }

    private Promise<Boolean> storeNotificationResourcesIfSuspended(
            NotificationIdentifyingAttributes identifyingAttributes,
            Profile profile,
            NotificationWrapper notification) {
        if (identifyingAttributes.notificationType != NotificationType.WEB_PERSISTENT) {
            return Promise.fulfilled(false);
        }

        if (sOriginsWithProvisionallyRevokedPermissions.containsKey(identifyingAttributes.origin)) {
            return Promise.fulfilled(true);
        }

        // Only native calls into this here code, so the native process must be running, which is
        // important if we end up lazily constructing `UsageStatsService` here, which uses JNI.
        assert BrowserStartupController.getInstance().isFullBrowserStarted();
        return UsageStatsService.getForProfile(profile)
                .getSuspensionTracker()
                .storeNotificationResourcesIfSuspended(notification);
    }

    private static NotificationBuilderBase prepareNotificationBuilder(
            NotificationIdentifyingAttributes identifyingAttributes,
            boolean vibrateEnabled,
            String title,
            String body,
            @Nullable Bitmap image,
            @Nullable Bitmap icon,
            @Nullable Bitmap badge,
            int @Nullable [] vibrationPattern,
            long timestamp,
            boolean renotify,
            boolean silent,
            ActionInfo[] actions) {
        Context context = ContextUtils.getApplicationContext();

        final boolean hasImage = image != null;
        final boolean forWebApk = !identifyingAttributes.webApkPackage.isEmpty();
        final String origin = identifyingAttributes.origin;
        NotificationBuilderBase notificationBuilder =
                new StandardNotificationBuilder(context)
                        .setTitle(title)
                        .setBody(body)
                        .setImage(image)
                        .setLargeIcon(icon)
                        .setSmallIconId(R.drawable.ic_chrome)
                        .setStatusBarIcon(badge)
                        .setSmallIconForContent(badge)
                        .setTicker(createTickerText(title, body))
                        .setTimestamp(timestamp)
                        .setRenotify(renotify)
                        // For DEVICE_CONNECTION notifications, `origin` is expected to be empty;
                        // pass null rather than "" so NotificationBuilderBase omits subtext and
                        // web-origin grouping.
                        .setOrigin(
                                origin.isEmpty()
                                        ? null
                                        : UrlFormatter.formatUrlForSecurityDisplay(
                                                origin, SchemeDisplay.OMIT_HTTP_AND_HTTPS));

        if (shouldSetChannelId(forWebApk)) {
            notificationBuilder.setChannelId(identifyingAttributes.channelId);
        }

        for (int actionIndex = 0; actionIndex < actions.length; actionIndex++) {
            ActionInfo action = actions[actionIndex];
            boolean mutable = (action.type == NotificationActionType.TEXT);
            PendingIntentProvider intent =
                    makePendingIntent(
                            identifyingAttributes,
                            NotificationConstants.ACTION_CLICK_NOTIFICATION,
                            actionIndex,
                            mutable);
            // Don't show action button icons when there's an image, as then action buttons go on
            // the same row as the Site Settings button, so icons wouldn't leave room for text.
            Bitmap actionIcon = hasImage ? null : action.icon;
            if (action.type == NotificationActionType.TEXT) {
                notificationBuilder.addTextAction(
                        actionIcon, action.title, intent, action.placeholder);
            } else {
                notificationBuilder.addButtonAction(actionIcon, action.title, intent);
            }
        }

        // The Android framework applies a fallback vibration pattern for the sound when the device
        // is in vibrate mode, there is no custom pattern, and the vibration default has been
        // disabled. To truly prevent vibration, provide a custom empty pattern.
        if (!vibrateEnabled || vibrationPattern == null) {
            vibrationPattern = EMPTY_VIBRATION_PATTERN;
        }
        notificationBuilder.setDefaults(
                makeDefaults(vibrationPattern.length, silent, vibrateEnabled));
        notificationBuilder.setVibrate(makeVibrationPattern(vibrationPattern));
        notificationBuilder.setSilent(silent);

        return notificationBuilder;
    }

    /**
     * Displays a service notification informing the user that they have unsubscribed from
     * notifications from a given site.
     *
     * <p>To implement undo in simple terms, the permission will not yet actually be revoked while
     * this notification is showing. Instead, the permission is revoked when this notification is
     * OK'ed, dismissed, or times out.
     */
    private static void displayProvisionallyUnsubscribedNotification(
            NotificationIdentifyingAttributes identifyingAttributes, Bundle extras) {
        Context context = ContextUtils.getApplicationContext();
        Resources res = context.getResources();

        // TODO(crbug.com/41495650): Ideally we would not need native libraries here, find a way to
        // format the `origin` using means other than the `UrlFormatter`.
        LibraryLoader.getInstance().ensureInitialized();
        String notificationTitle;
        String notificationBody;
        if (ChromeFeatures.ReportNotificationContentDetectionData.isEnabled()) {
            notificationTitle =
                    res.getString(R.string.notification_provisionally_unsubscribed_title_new);
        } else {
            notificationTitle =
                    res.getString(R.string.notification_provisionally_unsubscribed_title);
        }
        boolean shouldAllowReportingSpam =
                NotificationContentDetectionManager.shouldAllowReportingSpam(extras);
        if (shouldAllowReportingSpam) {
            notificationBody =
                    res.getString(R.string.notification_provisionally_unsubscribed_body_new);
        } else {
            notificationBody =
                    res.getString(
                            R.string.notification_provisionally_unsubscribed_body,
                            UrlFormatter.formatUrlForSecurityDisplay(
                                    identifyingAttributes.origin,
                                    SchemeDisplay.OMIT_HTTP_AND_HTTPS));
        }
        NotificationBuilderBase notificationBuilder =
                prepareNotificationBuilder(
                        identifyingAttributes,
                        /* vibrateEnabled= */ false,
                        notificationTitle,
                        notificationBody,
                        /* image= */ null,
                        /* icon= */ null,
                        /* badge= */ null,
                        /* vibrationPattern= */ null,
                        /* timestamp= */ -1,
                        /* renotify= */ false,
                        /* silent= */ true,
                        /* actions= */ new ActionInfo[] {});

        if (shouldSetChannelId(/* forWebApk= */ false)) {
            notificationBuilder.setChannelId(identifyingAttributes.channelId);
        }

        // TODO(crbug.com/41494407): We are setting quite a few uncommon attributes here, consider
        // just not using NotificationBuilderBase.
        notificationBuilder.setSuppressShowingLargeIcon(true);
        notificationBuilder.setTimeoutAfter(
                ChromeFeatures.ReportNotificationContentDetectionData.isEnabled()
                        ? NEW_PROVISIONAL_UNSUBSCRIBE_DURATION_MS
                        : PROVISIONAL_UNSUBSCRIBE_DURATION_MS);
        notificationBuilder.setExtras(extras);

        notificationBuilder.setDeleteIntent(
                makePendingIntent(
                        identifyingAttributes,
                        NotificationConstants.ACTION_COMMIT_UNSUBSCRIBE,
                        /* actionIndex= */ -1,
                        /* mutable= */ false),
                NotificationUmaTracker.ActionType.COMMIT_UNSUBSCRIBE_IMPLICIT);

        addProvisionallyUnsubscribedNotificationAction(
                notificationBuilder,
                identifyingAttributes,
                NotificationConstants.ACTION_UNDO_UNSUBSCRIBE,
                NotificationUmaTracker.ActionType.UNDO_UNSUBSCRIBE,
                res.getString(R.string.notification_undo_unsubscribe_button));

        // Only add the report button if the user has seen the notification contents. This happens
        // if the notification was not warned on or if the user tapped to show the original
        // notification on a warning.
        if (shouldAllowReportingSpam) {
            appendReportButton(
                    notificationBuilder,
                    identifyingAttributes,
                    NotificationContentDetectionManager.wasNotificationWarned(extras)
                            ? ACTION_REPORT_WARNED_NOTIFICATION_AS_SPAM
                            : ACTION_REPORT_UNWARNED_NOTIFICATION_AS_SPAM);
        } else {
            addProvisionallyUnsubscribedNotificationAction(
                    notificationBuilder,
                    identifyingAttributes,
                    NotificationConstants.ACTION_COMMIT_UNSUBSCRIBE,
                    NotificationUmaTracker.ActionType.COMMIT_UNSUBSCRIBE_EXPLICIT,
                    res.getString(R.string.notification_commit_unsubscribe_button));
        }

        NotificationWrapper notification =
                buildNotificationWrapper(notificationBuilder, identifyingAttributes);

        BaseNotificationManagerProxy notificationManager =
                BaseNotificationManagerProxyFactory.create();
        notificationManager.notify(notification);
    }

    private void appendSiteSettingsButton(
            NotificationBuilderBase notificationBuilder,
            String notificationId,
            String origin,
            ActionInfo[] actions) {
        Context context = ContextUtils.getApplicationContext();
        Resources res = context.getResources();

        // TODO(peter): Generalize the NotificationPlatformBridge sufficiently to not need
        // to care about the individual notification types.
        // Set up a pending intent for going to the settings screen for |origin|.
        SettingsNavigation settingsNavigation =
                SettingsNavigationFactory.createSettingsNavigation();
        Intent settingsIntent =
                settingsNavigation.createSettingsIntent(
                        context,
                        SingleWebsiteSettings.class,
                        SingleWebsiteSettings.createFragmentArgsForSite(origin));
        settingsIntent.setData(makeIntentData(notificationId, origin, /* actionIndex= */ -1));
        PendingIntentProvider settingsIntentProvider =
                PendingIntentProvider.getActivity(
                        context,
                        PENDING_INTENT_REQUEST_CODE,
                        settingsIntent,
                        PendingIntent.FLAG_UPDATE_CURRENT);

        // If action buttons are displayed, there isn't room for the full Site Settings button
        // label and icon, so abbreviate it. This has the unfortunate side-effect of
        // unnecessarily abbreviating it on Android Wear also (crbug.com/40451941). If custom
        // layouts are enabled, the label and icon provided here only affect Android Wear, so
        // don't abbreviate them.
        boolean abbreviateSiteSettings = actions.length > 0;
        int settingsIconId = abbreviateSiteSettings ? 0 : R.drawable.settings_cog;
        CharSequence settingsTitle =
                abbreviateSiteSettings
                        ? res.getString(R.string.notification_site_settings_button)
                        : res.getString(R.string.page_info_site_settings_button);
        // If the settings button is displayed together with the other buttons it has to be the
        // last one, so add it after the other actions.
        notificationBuilder.addSettingsAction(
                settingsIconId,
                settingsTitle,
                settingsIntentProvider,
                NotificationUmaTracker.ActionType.SETTINGS);
    }

    private void appendUnsubscribeButton(
            NotificationBuilderBase notificationBuilder,
            NotificationIdentifyingAttributes identifyingAttributes) {
        PendingIntentProvider unsubscribeIntentProvider =
                makePendingIntent(
                        identifyingAttributes,
                        NotificationConstants.ACTION_PRE_UNSUBSCRIBE,
                        /* actionIndex= */ -1,
                        false);

        Context context = ContextUtils.getApplicationContext();
        Resources res = context.getResources();

        // TODO(crbug.com/41492613): Double check if this icon is actually used on any Android
        // versions and/or flavors.
        notificationBuilder.addSettingsAction(
                /* iconId= */ 0,
                res.getString(R.string.notification_unsubscribe_button),
                unsubscribeIntentProvider,
                NotificationUmaTracker.ActionType.PRE_UNSUBSCRIBE);
    }

    private static void addProvisionallyUnsubscribedNotificationAction(
            NotificationBuilderBase notificationBuilder,
            NotificationIdentifyingAttributes identifyingAttributes,
            String action,
            @NotificationUmaTracker.ActionType int umaActionType,
            CharSequence actionLabel) {
        PendingIntentProvider intentProvider =
                makePendingIntent(identifyingAttributes, action, /* actionIndex= */ -1, false);
        notificationBuilder.addSettingsAction(
                /* iconId= */ 0, actionLabel, intentProvider, umaActionType);
    }

    private static void appendReportButton(
            NotificationBuilderBase notificationBuilder,
            NotificationIdentifyingAttributes identifyingAttributes,
            String action) {
        PendingIntentProvider reportIntentProvider =
                makePendingIntent(identifyingAttributes, action, /* actionIndex= */ -1, false);
        @NotificationUmaTracker.ActionType int umaActionType;
        switch (action) {
            case ACTION_REPORT_AS_SAFE:
                umaActionType = NotificationUmaTracker.ActionType.REPORT_AS_SAFE;
                break;
            case ACTION_REPORT_WARNED_NOTIFICATION_AS_SPAM:
                umaActionType =
                        NotificationUmaTracker.ActionType.REPORT_WARNED_NOTIFICATION_AS_SPAM;
                break;
            case ACTION_REPORT_UNWARNED_NOTIFICATION_AS_SPAM:
                umaActionType =
                        NotificationUmaTracker.ActionType.REPORT_UNWARNED_NOTIFICATION_AS_SPAM;
                break;
            default:
                assert false;
                return;
        }
        Context context = ContextUtils.getApplicationContext();
        Resources res = context.getResources();
        CharSequence title =
                action.equals(ACTION_REPORT_AS_SAFE)
                        ? res.getString(R.string.notification_report_safe_button)
                        : res.getString(R.string.notification_report_spam_button);
        notificationBuilder.addSettingsAction(
                /* iconId= */ 0, title, reportIntentProvider, umaActionType);
    }

    private static NotificationWrapper buildNotificationWrapper(
            NotificationBuilderBase notificationBuilder,
            NotificationIdentifyingAttributes identifyingAttributes) {
        @SystemNotificationType
        int systemNotificationType =
                identifyingAttributes.notificationType == NotificationType.DEVICE_CONNECTION
                        ? getDeviceConnectionSystemNotificationType(identifyingAttributes.channelId)
                        : SystemNotificationType.SITES;
        return notificationBuilder.build(
                new NotificationMetadata(
                        systemNotificationType,
                        /* notificationTag= */ identifyingAttributes.notificationId,
                        /* notificationId= */ PLATFORM_ID));
    }

    /** Returns whether to set a channel id when building a notification. */
    private static boolean shouldSetChannelId(boolean forWebApk) {
        return !forWebApk;
    }

    /**
     * Creates the ticker text for a notification having {@code title} and {@code body}. The
     * notification's title will be printed in bold, followed by the text of the body.
     *
     * @param title Title of the notification.
     * @param body Textual contents of the notification.
     * @return A character sequence containing the ticker's text.
     */
    static CharSequence createTickerText(String title, String body) {
        SpannableStringBuilder spannableStringBuilder = new SpannableStringBuilder();

        spannableStringBuilder.append(title);
        spannableStringBuilder.append("\n");
        spannableStringBuilder.append(body);

        // Mark the title of the notification as being bold.
        spannableStringBuilder.setSpan(
                new StyleSpan(Typeface.BOLD),
                0,
                title.length(),
                Spannable.SPAN_INCLUSIVE_INCLUSIVE);

        return spannableStringBuilder;
    }

    /**
     * Returns whether a notification has been clicked in the last 5 seconds.
     * Used for Startup.BringToForegroundReason UMA histogram.
     */
    public static boolean wasNotificationRecentlyClicked() {
        if (sInstance == null) return false;
        long now = System.currentTimeMillis();
        return now - sInstance.mLastNotificationClickMs < 5 * 1000;
    }

    /**
     * Closes the notification associated with the given parameters.
     *
     * @param notificationId The id of the notification.
     * @param scopeUrl The scope of the service worker registered by the site where the notification
     *     comes from.
     * @param hasQueriedWebApkPackage Whether has done the query of is there a WebAPK can handle
     *     this notification.
     * @param webApkPackage The package of the WebAPK associated with the notification. Empty if the
     *     notification is not associated with a WebAPK.
     */
    @CalledByNative
    @VisibleForTesting
    void closeNotification(
            final @JniType("std::string") String notificationId,
            @JniType("std::string") String scopeUrl,
            boolean hasQueriedWebApkPackage,
            @JniType("std::string") String webApkPackage) {
        if (!hasQueriedWebApkPackage) {
            final String webApkPackageFound =
                    WebApkValidator.queryFirstWebApkPackage(
                            ContextUtils.getApplicationContext(), scopeUrl);
            if (webApkPackageFound != null) {
                WebApkIdentityServiceClient.CheckBrowserBacksWebApkCallback callback =
                        (doesBrowserBackWebApk, _) ->
                                closeNotificationInternal(
                                        notificationId,
                                        doesBrowserBackWebApk ? webApkPackageFound : null,
                                        scopeUrl);
                ChromeWebApkHost.checkChromeBacksWebApkAsync(webApkPackageFound, callback);
                return;
            }
        }
        closeNotificationInternal(notificationId, webApkPackage, scopeUrl);
    }

    /** Called after querying whether the browser backs the given WebAPK. */
    private void closeNotificationInternal(
            String notificationId, @Nullable String webApkPackage, String scopeUrl) {
        mActiveDeviceNotificationIds.remove(notificationId);
        if (!TextUtils.isEmpty(webApkPackage)) {
            WebApkServiceClient.getInstance()
                    .cancelNotification(webApkPackage, notificationId, PLATFORM_ID);
            return;
        }

        if (getTwaClient().twaExistsForScope(Uri.parse(scopeUrl))) {
            getTwaClient().cancelNotification(Uri.parse(scopeUrl), notificationId, PLATFORM_ID);

            // There's an edge case where a notification was displayed by Chrome, a Trusted Web
            // Activity is then installed and run then the notification is cancelled by javascript.
            // Chrome will attempt to close the notification through the TWA client and not itself.
            // Since NotificationManager#cancel is safe to call if the requested notification
            // isn't being shown, we just call that as well to ensure notifications are cleared.
        }

        // The "provisionally unsubscribed" service notification re-uses the tag of the organic
        // notification it has replaced. Do not let this service notification be canceled. If the
        // user clicks `UNDO_UNSUBSCRIBE`, we will still restore the cancelled notification for the
        // sake of tangibly demonstrating to the user that the unsubscribe action was undone.
        // TODO(crbug.com/359593412): The organic notification is at this point already deleted from
        // the NotificationDatabase in response to it being closed by the developer. If we end up
        // restoring it, user interactions other than "Unsubscribe" will not work. Fix this.
        String origin = getOriginFromNotificationTag(notificationId);
        if (origin != null && sOriginsWithProvisionallyRevokedPermissions.containsKey(origin)) {
            return;
        }

        mNotificationManager.cancel(notificationId, PLATFORM_ID);
    }

    /**
     * Calls NotificationPlatformBridgeAndroid::OnNotificationClicked in native code to indicate
     * that the notification with the given parameters has been clicked on.
     *
     * @param identifyingAttributes Common attributes identifying a notification and its source.
     * @param actionIndex The index of the action button that was clicked, or -1 if not applicable.
     * @param reply User reply to a text action on the notification. Null if the user did not click
     *     on a text action or if inline replies are not supported.
     */
    private void onNotificationClicked(
            NotificationIdentifyingAttributes identifyingAttributes,
            int actionIndex,
            @Nullable String reply) {
        // After the user taps the `PRE_UNSUBSCRIBE` action on a notification, they might, in quick
        // succession, tap the content or a developer-provided action button on the same or another
        // notification (in the short time window before these notifications get hidden). Given the
        // strong indication the user may want to stop getting these notifications, resolve this
        // conflict by silently discarding the action.
        if (identifyingAttributes.origin != null
                && sOriginsWithProvisionallyRevokedPermissions.containsKey(
                        identifyingAttributes.origin)) {
            onNotificationProcessed(identifyingAttributes.notificationId);
            return;
        }

        mLastNotificationClickMs = System.currentTimeMillis();
        NotificationPlatformBridgeJni.get()
                .onNotificationClicked(
                        mNativeNotificationPlatformBridge,
                        identifyingAttributes.notificationId,
                        identifyingAttributes.notificationType,
                        identifyingAttributes.origin,
                        identifyingAttributes.scopeUrl,
                        identifyingAttributes.profileId,
                        identifyingAttributes.incognito,
                        identifyingAttributes.webApkPackage,
                        actionIndex,
                        reply);
    }

    /**
     * Calls NotificationPlatformBridgeAndroid::OnNotificationClosed in native code to indicate that
     * the notification with the given parameters has been closed.
     *
     * @param identifyingAttributes Common attributes identifying a notification and its source.
     * @param byUser Whether the notification was closed by a user gesture.
     */
    private void onNotificationClosed(
            NotificationIdentifyingAttributes identifyingAttributes, boolean byUser) {
        mActiveDeviceNotificationIds.remove(identifyingAttributes.notificationId);
        NotificationPlatformBridgeJni.get()
                .onNotificationClosed(
                        mNativeNotificationPlatformBridge,
                        identifyingAttributes.notificationId,
                        identifyingAttributes.notificationType,
                        identifyingAttributes.origin,
                        identifyingAttributes.profileId,
                        identifyingAttributes.incognito,
                        byUser);
    }

    /**
     * Called when the user clicks the `ACTION_PRE_UNSUBSCRIBE` button.
     *
     * <p>Replaces the clicked notification with a "provisionally unsubscribed" service
     * notification. While that is showing, all new notifications from the origin are suspended, but
     * the permission is only revoked once it is dismissed/okay'ed/timed out.
     *
     * @param identifyingAttributes Common attributes identifying a notification and its source.
     */
    private static void onNotificationPreUnsubcribe(
            NotificationIdentifyingAttributes identifyingAttributes) {
        // Measure both real time, which includes CPU in power-saving modes and/or display going
        // dark; and uptime, which does not.
        long taskStartRealtimeMillis = SystemClock.elapsedRealtime();
        long taskStartUptimeMillis = SystemClock.uptimeMillis();

        // The user might tap on the PRE_UNSUBSCRIBE action multiple times if they are fast and/or
        // if the system is under load and it takes some time to dispatch the broadcast intent.
        // Record how often this happens and ignore duplicate unsubscribe actions.
        boolean duplicatePreUnsubscribe =
                sOriginsWithProvisionallyRevokedPermissions.containsKey(
                        identifyingAttributes.origin);
        NotificationUmaTracker.getInstance()
                .recordIsDuplicatePreUnsubscribe(duplicatePreUnsubscribe);
        if (duplicatePreUnsubscribe) {
            assert sLastPreUnsubscribePreNativeTaskStartRealMillis >= 0;
            NotificationUmaTracker.getInstance()
                    .recordDuplicatePreUnsubscribeRealDelay(
                            taskStartRealtimeMillis
                                    - sLastPreUnsubscribePreNativeTaskStartRealMillis);
            return;
        }

        var otherNotificationsBackups = new HashMap<String, Notification>();
        sOriginsWithProvisionallyRevokedPermissions.put(
                identifyingAttributes.origin, otherNotificationsBackups);
        sLastPreUnsubscribePreNativeTaskStartRealMillis = taskStartRealtimeMillis;

        Context context = ContextUtils.getApplicationContext();
        var notificationManager = BaseNotificationManagerProxyFactory.create();
        NotificationSuspender suspender =
                new NotificationSuspender(/* profile= */ null, context, notificationManager);
        suspender.getActiveNotificationsForOrigins(
                Collections.singletonList(Uri.parse(identifyingAttributes.origin)),
                (activeNotificationsForOrigin) -> {
                    NotificationUmaTracker.getInstance()
                            .recordSuspendedNotificationCountOnUnsubscribe(
                                    activeNotificationsForOrigin.size());

                    // This may be null if the user quickly dismissed the notification after
                    // clicking "Unsubscribe" but before this handler could run.
                    Notification tappedNotification = null;
                    for (NotificationWrapper nw : activeNotificationsForOrigin) {
                        if (nw.getMetadata().id == PLATFORM_ID
                                && identifyingAttributes.notificationId.equals(
                                        nw.getMetadata().tag)) {
                            tappedNotification = nw.getNotification();
                        } else {
                            otherNotificationsBackups.put(
                                    nw.getMetadata().tag, nw.getNotification());
                        }
                    }

                    // TODO(crbug.com/360700866): This might theoretically exceed the transaction
                    // buffer size. Re-evaluate the pros/cons here once we have telemetry about the
                    // reliability of the alternative solution.
                    Bundle originalNotificationBackup = new Bundle();
                    originalNotificationBackup.putParcelable(
                            NotificationConstants.EXTRA_NOTIFICATION_BACKUP_OF_ORIGINAL,
                            tappedNotification);
                    if (tappedNotification != null
                            && tappedNotification.extras != null
                            && tappedNotification.extras.containsKey(
                                    NotificationConstants
                                            .EXTRA_ALLOW_REPORTING_AS_SPAM_IS_NOTIFICATION_WARNED)) {
                        originalNotificationBackup.putBoolean(
                                NotificationConstants
                                        .EXTRA_ALLOW_REPORTING_AS_SPAM_IS_NOTIFICATION_WARNED,
                                tappedNotification.extras.getBoolean(
                                        NotificationConstants
                                                .EXTRA_ALLOW_REPORTING_AS_SPAM_IS_NOTIFICATION_WARNED));
                    }

                    displayProvisionallyUnsubscribedNotification(
                            identifyingAttributes, originalNotificationBackup);

                    suspender.cancelNotificationsWithIds(otherNotificationsBackups.keySet());

                    NotificationUmaTracker.getInstance()
                            .recordPreUnsubscribeDuration(
                                    SystemClock.uptimeMillis() - taskStartUptimeMillis);
                });
    }

    /**
     * Called when the user clicks the `ACTION_UNDO_UNSUBSCRIBE` button on the "provisionally
     * unsubscribed" service notification.
     *
     * <p>Restores the clicked notification and all other notifications from that origin.
     *
     * @param identifyingAttributes Common attributes identifying a notification and its source.
     */
    private static void onNotificationUndoUnsubscribe(
            NotificationIdentifyingAttributes identifyingAttributes) {
        var otherNotificationsBackups =
                sOriginsWithProvisionallyRevokedPermissions.remove(identifyingAttributes.origin);
        NotificationUmaTracker.getInstance()
                .recordWasGlobalStatePreserved(
                        NotificationUmaTracker.GlobalStatePreservedActionSuffix.UNDO,
                        otherNotificationsBackups != null);

        Context context = ContextUtils.getApplicationContext();
        var notificationManager = BaseNotificationManagerProxyFactory.create();
        notificationManager.getActiveNotifications(
                (activeNotifications) -> {
                    Bundle tappedNotificationExtras =
                            findNotificationExtras(
                                    activeNotifications, identifyingAttributes.notificationId);

                    Notification notificationBackup =
                            getNotificationBackupOrCancel(
                                    tappedNotificationExtras,
                                    identifyingAttributes.notificationId,
                                    NotificationConstants.EXTRA_NOTIFICATION_BACKUP_OF_ORIGINAL);

                    if (notificationBackup != null) {
                        Notification.Builder builder =
                                Notification.Builder.recoverBuilder(context, notificationBackup);
                        builder.setTimeoutAfter(/* ms= */ 1000 * 3600 * 24 * 7);

                        displayNotificationSilently(builder, identifyingAttributes.notificationId);
                    }

                    if (otherNotificationsBackups == null) return;

                    for (var entry : otherNotificationsBackups.entrySet()) {
                        Notification.Builder builder =
                                Notification.Builder.recoverBuilder(context, entry.getValue());
                        displayNotificationSilently(builder, entry.getKey());
                    }
                });
    }

    /**
     * Called when the user clicks the `ACTION_COMMIT_UNSUBSCRIBE`,
     * `ACTION_REPORT_WARNED_NOTIFICATION_AS_SPAM`, or `ACTION_REPORT_UNWARNED_NOTIFICATION_AS_SPAM`
     * button, expressly dismisses the "provisionally unsubscribed" service notification, or if the
     * service notification times out.
     *
     * <p>Handles "unsubscribing", which in practice means resetting the permission for the origin,
     * which will delete the notification channel, issue an FCM unsubscribe request, and cancel all
     * notification, including the "Provisionally unsubscribed" service notification.
     *
     * @param identifyingAttributes Common attributes identifying a notification and its source.
     */
    private void onNotificationCommitUnsubscribe(
            NotificationIdentifyingAttributes identifyingAttributes) {
        NotificationPlatformBridgeJni.get()
                .onNotificationDisablePermission(
                        mNativeNotificationPlatformBridge,
                        identifyingAttributes.notificationId,
                        identifyingAttributes.notificationType,
                        identifyingAttributes.origin,
                        identifyingAttributes.profileId,
                        identifyingAttributes.incognito,
                        NotificationContentDetectionManager.isNotificationSuspicious(
                                identifyingAttributes.notificationId,
                                identifyingAttributes.origin));
        NotificationContentDetectionManager.removeOriginFromSuspiciousMap(
                identifyingAttributes.origin);
        var backups =
                sOriginsWithProvisionallyRevokedPermissions.remove(identifyingAttributes.origin);
        NotificationUmaTracker.getInstance()
                .recordWasGlobalStatePreserved(
                        NotificationUmaTracker.GlobalStatePreservedActionSuffix.COMMIT,
                        backups != null);
    }

    private void onNotificationReport(
            NotificationIdentifyingAttributes identifyingAttributes, String action) {
        String originNotificationId = identifyingAttributes.notificationId;
        // When the user reports as safe after tapping "Always allow", get the notification id of
        // the tapped notification. Otherwise, the user tapped report on the "Unsubscribe"
        // confirmation, which has the same notification id as the original notification.
        if (ACTION_REPORT_AS_SAFE.equals(action)
                && NotificationContentDetectionManager.sAlwaysAllowNotificationsMap.containsKey(
                        identifyingAttributes.origin)) {
            originNotificationId =
                    NotificationContentDetectionManager.sAlwaysAllowNotificationsMap.get(
                            identifyingAttributes.origin);
        }

        switch (action) {
            case ACTION_REPORT_AS_SAFE:
                NotificationPlatformBridgeJni.get()
                        .onReportNotificationAsSafe(
                                mNativeNotificationPlatformBridge,
                                originNotificationId,
                                identifyingAttributes.origin,
                                identifyingAttributes.profileId,
                                identifyingAttributes.incognito);
                return;
            case ACTION_REPORT_WARNED_NOTIFICATION_AS_SPAM:
                NotificationPlatformBridgeJni.get()
                        .onReportWarnedNotificationAsSpam(
                                mNativeNotificationPlatformBridge,
                                originNotificationId,
                                identifyingAttributes.origin,
                                identifyingAttributes.profileId,
                                identifyingAttributes.incognito);
                return;
            case ACTION_REPORT_UNWARNED_NOTIFICATION_AS_SPAM:
                NotificationPlatformBridgeJni.get()
                        .onReportUnwarnedNotificationAsSpam(
                                mNativeNotificationPlatformBridge,
                                originNotificationId,
                                identifyingAttributes.origin,
                                identifyingAttributes.profileId,
                                identifyingAttributes.incognito);
        }
    }

    private void onNotificationShowOriginalNotification(
            NotificationIdentifyingAttributes identifyingAttributes) {
        NotificationPlatformBridgeJni.get()
                .onNotificationShowOriginalNotification(
                        mNativeNotificationPlatformBridge,
                        NotificationPlatformBridge.this,
                        identifyingAttributes.origin,
                        identifyingAttributes.profileId,
                        identifyingAttributes.incognito);
    }

    /**
     * Called when the user clicks the `ACTION_ALWAYS_ALLOW` button, calls
     * `NotificationPlatformBridgeAndroid::OnNotificationAlwaysAllowFromOrigin` in native code to
     * indicate that the user decides they no longer want to receive warnings for suspicious
     * notifications that come from `origin`. Sends a confirmation notification once completed.
     *
     * @param identifyingAttributes Common attributes identifying a notification and its source.
     */
    private void onNotificationCommitAlwaysAllow(
            NotificationIdentifyingAttributes identifyingAttributes) {
        NotificationPlatformBridgeJni.get()
                .onNotificationAlwaysAllowFromOrigin(
                        mNativeNotificationPlatformBridge,
                        identifyingAttributes.notificationId,
                        identifyingAttributes.origin,
                        identifyingAttributes.profileId,
                        identifyingAttributes.incognito);
    }

    /**
     * Searches a notifications list for the given `notificationId`. Returns the notification's
     * extras Bundle. Otherwise, returns null if the notification is not found or does not have
     * extras.
     */
    static @Nullable Bundle findNotificationExtras(
            List<? extends StatusBarNotificationProxy> notifications, String notificationId) {
        for (StatusBarNotificationProxy proxy : notifications) {
            if (proxy.getId() == PLATFORM_ID && proxy.getTag().equals(notificationId)) {
                return proxy.getNotification().extras;
            }
        }
        return null;
    }

    /**
     * Retrieves the backup notification from `notificationExtras` with type matching
     * `extraNotificationBackupType` if present. If there is a backup key without a backup
     * notification, cancel the tapped notification.
     */
    static @Nullable Notification getNotificationBackupOrCancel(
            @Nullable Bundle notificationExtras,
            String notificationId,
            String extraNotificationBackupType) {
        // If the tapped notification does not have a backup key in the metadata, it is
        // not a provisionally unsubscribed notification. Likely, the user clicked
        // "Undo" twice in quick succession, and we are already done. Bail out.
        if (notificationExtras == null
                || !notificationExtras.containsKey(extraNotificationBackupType)) {
            return null;
        }

        var originalNotificationBackup =
                (Notification) notificationExtras.getParcelable(extraNotificationBackupType);

        // No backup means the original notification was quickly dismissed after the
        // user clicked "Unsubscribe". In this case we still want to cancel the
        // provisionally unsubscribed notification.
        if (originalNotificationBackup == null) {
            var notificationManager = BaseNotificationManagerProxyFactory.create();
            notificationManager.cancel(notificationId, PLATFORM_ID);
        }

        return originalNotificationBackup;
    }

    /** Displays a notification with group alert behavior set to `GROUP_ALERT_SUMMARY`. */
    static void displayNotificationSilently(
            Notification.Builder notificationBuilder, String notificationTag) {
        var notificationManager = BaseNotificationManagerProxyFactory.create();

        // Sound/vibration is controlled by NotificationChannels (as of Oreo), and
        // calling `setDefaults`, `setSounds`, `setVibration` has no effect. These
        // "other" notifications we are restoring here are also not considered by
        // Android to "renotify" cases, so `setOnlyAlertOnce` works neither.
        //
        // However, an effective way of silencing re-showing these notifications is
        // to configure that sound/vibration be only played for the group summary.
        // This works because these notifications are put in groups by origin, but
        // every one of them marked as group children (and there is no summary).
        notificationBuilder.setGroupAlertBehavior(Notification.GROUP_ALERT_SUMMARY);

        notificationManager.notify(
                new NotificationWrapper(
                        notificationBuilder.build(),
                        new NotificationMetadata(
                                NotificationUmaTracker.SystemNotificationType.SITES,
                                /* notificationTag= */ notificationTag,
                                /* notificationId= */ PLATFORM_ID)));
    }

    /** Sets param value `isSuspicious` for displaying notification for testing. */
    public void setIsSuspiciousParameterForTesting(boolean isSuspicious) {
        NotificationPlatformBridgeJni.get()
                .setIsSuspiciousParameterForTesting(
                        mNativeNotificationPlatformBridge, isSuspicious);
    }

    private TrustedWebActivityClient getTwaClient() {
        return TrustedWebActivityClient.getInstance();
    }

    private static void reportTrampolineTrackerJobCompleted(Intent intent) {
        String notificationid =
                assumeNonNull(intent.getStringExtra(NotificationConstants.EXTRA_NOTIFICATION_ID));
        TrampolineActivityTracker.getInstance().onIntentCompleted(notificationid);
    }

    @CalledByNative
    private void onNotificationProcessed(@JniType("std::string") String notificationId) {
        TrampolineActivityTracker.getInstance().onIntentCompleted(notificationId);
    }

    @NativeMethods
    interface Natives {
        void initializeNotificationPlatformBridge();

        void onNotificationClicked(
                long nativeNotificationPlatformBridgeAndroid,
                @JniType("std::string") String notificationId,
                @NotificationType int notificationType,
                @JniType("std::string") String origin,
                @JniType("std::string") String scopeUrl,
                @JniType("std::string") @Nullable String profileId,
                boolean incognito,
                @JniType("std::string") String webApkPackage,
                int actionIndex,
                @JniType("std::optional<std::u16string>") @Nullable String reply);

        void onNotificationClosed(
                long nativeNotificationPlatformBridgeAndroid,
                @JniType("std::string") String notificationId,
                @NotificationType int notificationType,
                @JniType("std::string") String origin,
                @JniType("std::string") @Nullable String profileId,
                boolean incognito,
                boolean byUser);

        void onNotificationDisablePermission(
                long nativeNotificationPlatformBridgeAndroid,
                @JniType("std::string") String notificationId,
                @NotificationType int notificationType,
                @JniType("std::string") String origin,
                @JniType("std::string") @Nullable String profileId,
                boolean incognito,
                boolean isSuspicious);

        void onNotificationShowOriginalNotification(
                long nativeNotificationPlatformBridgeAndroid,
                NotificationPlatformBridge caller,
                @JniType("std::string") String origin,
                @JniType("std::string") @Nullable String profileId,
                boolean incognito);

        void onNotificationAlwaysAllowFromOrigin(
                long nativeNotificationPlatformBridgeAndroid,
                @JniType("std::string") String notificationId,
                @JniType("std::string") String origin,
                @JniType("std::string") @Nullable String profileId,
                boolean incognito);

        void onReportNotificationAsSafe(
                long nativeNotificationPlatformBridgeAndroid,
                @JniType("std::string") String notificationId,
                @JniType("std::string") String origin,
                @JniType("std::string") @Nullable String profileId,
                boolean incognito);

        void onReportWarnedNotificationAsSpam(
                long nativeNotificationPlatformBridgeAndroid,
                @JniType("std::string") String notificationId,
                @JniType("std::string") String origin,
                @JniType("std::string") @Nullable String profileId,
                boolean incognito);

        void onReportUnwarnedNotificationAsSpam(
                long nativeNotificationPlatformBridgeAndroid,
                @JniType("std::string") String notificationId,
                @JniType("std::string") String origin,
                @JniType("std::string") @Nullable String profileId,
                boolean incognito);

        void storeCachedWebApkPackageForNotificationId(
                long nativeNotificationPlatformBridgeAndroid,
                @JniType("std::string") String notificationId,
                @JniType("std::string") String webApkPackage);

        void setIsSuspiciousParameterForTesting(
                long nativeNotificationPlatformBridgeAndroid, boolean incognito);
    }
}
