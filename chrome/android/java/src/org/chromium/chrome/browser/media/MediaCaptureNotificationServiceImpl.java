// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.media;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.Manifest;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ServiceInfo;
import android.os.IBinder;
import android.util.Pair;

import androidx.core.app.ActivityCompat;

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.Log;
import org.chromium.base.SplitCompatService;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.notifications.NotificationUmaTracker;
import org.chromium.chrome.browser.notifications.NotificationWrapperBuilderFactory;
import org.chromium.chrome.browser.notifications.channels.ChromeChannelDefinitions;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.MediaCaptureOverlayController;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxy;
import org.chromium.components.browser_ui.notifications.BaseNotificationManagerProxyFactory;
import org.chromium.components.browser_ui.notifications.ForegroundServiceUtils;
import org.chromium.components.browser_ui.notifications.NotificationMetadata;
import org.chromium.components.browser_ui.notifications.NotificationWrapper;
import org.chromium.components.browser_ui.notifications.NotificationWrapperBuilder;
import org.chromium.components.browser_ui.notifications.PendingIntentProvider;
import org.chromium.components.webrtc.MediaCaptureNotificationUtil;
import org.chromium.components.webrtc.MediaCaptureNotificationUtil.MediaType;
import org.chromium.content_public.browser.ContentFeatureList;
import org.chromium.content_public.browser.ContentFeatureMap;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.media.capture.ScreenCapture;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Iterator;
import java.util.List;
import java.util.Map;
import java.util.Objects;
import java.util.Set;
import java.util.TreeMap;

/** Service that creates/destroys the WebRTC notification when media capture starts/stops. */
@NullMarked
public class MediaCaptureNotificationServiceImpl extends SplitCompatService.Impl {
    private static final String TAG = "MediaCapture";
    private static final String ACTION_MEDIA_CAPTURE_UPDATE =
            "org.chromium.chrome.browser.media.SCREEN_CAPTURE_UPDATE";
    private static final String ACTION_SCREEN_CAPTURE_STOP =
            "org.chromium.chrome.browser.media.SCREEN_CAPTURE_STOP";

    private static final String NOTIFICATION_NAMESPACE = "MediaCaptureNotificationService";

    private static final String NOTIFICATION_ID_EXTRA = "NotificationId";
    private static final String NOTIFICATION_MEDIA_IS_INCOGNITO = "NotificationIsIncognito";
    private static final String NOTIFICATION_MEDIA_TYPE_EXTRA = "NotificationMediaType";
    private static final String NOTIFICATION_MEDIA_URL_EXTRA = "NotificationMediaUrl";

    private BaseNotificationManagerProxy mNotificationManager;
    private SharedPreferencesManager mSharedPreferences;
    private final TreeMap<Integer, Set<@MediaType Integer>> mNotificationsType = new TreeMap<>();
    private final Map<Integer, @Nullable String> mNotificationsUrl = new HashMap<>();
    private final List<Pair<Integer, NotificationWrapper>> mNotifications = new ArrayList<>();

    private boolean mStartedForegroundService;
    private int mForgroundServiceType;

    @Initializer
    @Override
    public void onCreate() {
        mNotificationManager = BaseNotificationManagerProxyFactory.create();
        mSharedPreferences = ChromeSharedPreferences.getInstance();
        super.onCreate();
    }

    /**
     * @param notificationId Unique id of the notification.
     * @param mediaTypes Media types of the notification.
     * @param url URL the notification attributes the media usage to.
     * @return Whether the existing notification for {@code notificationId} differs from the given
     *     media types or URL and therefore has to be rebuilt.
     */
    private boolean doesNotificationNeedUpdate(
            int notificationId, Set<@MediaType Integer> mediaTypes, @Nullable String url) {
        return !mediaTypes.equals(mNotificationsType.get(notificationId))
                || !Objects.equals(url, mNotificationsUrl.get(notificationId));
    }

    /**
     * @param notificationId Unique id of the notification.
     * @return Whether the notification has already been created for the provided notification id.
     */
    private boolean doesNotificationExist(int notificationId) {
        return mNotificationsType.containsKey(notificationId);
    }

