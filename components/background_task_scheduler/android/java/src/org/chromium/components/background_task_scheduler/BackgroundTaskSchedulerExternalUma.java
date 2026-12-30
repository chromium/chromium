// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.background_task_scheduler;

import androidx.annotation.VisibleForTesting;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/**
 * Helper class to allow external code (typically Chrome-specific BackgroundTaskScheduler code) to
 * report UMA.
 */
@NullMarked
public abstract class BackgroundTaskSchedulerExternalUma {
    // BackgroundTaskId defined in tools/metrics/histograms/enums.xml
    public static final int BACKGROUND_TASK_NOT_FOUND = -1;
    public static final int BACKGROUND_TASK_TEST = 0;
    public static final int BACKGROUND_TASK_OMAHA = 1;
    public static final int BACKGROUND_TASK_GCM = 2;
    public static final int BACKGROUND_TASK_NOTIFICATIONS = 3;
    public static final int BACKGROUND_TASK_WEBVIEW_MINIDUMP = 4;
    public static final int BACKGROUND_TASK_CHROME_MINIDUMP = 5;
    public static final int BACKGROUND_TASK_OFFLINE_PAGES = 6;
    public static final int BACKGROUND_TASK_OFFLINE_PREFETCH = 7;
    public static final int BACKGROUND_TASK_DOWNLOAD_SERVICE = 8;
    public static final int BACKGROUND_TASK_DOWNLOAD_CLEANUP = 9;
    public static final int BACKGROUND_TASK_WEBVIEW_VARIATIONS = 10;
    public static final int BACKGROUND_TASK_OFFLINE_CONTENT_NOTIFICATION = 11;
    public static final int BACKGROUND_TASK_WEBAPK_UPDATE = 12;
    public static final int BACKGROUND_TASK_DEPRECATED_DOWNLOAD_RESUMPTION = 13;
    public static final int BACKGROUND_TASK_FEED_REFRESH = 14;
    public static final int BACKGROUND_TASK_DEPRECATED_COMPONENT_UPDATE = 15;
    public static final int BACKGROUND_TASK_DOWNLOAD_AUTO_RESUMPTION = 18;
    public static final int BACKGROUND_TASK_ONE_SHOT_SYNC_WAKE_UP = 19;
    public static final int BACKGROUND_TASK_NOTIFICATION_SCHEDULER = 20;
    public static final int BACKGROUND_TASK_DEPRECATED_NOTIFICATION_TRIGGER = 21;
    public static final int BACKGROUND_TASK_PERIODIC_SYNC_WAKE_UP = 22;
    public static final int BACKGROUND_TASK_QUERY_TILE = 23;
    public static final int BACKGROUND_TASK_FEEDV2_REFRESH = 24;
    public static final int BACKGROUND_TASK_DOWNLOAD_LATER = 25;
    public static final int BACKGROUND_TASK_OFFLINE_MEASUREMENTS = 26;
    public static final int BACKGROUND_TASK_WEBVIEW_COMPONENT_UPDATE = 27;
    public static final int BACKGROUND_TASK_ATTRIBUTION_PROVIDER_FLUSH = 28;
    public static final int BACKGROUND_TASK_DOWNLOAD_AUTO_RESUMPTION_UNMETERED = 29;
    public static final int BACKGROUND_TASK_DOWNLOAD_AUTO_RESUMPTION_ANY_NETWORK = 30;
    public static final int BACKGROUND_TASK_NOTIFICATION_PRE_UNSUBSCRIBE = 31;
    public static final int BACKGROUND_SAFETY_HUB = 32;
    public static final int BACKGROUND_AUXILIARY_SEARCH_DONATE = 33;
    public static final int BACKGROUND_CHROME_SIGNALS_REPORTING = 34;
    public static final int BACKGROUND_UMA_UPLOAD = 35;
    public static final int BACKGROUND_UKM_UPLOAD = 36;
    public static final int BACKGROUND_DEPRECATED_DWA_UPLOAD = 37;
    public static final int BACKGROUND_DEPRECATED_PUMA_UPLOAD = 38;
    public static final int BACKGROUND_STRUCTURED_METRICS_UPLOAD = 39;
    public static final int BACKGROUND_IN_APP_UPDATE_RESTART = 40;
    public static final int BACKGROUND_GLIC_NETWORK_WARMUP = 41;
    // Keep this one at the end and increment appropriately when adding new tasks.
    public static final int BACKGROUND_TASK_COUNT = 42;

