// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browserservices.metrics;

import android.content.ContentResolver;
import android.os.Environment;
import android.os.StatFs;
import android.provider.Settings;

import androidx.annotation.IntDef;

import org.chromium.base.ContextUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.browser_ui.util.ConversionUtils;
import org.chromium.components.content_settings.ContentSetting;
import org.chromium.components.webapps.WebApkDistributor;
import org.chromium.components.webapps.WebApkUpdateReason;

import java.io.File;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.List;

/**
 * Centralizes UMA data collection for WebAPKs. NOTE: Histogram names and values are defined in
 * tools/metrics/histograms/histograms.xml. Please update that file if any change is made.
 */
@NullMarked
public class WebApkUmaRecorder {
    // This enum is used to back UMA histograms, and should therefore be treated as append-only.
    @IntDef({
        GooglePlayInstallResult.SUCCESS,
        GooglePlayInstallResult.FAILED_NO_DELEGATE,
        GooglePlayInstallResult.FAILED_TO_CONNECT_TO_SERVICE,
        GooglePlayInstallResult.FAILED_CALLER_VERIFICATION_FAILURE,
        GooglePlayInstallResult.FAILED_POLICY_VIOLATION,
        GooglePlayInstallResult.FAILED_API_DISABLED,
        GooglePlayInstallResult.FAILED_REQUEST_FAILED,
        GooglePlayInstallResult.FAILED_DOWNLOAD_CANCELLED,
        GooglePlayInstallResult.FAILED_DOWNLOAD_ERROR,
        GooglePlayInstallResult.FAILED_INSTALL_ERROR,
        GooglePlayInstallResult.FAILED_INSTALL_TIMEOUT,
        GooglePlayInstallResult.REQUEST_FAILED_POLICY_DISABLED,
        GooglePlayInstallResult.REQUEST_FAILED_UNKNOWN_ACCOUNT,
        GooglePlayInstallResult.REQUEST_FAILED_NETWORK_ERROR,
        GooglePlayInstallResult.REQUSET_FAILED_RESOLVE_ERROR,
        GooglePlayInstallResult.REQUEST_FAILED_NOT_GOOGLE_SIGNED
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface GooglePlayInstallResult {
        int SUCCESS = 0;
        int FAILED_NO_DELEGATE = 1;
        int FAILED_TO_CONNECT_TO_SERVICE = 2;
        int FAILED_CALLER_VERIFICATION_FAILURE = 3;
        int FAILED_POLICY_VIOLATION = 4;
        int FAILED_API_DISABLED = 5;
        int FAILED_REQUEST_FAILED = 6;
        int FAILED_DOWNLOAD_CANCELLED = 7;
        int FAILED_DOWNLOAD_ERROR = 8;
        int FAILED_INSTALL_ERROR = 9;
        int FAILED_INSTALL_TIMEOUT = 10;
        // REQUEST_FAILED_* errors are the error codes shown in the "reason" of
        // the returned Bundle when calling installPackage() API returns false.
        int REQUEST_FAILED_POLICY_DISABLED = 11;
        int REQUEST_FAILED_UNKNOWN_ACCOUNT = 12;
        int REQUEST_FAILED_NETWORK_ERROR = 13;
        int REQUSET_FAILED_RESOLVE_ERROR = 14;
        int REQUEST_FAILED_NOT_GOOGLE_SIGNED = 15;
        int NUM_ENTRIES = 16;
    }

    public static final String HISTOGRAM_UPDATE_REQUEST_SHELL_VERSION =
            "WebApk.Update.ShellVersion";

    private static final String HISTOGRAM_LAUNCH_TO_SPLASHSCREEN_VISIBLE =
            "WebApk.Startup.Cold.ShellLaunchToSplashscreenVisible";
    private static final String HISTOGRAM_NEW_STYLE_LAUNCH_TO_SPLASHSCREEN_VISIBLE =
            "WebApk.Startup.Cold.NewStyle.ShellLaunchToSplashscreenVisible";

    public static final int WEBAPK_OPEN_LAUNCH_SUCCESS = 0;
    // Obsolete: WEBAPK_OPEN_NO_LAUNCH_INTENT = 1;
    public static final int WEBAPK_OPEN_ACTIVITY_NOT_FOUND = 2;

    private static final long WEBAPK_EXTRA_INSTALLATION_SPACE_BYTES =
            100 * (long) ConversionUtils.BYTES_PER_MEGABYTE; // 100 MB

    /**
     * Records the times that an update request has been queued once, twice and three times before
     * sending to WebAPK server.
     *
     * @param times representing the times that an update has been queued.
     */
    public static void recordQueuedUpdateShellVersion(int shellApkVersion) {
        RecordHistogram.recordSparseHistogram(
                HISTOGRAM_UPDATE_REQUEST_SHELL_VERSION, shellApkVersion);
    }

    /**
     * Records duration between starting the WebAPK shell until the splashscreen is shown.
     *
     * @param durationMs duration in milliseconds
     */
    public static void recordShellApkLaunchToSplashVisible(long durationMs) {
        RecordHistogram.deprecatedRecordMediumTimesHistogram(
                HISTOGRAM_LAUNCH_TO_SPLASHSCREEN_VISIBLE, durationMs);
    }

    /**
     * Records duration between starting the WebAPK shell until the shell displays the splashscreen
     * for new-style WebAPKs.
     */
    public static void recordNewStyleShellApkLaunchToSplashVisible(long durationMs) {
        RecordHistogram.deprecatedRecordMediumTimesHistogram(
                HISTOGRAM_NEW_STYLE_LAUNCH_TO_SPLASHSCREEN_VISIBLE, durationMs);
    }

    /** Records the notification permission status for a WebAPK. */
    public static void recordNotificationPermissionStatus(@ContentSetting int settingValue) {
        RecordHistogram.recordEnumeratedHistogram(
                "WebApk.Notification.Permission.Status2",
                settingValue,
                ContentSetting.NUM_SETTINGS);
    }

    /** Records the notification permission request result for a WebAPK. */
    public static void recordNotificationPermissionRequestResult(@ContentSetting int settingValue) {
        RecordHistogram.recordEnumeratedHistogram(
                "WebApk.Notification.PermissionRequestResult",
                settingValue,
                ContentSetting.NUM_SETTINGS);
    }

    /**
     * Records whether installing a WebAPK from Google Play succeeded. If not, records the reason
     * that the install failed.
     */
    public static void recordGooglePlayInstallResult(@GooglePlayInstallResult int result) {
        RecordHistogram.recordEnumeratedHistogram(
                "WebApk.Install.GooglePlayInstallResult",
                result,
                GooglePlayInstallResult.NUM_ENTRIES);
    }

    /** Records the error code if installing a WebAPK via Google Play fails. */
    public static void recordGooglePlayInstallErrorCode(int errorCode) {
        // Don't use an enumerated histogram as there are > 30 potential error codes. In practice,
        // a given client will always get the same error code.
        RecordHistogram.recordSparseHistogram(
                "WebApk.Install.GooglePlayErrorCode", Math.min(errorCode, 10000));
    }

    /**
     * Records whether updating a WebAPK from Google Play succeeded. If not, records the reason
     * that the update failed.
     */
    public static void recordGooglePlayUpdateResult(@GooglePlayInstallResult int result) {
        RecordHistogram.recordEnumeratedHistogram(
                "WebApk.Update.GooglePlayUpdateResult",
                result,
                GooglePlayInstallResult.NUM_ENTRIES);
    }

    /** Records the duration of a WebAPK session (from launch/foreground to background). */
    public static void recordWebApkSessionDuration(
            @WebApkDistributor int distributor, long duration) {
        RecordHistogram.recordLongTimesHistogram(
                "WebApk.Session.TotalDuration3." + getWebApkDistributorUmaSuffix(distributor),
                duration);
    }

    /** Records the current Shell APK version. */
    public static void recordShellApkVersion(
            int shellApkVersion, @WebApkDistributor int distributor) {
        RecordHistogram.recordSparseHistogram(
                "WebApk.ShellApkVersion2." + getWebApkDistributorUmaSuffix(distributor),
                shellApkVersion);
    }

    private static String getWebApkDistributorUmaSuffix(@WebApkDistributor int distributor) {
        switch (distributor) {
            case WebApkDistributor.BROWSER:
                return "Browser";
            case WebApkDistributor.DEVICE_POLICY:
                return "DevicePolicy";
            default:
                return "Other";
        }
    }

    /** Records number of unique origins for WebAPKs in WebappRegistry */
    public static void recordWebApksCount(int count) {
        RecordHistogram.recordCount100Histogram("WebApk.WebappRegistry.NumberOfOrigins", count);
    }

    // LINT.IfChange(WebApkUpdateReason)
    // This enum is used to back UMA histograms, and should therefore be treated as append-only.
    @IntDef({
        UpdateReason.NONE,
        UpdateReason.OLD_SHELL_APK,
        UpdateReason.PRIMARY_ICON_HASH_DIFFERS,
        UpdateReason.PRIMARY_ICON_MASKABLE_DIFFERS,
        UpdateReason.SPLASH_ICON_HASH_DIFFERS,
        UpdateReason.SCOPE_DIFFERS,
        UpdateReason.START_URL_DIFFERS,
        UpdateReason.SHORT_NAME_DIFFERS,
        UpdateReason.NAME_DIFFERS,
        UpdateReason.BACKGROUND_COLOR_DIFFERS,
        UpdateReason.THEME_COLOR_DIFFERS,
        UpdateReason.ORIENTATION_DIFFERS,
        UpdateReason.DISPLAY_MODE_DIFFERS,
        UpdateReason.WEB_SHARE_TARGET_DIFFERS,
        UpdateReason.MANUALLY_TRIGGERED,
        UpdateReason.SHORTCUTS_DIFFER,
        UpdateReason.DARK_BACKGROUND_COLOR_DIFFERS,
        UpdateReason.DARK_THEME_COLOR_DIFFERS,
        UpdateReason.PRIMARY_ICON_CHANGE_BELOW_THRESHOLD,
        UpdateReason.TOTAL,
        UpdateReason.UPDATE_NEEDED
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface UpdateReason {
        int NONE = 0;
        int OLD_SHELL_APK = 1;
        int PRIMARY_ICON_HASH_DIFFERS = 2;
        int PRIMARY_ICON_MASKABLE_DIFFERS = 3;
        int SPLASH_ICON_HASH_DIFFERS = 4;
        int SCOPE_DIFFERS = 5;
        int START_URL_DIFFERS = 6;
        int SHORT_NAME_DIFFERS = 7;
        int NAME_DIFFERS = 8;
        int BACKGROUND_COLOR_DIFFERS = 9;
        int THEME_COLOR_DIFFERS = 10;
        int ORIENTATION_DIFFERS = 11;
        int DISPLAY_MODE_DIFFERS = 12;
        int WEB_SHARE_TARGET_DIFFERS = 13;
        int MANUALLY_TRIGGERED = 14;
        int SHORTCUTS_DIFFER = 15;
        int DARK_BACKGROUND_COLOR_DIFFERS = 16;
        int DARK_THEME_COLOR_DIFFERS = 17;
        int PRIMARY_ICON_CHANGE_BELOW_THRESHOLD = 18;
        int TOTAL = 19;
        int UPDATE_NEEDED = 20;
        int NUM_ENTRIES = 21;
    }

    private static void recordMappedUpdateReason(@WebApkUpdateReason int reason) {
        @UpdateReason int mapped;
        switch (reason) {
            case WebApkUpdateReason.NONE:
                assert false : "Pass an empty list when no update is needed";
                return;
            case WebApkUpdateReason.OLD_SHELL_APK:
                mapped = UpdateReason.OLD_SHELL_APK;
                break;
            case WebApkUpdateReason.PRIMARY_ICON_HASH_DIFFERS:
                mapped = UpdateReason.PRIMARY_ICON_HASH_DIFFERS;
                break;
            case WebApkUpdateReason.PRIMARY_ICON_MASKABLE_DIFFERS:
                mapped = UpdateReason.PRIMARY_ICON_MASKABLE_DIFFERS;
                break;
            case WebApkUpdateReason.SPLASH_ICON_HASH_DIFFERS:
                mapped = UpdateReason.SPLASH_ICON_HASH_DIFFERS;
                break;
            case WebApkUpdateReason.SCOPE_DIFFERS:
                mapped = UpdateReason.SCOPE_DIFFERS;
                break;
            case WebApkUpdateReason.START_URL_DIFFERS:
                mapped = UpdateReason.START_URL_DIFFERS;
                break;
            case WebApkUpdateReason.SHORT_NAME_DIFFERS:
                mapped = UpdateReason.SHORT_NAME_DIFFERS;
                break;
            case WebApkUpdateReason.NAME_DIFFERS:
                mapped = UpdateReason.NAME_DIFFERS;
                break;
            case WebApkUpdateReason.BACKGROUND_COLOR_DIFFERS:
                mapped = UpdateReason.BACKGROUND_COLOR_DIFFERS;
                break;
            case WebApkUpdateReason.THEME_COLOR_DIFFERS:
                mapped = UpdateReason.THEME_COLOR_DIFFERS;
                break;
            case WebApkUpdateReason.ORIENTATION_DIFFERS:
                mapped = UpdateReason.ORIENTATION_DIFFERS;
                break;
            case WebApkUpdateReason.DISPLAY_MODE_DIFFERS:
                mapped = UpdateReason.DISPLAY_MODE_DIFFERS;
                break;
            case WebApkUpdateReason.WEB_SHARE_TARGET_DIFFERS:
                mapped = UpdateReason.WEB_SHARE_TARGET_DIFFERS;
                break;
            case WebApkUpdateReason.MANUALLY_TRIGGERED:
                mapped = UpdateReason.MANUALLY_TRIGGERED;
                break;
            case WebApkUpdateReason.SHORTCUTS_DIFFER:
                mapped = UpdateReason.SHORTCUTS_DIFFER;
                break;
            case WebApkUpdateReason.DARK_BACKGROUND_COLOR_DIFFERS:
                mapped = UpdateReason.DARK_BACKGROUND_COLOR_DIFFERS;
                break;
            case WebApkUpdateReason.DARK_THEME_COLOR_DIFFERS:
                mapped = UpdateReason.DARK_THEME_COLOR_DIFFERS;
                break;
            case WebApkUpdateReason.PRIMARY_ICON_CHANGE_BELOW_THRESHOLD:
                mapped = UpdateReason.PRIMARY_ICON_CHANGE_BELOW_THRESHOLD;
                break;
            default:
                assert false : "Unknown WebApkUpdateReason: " + reason;
                return;
        }
        recordUpdateReason(mapped);
    }

    // LINT.ThenChange(/tools/metrics/histograms/metadata/web_apk/enums.xml:WebApkUpdateReason)

    /**
     * Records baseline buckets and detected reasons for a completed WebAPK update check. Callers
     * must pass an empty list when no update is needed rather than including {@link
     * WebApkUpdateReason#NONE}.
     */
    public static void recordUpdateReasons(List<@WebApkUpdateReason Integer> reasons) {
        recordUpdateReason(UpdateReason.TOTAL);
        if (reasons.isEmpty()) {
            recordUpdateReason(UpdateReason.NONE);
            return;
        }
        recordUpdateReason(UpdateReason.UPDATE_NEEDED);
        for (@WebApkUpdateReason int reason : reasons) {
            recordMappedUpdateReason(reason);
        }
    }

    private static void recordUpdateReason(@UpdateReason int reason) {
        RecordHistogram.recordEnumeratedHistogram(
                "WebApk.Update.Reason", reason, UpdateReason.NUM_ENTRIES);
    }

    private static long getDirectorySizeInByte(@Nullable File dir) {
        if (dir == null) return 0;
        if (!dir.isDirectory()) return dir.length();

        long sizeInByte = 0;
        try {
            File[] files = dir.listFiles();
            if (files == null) return 0;
            for (File file : files) sizeInByte += getDirectorySizeInByte(file);
        } catch (SecurityException e) {
            return 0;
        }
        return sizeInByte;
    }

    /**
     * @return The available space that can be used to install WebAPK. Negative value means there is
     * less free space available than the system's minimum by the given amount.
     */
    public static long getAvailableSpaceAboveLowSpaceLimit() {
        StatFs partitionStats = new StatFs(Environment.getDataDirectory().getAbsolutePath());
        long partitionAvailableBytes = partitionStats.getAvailableBytes();
        long partitionTotalBytes = partitionStats.getTotalBytes();
        long minimumFreeBytes = getLowSpaceLimitBytes(partitionTotalBytes);

        long webApkExtraSpaceBytes = WEBAPK_EXTRA_INSTALLATION_SPACE_BYTES;
        return partitionAvailableBytes - minimumFreeBytes + webApkExtraSpaceBytes;
    }

    /**
     * @return Size of the cache directory.
     */
    public static long getCacheDirSize() {
        return getDirectorySizeInByte(ContextUtils.getApplicationContext().getCacheDir());
    }

    /** Mirror the system-derived calculation of reserved bytes and return that value. */
    private static long getLowSpaceLimitBytes(long partitionTotalBytes) {
        // Copied from android/os/storage/StorageManager.java
        final int defaultThresholdPercentage = 10;
        // Copied from android/os/storage/StorageManager.java
        final long defaultThresholdMaxBytes = 500 * ConversionUtils.BYTES_PER_MEGABYTE;
        // Copied from android/provider/Settings.java
        final String sysStorageThresholdPercentage = "sys_storage_threshold_percentage";
        // Copied from android/provider/Settings.java
        final String sysStorageThresholdMaxBytes = "sys_storage_threshold_max_bytes";

        ContentResolver resolver = ContextUtils.getApplicationContext().getContentResolver();

        // Retrieve platform-appropriate values first
        int minFreePercent =
                Settings.Global.getInt(
                        resolver, sysStorageThresholdPercentage, defaultThresholdPercentage);
        long minFreeBytes =
                Settings.Global.getLong(
                        resolver, sysStorageThresholdMaxBytes, defaultThresholdMaxBytes);

        long minFreePercentInBytes = (partitionTotalBytes * minFreePercent) / 100;

        return Math.min(minFreeBytes, minFreePercentInBytes);
    }

    private WebApkUmaRecorder() {}
}