    @Override
    public int onStartCommand(@Nullable Intent intent, int flags, int startId) {
        if (intent == null || intent.getExtras() == null) {
            // This is a clean-up request, e.g. from clearMediaNotifications() during deferred
            // startup, or a sticky restart after the process was killed. Media capture may have
            // already started in this process before the request is handled, so only clean up
            // notifications that this service does not own. Stopping the service here would
            // otherwise tear down an active foreground service (and its notification), which
            // breaks background media capturing for the ongoing capture session.
            cancelStaleWebRtcNotifications();
            if (mNotificationsType.isEmpty()) {
                getService().stopSelf(startId);
            }
        } else {
            String action = intent.getAction();
            int notificationId = intent.getIntExtra(NOTIFICATION_ID_EXTRA, Tab.INVALID_TAB_ID);
            ArrayList<Integer> mediaTypesList =
                    intent.getIntegerArrayListExtra(NOTIFICATION_MEDIA_TYPE_EXTRA);
            Set<@MediaType Integer> mediaTypes =
                    mediaTypesList != null ? new HashSet<>(mediaTypesList) : new HashSet<>();
            String url = intent.getStringExtra(NOTIFICATION_MEDIA_URL_EXTRA);
            boolean isIncognito = intent.getBooleanExtra(NOTIFICATION_MEDIA_IS_INCOGNITO, false);

            if (ACTION_MEDIA_CAPTURE_UPDATE.equals(action)) {
                updateNotification(notificationId, mediaTypes, url, isIncognito, startId);
            } else if (ACTION_SCREEN_CAPTURE_STOP.equals(action)) {
                // Notify native to stop capture when the STOP button in notification
                // is clicked.
                final int tabId = getTabIdFromNotificationId(notificationId);
                final Tab tab = TabWindowManagerSingleton.getInstance().getTabById(tabId);
                if (tab != null) {
                    // TODO(crbug.com/487666920): Revisit when support for multiple media capture
                    // sessions is permitted.
                    Set<@MediaType Integer> activeMediaTypes =
                            mNotificationsType.get(notificationId);
                    boolean isTabCapture =
                            activeMediaTypes != null
                                    && activeMediaTypes.contains(MediaType.TAB_CAPTURE);
                    boolean isDisplayCapture =
                            activeMediaTypes == null
                                    || activeMediaTypes.contains(MediaType.SCREEN_CAPTURE)
                                    || activeMediaTypes.contains(MediaType.WINDOW_CAPTURE);

                    if (isTabCapture) {
                        MediaCaptureDevicesDispatcherAndroid.notifyTabCapturingStopped(
                                tab.getWebContents());
                    }
                    if (isDisplayCapture) {
                        MediaCaptureDevicesDispatcherAndroid.notifyDisplayMediaStopped(
                                tab.getWebContents());
                    }
                }
            }
        }
        return super.onStartCommand(intent, flags, startId);
    }

    /**
     * Cancel all previously existing notifications. Essential while doing a clean start (may be
     * after a browser crash which caused old notifications to exist).
     */
    private void cancelPreviousWebRtcNotifications() {
        Set<String> notificationIds =
                mSharedPreferences.readStringSet(
                        ChromePreferenceKeys.MEDIA_WEBRTC_NOTIFICATION_IDS, null);
        if (notificationIds == null) return;
        Iterator<String> iterator = notificationIds.iterator();
        while (iterator.hasNext()) {
            // When background media capturing is enabled, this operation is a no-op because the
            // foreground service handles notification updates. We avoid calling
            // isBackgroundMediaCapturingEnabled() here because this code may execute during early
            // startup before the JNI library is initialized.
            mNotificationManager.cancel(NOTIFICATION_NAMESPACE, Integer.parseInt(iterator.next()));
        }
        mSharedPreferences.removeKey(ChromePreferenceKeys.MEDIA_WEBRTC_NOTIFICATION_IDS);
    }