    protected BackgroundTaskSchedulerExternalUma() {}

    /**
     * Reports metrics for when a NativeBackgroundTask loads the native library.
     * @param taskId An id from {@link TaskIds}.
     * @param minimalBrowserMode Whether the task will start native in Minimal Browser Mode
     *                              (Reduced Mode) instead of Full Browser Mode.
     */
    public abstract void reportTaskStartedNative(int taskId);

    /**
     * Reports metrics of how Chrome is launched, either in minimal browser mode or as full browser,
     * as well as either cold start or warm start. See {@link
     * org.chromium.content.browser.ServicificationStartupUma} for more details.
     *
     * @param startupMode Chrome's startup mode.
     */
    public abstract void reportStartupMode(int startupMode);

    /**
     * Reports metrics for the time taken for a BackgroundTask.
     *
     * @param taskId An id from {@link TaskIds}.
     * @param taskDurationMs Time taken in milliseconds.
     */
    public abstract void reportTaskFinished(int taskId, long taskDurationMs);

    @VisibleForTesting(otherwise = VisibleForTesting.PROTECTED)
    public static int toUmaEnumValueFromTaskId(int taskId) {
        switch (taskId) {
            case TaskIds.TEST:
                return BACKGROUND_TASK_TEST;
            case TaskIds.OMAHA_JOB_ID:
                return BACKGROUND_TASK_OMAHA;
            case TaskIds.GCM_BACKGROUND_TASK_JOB_ID:
                return BACKGROUND_TASK_GCM;
            case TaskIds.NOTIFICATION_SERVICE_JOB_ID:
                return BACKGROUND_TASK_NOTIFICATIONS;
            case TaskIds.WEBVIEW_MINIDUMP_UPLOADING_JOB_ID:
                return BACKGROUND_TASK_WEBVIEW_MINIDUMP;
            case TaskIds.CHROME_MINIDUMP_UPLOADING_JOB_ID:
                return BACKGROUND_TASK_CHROME_MINIDUMP;
            case TaskIds.OFFLINE_PAGES_BACKGROUND_JOB_ID:
                return BACKGROUND_TASK_OFFLINE_PAGES;
            case TaskIds.DOWNLOAD_SERVICE_JOB_ID:
                return BACKGROUND_TASK_DOWNLOAD_SERVICE;
            case TaskIds.DOWNLOAD_CLEANUP_JOB_ID:
                return BACKGROUND_TASK_DOWNLOAD_CLEANUP;
            case TaskIds.DOWNLOAD_AUTO_RESUMPTION_JOB_ID:
                return BACKGROUND_TASK_DOWNLOAD_AUTO_RESUMPTION;
            case TaskIds.DOWNLOAD_LATER_JOB_ID:
                return BACKGROUND_TASK_DOWNLOAD_LATER;
            case TaskIds.WEBVIEW_VARIATIONS_SEED_FETCH_JOB_ID:
                return BACKGROUND_TASK_WEBVIEW_VARIATIONS;
            case TaskIds.WEBAPK_UPDATE_JOB_ID:
                return BACKGROUND_TASK_WEBAPK_UPDATE;
            case TaskIds.DEPRECATED_DOWNLOAD_RESUMPTION_JOB_ID:
                return BACKGROUND_TASK_DEPRECATED_DOWNLOAD_RESUMPTION;
            case TaskIds.FEED_REFRESH_JOB_ID:
                return BACKGROUND_TASK_FEED_REFRESH;
            case TaskIds.DEPRECATED_COMPONENT_UPDATE_JOB_ID:
                return BACKGROUND_TASK_DEPRECATED_COMPONENT_UPDATE;
            case TaskIds.BACKGROUND_SYNC_ONE_SHOT_JOB_ID:
                return BACKGROUND_TASK_ONE_SHOT_SYNC_WAKE_UP;
            case TaskIds.NOTIFICATION_SCHEDULER_JOB_ID:
                return BACKGROUND_TASK_NOTIFICATION_SCHEDULER;
            case TaskIds.DEPRECATED_NOTIFICATION_TRIGGER_JOB_ID:
                return BACKGROUND_TASK_DEPRECATED_NOTIFICATION_TRIGGER;
            case TaskIds.PERIODIC_BACKGROUND_SYNC_CHROME_WAKEUP_TASK_JOB_ID:
                return BACKGROUND_TASK_PERIODIC_SYNC_WAKE_UP;
            case TaskIds.QUERY_TILE_JOB_ID:
                return BACKGROUND_TASK_QUERY_TILE;
            case TaskIds.FEEDV2_REFRESH_JOB_ID:
                return BACKGROUND_TASK_FEEDV2_REFRESH;
            case TaskIds.WEBVIEW_COMPONENT_UPDATE_JOB_ID:
                return BACKGROUND_TASK_WEBVIEW_COMPONENT_UPDATE;
            case TaskIds.DOWNLOAD_AUTO_RESUMPTION_UNMETERED_JOB_ID:
                return BACKGROUND_TASK_DOWNLOAD_AUTO_RESUMPTION_UNMETERED;
            case TaskIds.DOWNLOAD_AUTO_RESUMPTION_ANY_NETWORK_JOB_ID:
                return BACKGROUND_TASK_DOWNLOAD_AUTO_RESUMPTION_ANY_NETWORK;
            case TaskIds.NOTIFICATION_SERVICE_PRE_UNSUBSCRIBE_JOB_ID:
                return BACKGROUND_TASK_NOTIFICATION_PRE_UNSUBSCRIBE;
            case TaskIds.SAFETY_HUB_JOB_ID:
                return BACKGROUND_SAFETY_HUB;
            case TaskIds.AUXILIARY_SEARCH_DONATE_JOB_ID:
                return BACKGROUND_AUXILIARY_SEARCH_DONATE;
            case TaskIds.CHROME_SIGNALS_REPORTING_JOB_ID:
                return BACKGROUND_CHROME_SIGNALS_REPORTING;
            case TaskIds.UMA_UPLOAD_JOB_ID:
                return BACKGROUND_UMA_UPLOAD;
            case TaskIds.UKM_UPLOAD_JOB_ID:
                return BACKGROUND_UKM_UPLOAD;
            case TaskIds.DEPRECATED_DWA_UPLOAD_JOB_ID:
                return BACKGROUND_DEPRECATED_DWA_UPLOAD;
            case TaskIds.DEPRECATED_PUMA_UPLOAD_JOB_ID:
                return BACKGROUND_DEPRECATED_PUMA_UPLOAD;
            case TaskIds.STRUCTURED_METRICS_UPLOAD_JOB_ID:
                return BACKGROUND_STRUCTURED_METRICS_UPLOAD;
            case TaskIds.IN_APP_UPDATE_RESTART_JOB_ID:
                return BACKGROUND_IN_APP_UPDATE_RESTART;
            case TaskIds.GLIC_NETWORK_WARMUP_JOB_ID:
                return BACKGROUND_GLIC_NETWORK_WARMUP;
        }
        // Returning a value that is not expected to ever be reported.
        return BACKGROUND_TASK_NOT_FOUND;
    }

    /**
     * Keep this in sync with TaskType variant in
     * //tools/metrics/histograms/metadata/android/histograms.xml.
     * @return The histogram pattern to be used for the given {@code taskId}.
     */
    @VisibleForTesting(otherwise = VisibleForTesting.PROTECTED)
    public @Nullable String getHistogramPatternForTaskId(int taskId) {
        switch (taskId) {
            case TaskIds.TEST:
                return "Test";
            case TaskIds.OMAHA_JOB_ID:
                return "Omaha";
            case TaskIds.GCM_BACKGROUND_TASK_JOB_ID:
                return "Gcm";
            case TaskIds.NOTIFICATION_SERVICE_JOB_ID:
                return "NotificationService";
            case TaskIds.WEBVIEW_MINIDUMP_UPLOADING_JOB_ID:
                return "WebviewMinidumpUploading";
            case TaskIds.CHROME_MINIDUMP_UPLOADING_JOB_ID:
                return "ChromeMinidumpUploading";
            case TaskIds.OFFLINE_PAGES_BACKGROUND_JOB_ID:
                return "OfflinePages";
            case TaskIds.DOWNLOAD_SERVICE_JOB_ID:
                return "DownloadService";
            case TaskIds.DOWNLOAD_CLEANUP_JOB_ID:
                return "DownloadCleanup";
            case TaskIds.DOWNLOAD_AUTO_RESUMPTION_JOB_ID:
                return "DownloadAutoResumption";
            case TaskIds.DOWNLOAD_LATER_JOB_ID:
                return "DownloadLater";
            case TaskIds.WEBVIEW_VARIATIONS_SEED_FETCH_JOB_ID:
                return "WebviewVariationsSeedFetch";
            case TaskIds.WEBAPK_UPDATE_JOB_ID:
                return "WebApkUpdate";
            case TaskIds.DEPRECATED_DOWNLOAD_RESUMPTION_JOB_ID:
                return "DeprecatedDownloadResumption";
            case TaskIds.FEED_REFRESH_JOB_ID:
                return "FeedRefresh";
            case TaskIds.DEPRECATED_COMPONENT_UPDATE_JOB_ID:
                return "ComponentUpdate";
            case TaskIds.BACKGROUND_SYNC_ONE_SHOT_JOB_ID:
                return "BackgroundSyncOneShot";
            case TaskIds.NOTIFICATION_SCHEDULER_JOB_ID:
                return "NotificationScheduler";
            case TaskIds.DEPRECATED_NOTIFICATION_TRIGGER_JOB_ID:
                return "NotificationTrigger";
            case TaskIds.PERIODIC_BACKGROUND_SYNC_CHROME_WAKEUP_TASK_JOB_ID:
                return "PeriodicBackgroundSyncChromeWakeup";
            case TaskIds.QUERY_TILE_JOB_ID:
                return "QueryTile";
            case TaskIds.FEEDV2_REFRESH_JOB_ID:
                return "FeedV2Refresh";
            case TaskIds.WEBVIEW_COMPONENT_UPDATE_JOB_ID:
                return "WebviewComponentUpdate";
            case TaskIds.DOWNLOAD_AUTO_RESUMPTION_UNMETERED_JOB_ID:
                return "DownloadAutoResumptionUnmetered";
            case TaskIds.DOWNLOAD_AUTO_RESUMPTION_ANY_NETWORK_JOB_ID:
                return "DownloadAutoResumptionAnyNetwork";
            case TaskIds.NOTIFICATION_SERVICE_PRE_UNSUBSCRIBE_JOB_ID:
                return "NotificationServicePreUnsubscribe";
            case TaskIds.SAFETY_HUB_JOB_ID:
                return "SafetyHub";
            case TaskIds.AUXILIARY_SEARCH_DONATE_JOB_ID:
                return "AuxiliarySearchDonate";
            case TaskIds.CHROME_SIGNALS_REPORTING_JOB_ID:
                return "ChromeSignalsReporting";
            case TaskIds.UMA_UPLOAD_JOB_ID:
                return "UmaUpload";
            case TaskIds.UKM_UPLOAD_JOB_ID:
                return "UkmUpload";
            case TaskIds.DEPRECATED_DWA_UPLOAD_JOB_ID:
                return "DwaUpload";
            case TaskIds.DEPRECATED_PUMA_UPLOAD_JOB_ID:
                return "PumaUpload";
            case TaskIds.STRUCTURED_METRICS_UPLOAD_JOB_ID:
                return "StructuredMetricsUpload";
            case TaskIds.IN_APP_UPDATE_RESTART_JOB_ID:
                return "InAppUpdateRestart";
            case TaskIds.GLIC_NETWORK_WARMUP_JOB_ID:
                return "GlicNetworkWarmup";
        }
        assert false;
        return null;
    }
}