    /**
     * Cancel notifications left over from a previous browser process, while keeping the ones that
     * are owned by this service instance. The service runs in the browser process, so any
     * notification id tracked in {@link #mNotificationsType} was created by the current process and
     * is still in use.
     */
    private void cancelStaleWebRtcNotifications() {
        Set<String> notificationIds =
                mSharedPreferences.readStringSet(
                        ChromePreferenceKeys.MEDIA_WEBRTC_NOTIFICATION_IDS, null);
        if (notificationIds == null) return;
        Set<String> activeNotificationIds = new HashSet<>();
        for (String id : notificationIds) {
            int notificationId = Integer.parseInt(id);
            if (doesNotificationExist(notificationId)) {
                activeNotificationIds.add(id);
                continue;
            }
            mNotificationManager.cancel(NOTIFICATION_NAMESPACE, notificationId);
        }
        if (activeNotificationIds.isEmpty()) {
            mSharedPreferences.removeKey(ChromePreferenceKeys.MEDIA_WEBRTC_NOTIFICATION_IDS);
        } else {
            mSharedPreferences.writeStringSet(
                    ChromePreferenceKeys.MEDIA_WEBRTC_NOTIFICATION_IDS, activeNotificationIds);
        }
    }

    /**
     * Updates the existing notification or creates one if none exist for the provided
     * notificationId and mediaTypes.
     *
     * @param notificationId Unique id of the notification.
     * @param mediaTypes Media types of the notification.
     * @param url Url of the current webrtc call.
     * @param startId Id for the service start request
     */
    private void updateNotification(
            int notificationId,
            Set<@MediaType Integer> mediaTypes,
            @Nullable String url,
            boolean isIncognito,
            int startId) {
        Set<@MediaType Integer> liveMediaTypes = refreshMediaTypes(notificationId, mediaTypes);
        if (doesNotificationExist(notificationId)
                && !doesNotificationNeedUpdate(notificationId, liveMediaTypes, url)) {
            return;
        }
        boolean hasActiveMediaTypes = !liveMediaTypes.isEmpty();
        destroyNotification(notificationId, hasActiveMediaTypes);
        if (hasActiveMediaTypes) {
            createNotification(notificationId, liveMediaTypes, url, isIncognito);
        }
        if (mNotificationsType.isEmpty()) {
            getService().stopSelf(startId);
        }
    }

    /**
     * Replaces the {@code mediaTypes} snapshot from an incoming {@link
     * #ACTION_MEDIA_CAPTURE_UPDATE} intent with the live capture state of the tab's {@link
     * WebContents}.
     *
     * <p>{@link #updateMediaNotificationForTab} dispatches {@code startService(intent)}
     * asynchronously with a point-in-time snapshot of {@code mediaTypes}. When multiple streams
     * tear down at the end of a call or switch capture targets, an earlier update intent can arrive
     * on the UI thread after the stream state or {@link WebContents} lifecycle has already changed.
     * Replacing the snapshot with the live {@link WebContents} state can also add types that were
     * not in {@code mediaTypes}.
     *
     * <p>An empty {@code mediaTypes} input is trusted and passed through. If the tab is missing or
     * its {@link WebContents} is destroyed, returns an empty set (caveat: a tab in the undo-close
     * window is not found by {@code getTabById()} while it may still be capturing). This keeps the
     * path JNI-free when a redelivered intent arrives before native is loaded. Guarded by {@link
     * ChromeFeatureList#MEDIA_CAPTURE_NOTIFICATION_REFRESH_MEDIA_TYPES} as a kill switch.
     */
    private static Set<@MediaType Integer> refreshMediaTypes(
            int notificationId, Set<@MediaType Integer> mediaTypes) {
        if (mediaTypes.isEmpty()
                || !ChromeFeatureList.sMediaCaptureNotificationRefreshMediaTypes.isEnabled()) {
            return mediaTypes;
        }
        final int tabId = getTabIdFromNotificationId(notificationId);
        final Tab tab = TabWindowManagerSingleton.getInstance().getTabById(tabId);
        WebContents webContents = tab != null ? tab.getWebContents() : null;
        if (webContents == null || webContents.isDestroyed()) {
            return new HashSet<>();
        }
        return getMediaTypes(webContents);
    }

    private static boolean hasCapturingMediaType(@Nullable Set<@MediaType Integer> mediaTypes) {
        if (mediaTypes == null) {
            return false;
        }
        for (@MediaType int type : mediaTypes) {
            if (MediaCaptureNotificationUtil.isCapture(type)) {
                return true;
            }
        }
        return false;
    }

    /**
     * Attempts to stop the media capture overlay for a given tab.
     *
     * @param tabId Id of the tab to stop media capture for.
     */
    private void tryStopMediaCapture(int tabId) {
        // Closing a window that is actively screen sharing can cause the tab's WebContents or its
        // TopLevelNativeWindow to be destroyed or detached before the tab is fully removed from
        // TabWindowManager.
        Tab tab = TabWindowManagerSingleton.getInstance().getTabById(tabId);
        if (tab == null) return;

        WebContents webContents = tab.getWebContents();
        if (webContents == null) return;

        WindowAndroid window = webContents.getTopLevelNativeWindow();
        if (window == null) return;

        MediaCaptureOverlayController overlayController =
                MediaCaptureOverlayController.from(window);
        if (overlayController == null) return;

        overlayController.stopCapture(tab);
    }

    /**
     * Destroys the notification for the id notificationId.
     *
     * @param notificationId Unique id of the notification.
     * @param hasActiveMediaTypes Whether the tab still has active media types and will immediately
     *     recreate the notification.
     */
    private void destroyNotification(int notificationId, boolean hasActiveMediaTypes) {
        if (doesNotificationExist(notificationId)) {
            final var oldMediaTypes = mNotificationsType.get(notificationId);
            if (hasCapturingMediaType(oldMediaTypes)) {
                final int tabId = getTabIdFromNotificationId(notificationId);
                tryStopMediaCapture(tabId);
            }
            mNotificationsType.remove(notificationId);
            mNotificationsUrl.remove(notificationId);
            if (isBackgroundMediaCapturingEnabled()) {
                int lastIndex = mNotifications.size() - 1;
                boolean isRemovingLatestNotification =
                        lastIndex >= 0 && mNotifications.get(lastIndex).first == notificationId;
                mNotifications.removeIf(
                        notificationEntry -> notificationEntry.first == notificationId);
                if (!hasActiveMediaTypes) {
                    if (mNotifications.isEmpty()) {
                        if (!TabSharingUiManager.getInstance().isSharing()) {
                            stopForegroundService();
                        }
                    } else if (isRemovingLatestNotification
                            || mForgroundServiceType != getRequiredForegroundServiceType()) {
                        // 1. For large screen device, we use the previous notification to
                        //    update foreground service when the latest notification is
                        //    going to be removed.
                        // 2. Update service if the current foreground type no longer matches the
                        //    required type.
                        Pair<Integer, NotificationWrapper> latest =
                                mNotifications.get(mNotifications.size() - 1);
                        startOrUpdateForegroundService(latest.first, latest.second);
                    }
                }
            } else {
                // When background media capturing is enabled, the notification lifecycle is managed
                // by the foreground service. If disabled, we have to cancel the notification
                // manually.
                mNotificationManager.cancel(NOTIFICATION_NAMESPACE, notificationId);
            }
            updateSharedPreferencesEntry(notificationId, true);
        }
    }

    private @MediaType int getPrimaryMediaType(Set<@MediaType Integer> mediaTypes) {
        // We preferentially put the tab/window/screen capture types first because they need a stop
        // intent attached to the notification. We only support one notification for desktop for
        // now, so we pick the broadest scope capture preferentially as the primary media type for
        // e.g. setting the notification text.
        if (mediaTypes.contains(MediaType.SCREEN_CAPTURE)) {
            return MediaType.SCREEN_CAPTURE;
        }
        if (mediaTypes.contains(MediaType.WINDOW_CAPTURE)) {
            return MediaType.WINDOW_CAPTURE;
        }
        if (mediaTypes.contains(MediaType.TAB_CAPTURE)) {
            return MediaType.TAB_CAPTURE;
        }
        if (mediaTypes.contains(MediaType.AUDIO_AND_VIDEO)) {
            return MediaType.AUDIO_AND_VIDEO;
        }
        if (mediaTypes.contains(MediaType.VIDEO_ONLY)) {
            return MediaType.VIDEO_ONLY;
        }
        if (mediaTypes.contains(MediaType.AUDIO_ONLY)) {
            return MediaType.AUDIO_ONLY;
        }
        return MediaType.NO_MEDIA;
    }

    private void createNotification(
            int notificationId,
            Set<@MediaType Integer> mediaTypes,
            @Nullable String url,
            boolean isIncognito) {
        final String channelId =
                hasCapturingMediaType(mediaTypes)
                        ? ChromeChannelDefinitions.ChannelId.SCREEN_CAPTURE
                        : ChromeChannelDefinitions.ChannelId.WEBRTC_CAM_AND_MIC;

        Context appContext = ContextUtils.getApplicationContext();
        NotificationWrapperBuilder builder =
                NotificationWrapperBuilderFactory.createNotificationWrapperBuilder(
                        channelId,
                        new NotificationMetadata(
                                NotificationUmaTracker.SystemNotificationType.MEDIA_CAPTURE,
                                NOTIFICATION_NAMESPACE,
                                notificationId));

        Intent tabIntent =
                IntentHandler.createTrustedBringTabToFrontIntent(
                        getTabIdFromNotificationId(notificationId),
                        IntentHandler.BringToFrontSource.NOTIFICATION);
        PendingIntentProvider contentIntent =
                tabIntent == null
                        ? null
                        : PendingIntentProvider.getActivity(
                                appContext, notificationId, tabIntent, 0);
        // Add a "Stop" button to the screen capture notification and turn the notification
        // into a high priority one.
        PendingIntent stopIntent =
                hasCapturingMediaType(mediaTypes)
                        ? buildStopCapturePendingIntent(notificationId)
                        : null;
        NotificationWrapper notification =
                MediaCaptureNotificationUtil.createNotification(
                        builder,
                        getPrimaryMediaType(mediaTypes),
                        isIncognito ? null : url,
                        appContext.getString(R.string.app_name),
                        contentIntent,
                        stopIntent);
        mNotificationsType.put(notificationId, mediaTypes);
        mNotificationsUrl.put(notificationId, url);
        if (isBackgroundMediaCapturingEnabled()) {
            // For large screen device, we use the latest notification to start or update
            // the foreground service.
            startOrUpdateForegroundService(notificationId, notification);
            mNotifications.add(new Pair<>(notificationId, notification));
        } else {
            mNotificationManager.notify(notification);
        }
        updateSharedPreferencesEntry(notificationId, false);
        NotificationUmaTracker.getInstance()
                .onNotificationShown(
                        NotificationUmaTracker.SystemNotificationType.MEDIA_CAPTURE,
                        notification.getNotification());

        if (hasCapturingMediaType(mediaTypes)) {
            final int tabId = getTabIdFromNotificationId(notificationId);
            final Tab tab = TabWindowManagerSingleton.getInstance().getTabById(tabId);
            if (tab != null) {
                WindowAndroid window =
                        assumeNonNull(tab.getWebContents()).getTopLevelNativeWindow();
                MediaCaptureOverlayController overlayController =
                        MediaCaptureOverlayController.from(window);
                if (overlayController != null) {
                    overlayController.startCapture(tab);
                }
            }
        }
    }

    private int getRequiredForegroundServiceType() {
        // Since we can only have one media notification on the large screen device at a time,
        // we use it to include all of the necessary foreground service types.
        Set<@MediaType Integer> allMediaTypes = new HashSet<>();
        for (Set<@MediaType Integer> types : mNotificationsType.values()) {
            allMediaTypes.addAll(types);
        }

        int foregroundServiceType = 0;
        if (ActivityCompat.checkSelfPermission(getService(), Manifest.permission.CAMERA)
                == PackageManager.PERMISSION_GRANTED) {
            foregroundServiceType |= ServiceInfo.FOREGROUND_SERVICE_TYPE_CAMERA;
        }
        if (ActivityCompat.checkSelfPermission(getService(), Manifest.permission.RECORD_AUDIO)
                == PackageManager.PERMISSION_GRANTED) {
            foregroundServiceType |= ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE;
        }
        if (allMediaTypes.contains(MediaType.TAB_CAPTURE)) {
            foregroundServiceType |= ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK;
            foregroundServiceType |= ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION;
        }
        if (allMediaTypes.contains(MediaType.SCREEN_CAPTURE)
                || allMediaTypes.contains(MediaType.WINDOW_CAPTURE)) {
            foregroundServiceType |= ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION;
        }
        return foregroundServiceType;
    }

    private void startOrUpdateForegroundService(
            int notificationId, NotificationWrapper notification) {
        int foregroundServiceType = getRequiredForegroundServiceType();

        // The MediaProjection token can be revoked by MediaProjection.stop(), System UI stop,
        // screen lock, or another projection starting, whereas MediaStreamCaptureIndicator only
        // updates after DesktopCapturerAndroid's next CaptureFrame() reports a permanent error, so
        // isCapturingScreen() can lag. If starting with FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION
        // throws SecurityException, retry without that type; after a fallback, mNotificationsType
        // still holds the projection types until native teardown sends the next update.
        if ((foregroundServiceType & ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION) != 0) {
            try {
                startForegroundInternal(notificationId, notification, foregroundServiceType);
                ScreenCapture.onForegroundServiceRunning(true);
                return;
            } catch (SecurityException e) {
                Log.w(
                        TAG,
                        "Unable to start foreground service with type 0x%x",
                        foregroundServiceType,
                        e);
                foregroundServiceType &= ~ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION;
            }
        }

        if (foregroundServiceType == 0) {
            stopForegroundService();
        } else {
            startForegroundInternal(notificationId, notification, foregroundServiceType);
            ScreenCapture.onForegroundServiceRunning(false);
        }
    }

    private void startForegroundInternal(
            int notificationId, NotificationWrapper notification, int foregroundServiceType) {
        ForegroundServiceUtils.getInstance()
                .startForeground(
                        getService(),
                        notificationId,
                        notification.getNotification(),
                        foregroundServiceType);
        mForgroundServiceType = foregroundServiceType;
        mStartedForegroundService = true;
    }

    private void stopForegroundService() {
        if (mStartedForegroundService) {
            ForegroundServiceUtils.getInstance()
                    .stopForeground(getService(), Service.STOP_FOREGROUND_REMOVE);
            mStartedForegroundService = false;
            mForgroundServiceType = 0;
            ScreenCapture.onForegroundServiceRunning(false);
        }
    }

    /**
     * Update shared preferences entry with ids of the visible notifications.
     *
     * @param notificationId Id of the notification.
     * @param remove Boolean describing if the notification was added or removed.
     */
    private void updateSharedPreferencesEntry(int notificationId, boolean remove) {
        Set<String> notificationIds =
                new HashSet<>(
                        mSharedPreferences.readStringSet(
                                ChromePreferenceKeys.MEDIA_WEBRTC_NOTIFICATION_IDS,
                                new HashSet<>()));
        if (remove
                && !notificationIds.isEmpty()
                && notificationIds.contains(String.valueOf(notificationId))) {
            notificationIds.remove(String.valueOf(notificationId));
        } else if (!remove) {
            notificationIds.add(String.valueOf(notificationId));
        }
        mSharedPreferences.writeStringSet(
                ChromePreferenceKeys.MEDIA_WEBRTC_NOTIFICATION_IDS, notificationIds);
    }

    @Override
    public void onDestroy() {
        cancelPreviousWebRtcNotifications();
        stopForegroundService();
        super.onDestroy();
    }

    @Override
    public boolean onUnbind(Intent intent) {
        cancelPreviousWebRtcNotifications();
        return super.onUnbind(intent);
    }

    @Override
    public @Nullable IBinder onBind(Intent intent) {
        return null;
    }

    /**
     * @param webContents the webContents for the tab. Used to query the media capture state.
     * @return A set of {@link MediaType} identifying what media is being captured.
     */
    private static Set<@MediaType Integer> getMediaTypes(@Nullable WebContents webContents) {
        Set<@MediaType Integer> mediaTypes = new HashSet<>();
        if (webContents == null) {
            return mediaTypes;
        }

        if (MediaCaptureDevicesDispatcherAndroid.isCapturingTab(webContents)) {
            mediaTypes.add(MediaType.TAB_CAPTURE);
        }

        if (MediaCaptureDevicesDispatcherAndroid.isCapturingWindow(webContents)) {
            mediaTypes.add(MediaType.WINDOW_CAPTURE);
        }

        if (MediaCaptureDevicesDispatcherAndroid.isCapturingScreen(webContents)) {
            mediaTypes.add(MediaType.SCREEN_CAPTURE);
        }

        boolean audio = MediaCaptureDevicesDispatcherAndroid.isCapturingAudio(webContents);
        boolean video = MediaCaptureDevicesDispatcherAndroid.isCapturingVideo(webContents);
        if (audio && video) {
            mediaTypes.add(MediaType.AUDIO_AND_VIDEO);
        } else if (audio) {
            mediaTypes.add(MediaType.AUDIO_ONLY);
        } else if (video) {
            mediaTypes.add(MediaType.VIDEO_ONLY);
        }

        return mediaTypes;
    }

    private static boolean shouldStartService(
            Set<@MediaType Integer> mediaTypes, int notificationId) {
        if (!mediaTypes.isEmpty()) {
            return true;
        }
        SharedPreferencesManager sharedPreferences = ChromeSharedPreferences.getInstance();
        Set<String> notificationIds =
                sharedPreferences.readStringSet(
                        ChromePreferenceKeys.MEDIA_WEBRTC_NOTIFICATION_IDS, null);
        if (notificationIds != null
                && !notificationIds.isEmpty()
                && notificationIds.contains(String.valueOf(notificationId))) {
            return true;
        }
        return false;
    }

    /**
     * Send an intent to MediaCaptureNotificationService to either create, update or destroy the
     * notification identified by tabId.
     *
     * @param tabId Unique tab id.
     * @param webContents The webContents of the tab; used to get the current media type.
     * @param url Url of the current webrtc call.
     */
    public static void updateMediaNotificationForTab(
            Context context, int tabId, @Nullable WebContents webContents, GURL url) {
        // On desktop, we currently only use a single notification for all tabs and hang all
        // foreground services off that notification.
        Set<@MediaType Integer> mediaTypes = getMediaTypes(webContents);
        final int notificationId = getNotificationIdFromTabId(tabId);
        if (!shouldStartService(mediaTypes, notificationId)) {
            return;
        }
        Intent intent = new Intent(context, MediaCaptureNotificationService.class);
        intent.setAction(ACTION_MEDIA_CAPTURE_UPDATE);
        intent.putExtra(NOTIFICATION_ID_EXTRA, notificationId);
        intent.putExtra(NOTIFICATION_MEDIA_URL_EXTRA, url.getSpec());
        intent.putIntegerArrayListExtra(NOTIFICATION_MEDIA_TYPE_EXTRA, new ArrayList<>(mediaTypes));
        Tab tab = TabWindowManagerSingleton.getInstance().getTabById(tabId);
        if (tab != null) {
            intent.putExtra(NOTIFICATION_MEDIA_IS_INCOGNITO, tab.isIncognito());
        }
        try {
            context.startService(intent);
        } catch (IllegalStateException e) {
            Log.e(TAG, "Unable to start service for update", e);
        }
    }

    /** Clear any previous media notifications. */
    public static void clearMediaNotifications() {
        SharedPreferencesManager sharedPreferences = ChromeSharedPreferences.getInstance();
        Set<String> notificationIds =
                sharedPreferences.readStringSet(
                        ChromePreferenceKeys.MEDIA_WEBRTC_NOTIFICATION_IDS, null);
        if (notificationIds == null || notificationIds.isEmpty()) return;

        Context context = ContextUtils.getApplicationContext();
        try {
            context.startService(new Intent(context, MediaCaptureNotificationService.class));
        } catch (IllegalStateException e) {
            Log.e(TAG, "Unable to start service for clear", e);
        }
    }

    /** Build PendingIntent for the actions of screen capture notification. */
    private PendingIntent buildStopCapturePendingIntent(int notificationId) {
        Intent intent = new Intent(getService(), MediaCaptureNotificationService.class);
        intent.setAction(ACTION_SCREEN_CAPTURE_STOP);
        intent.putExtra(NOTIFICATION_ID_EXTRA, notificationId);
        return PendingIntent.getService(
                ContextUtils.getApplicationContext(),
                notificationId,
                intent,
                PendingIntent.FLAG_UPDATE_CURRENT
                        | IntentUtils.getPendingIntentMutabilityFlag(false));
    }

    // The tab IDs start from 0, but the notification ID for the foreground service cannot
    // be 0. Therefore, set the notification ID to tab ID + 1.
    private static int getNotificationIdFromTabId(int tabId) {
        return tabId + 1;
    }

    private static int getTabIdFromNotificationId(int notificationId) {
        return notificationId - 1;
    }

    private static boolean isBackgroundMediaCapturingEnabled() {
        return ContentFeatureMap.isEnabled(
                ContentFeatureList.ANDROID_ENABLE_BACKGROUND_MEDIA_CAPTURING);
    }
}
