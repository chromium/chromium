// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization.theme.daily_refresh;

import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType.THEME_COLLECTION;

import android.content.Context;
import android.graphics.Bitmap;

import androidx.annotation.ColorInt;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.TimeUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorInfo.NtpThemeColorId;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.CustomBackgroundInfo;
import org.chromium.chrome.browser.ntp_customization.theme.upload_image.BackgroundImageInfo;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataColor;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataManager;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataThemeCollection;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.PlatformType;

import java.util.concurrent.Executor;

@NullMarked
/** Handles the daily refresh of a customized NTP's background color or image. */
public class NtpThemeDailyRefreshManager {
    private static @Nullable NtpThemeDailyRefreshManager sInstanceForTesting;

    /** Static class that implements the initialization-on-demand holder idiom. */
    private static class LazyHolder {
        static final NtpThemeDailyRefreshManager sInstance = new NtpThemeDailyRefreshManager();
    }

    private boolean mIsDailyUpdateApplied;
    // Whether a due daily refresh of a theme collection should be skipped because the next image
    // hasn't been completely prefetched, e.g., the fetch failed or the process was killed before it
    // completed.
    private boolean mShouldSkipDailyRefreshForThemeCollection;
    private @Nullable Long mLastDailyUpdateTimestamp;
    private @Nullable @NtpThemeColorId Integer mNtpThemeColorId;

    /** Returns the singleton instance of NtpThemeDailyUpdateManager. */
    public static NtpThemeDailyRefreshManager getInstance() {
        if (sInstanceForTesting != null) {
            return sInstanceForTesting;
        }
        return NtpThemeDailyRefreshManager.LazyHolder.sInstance;
    }

    @VisibleForTesting
    public NtpThemeDailyRefreshManager() {}

    /**
     * Get the updated NtpThemeColorId if daily refresh is applied, otherwise the color ID saved in
     * the SharedPreference. This method should be called if the NTP theme type is Chrome Color.
     */
    public @NtpThemeColorId int getNtpThemeColorIdForChromeColorTheme() {
        if (mIsDailyUpdateApplied && mNtpThemeColorId != null) {
            return mNtpThemeColorId;
        }

        return NtpCustomizationUtils.getNtpThemeColorIdFromSharedPreference();
    }

    /**
     * Get the primary theme color for a theme collection. If a daily refresh has been applied, it
     * retrieves the color for the refreshed theme.
     */
    public @Nullable @ColorInt Integer getNtpThemeColorForThemeCollection() {
        if (mIsDailyUpdateApplied) {
            return NtpCustomizationUtils
                    .getDailyRefreshCustomizedPrimaryColorFromSharedPreference();
        }

        return NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference();
    }

    /**
     * Gets the background image info for a theme collection. If a daily refresh has been applied,
     * it retrieves the info for the refreshed theme's image.
     */
    public @Nullable BackgroundImageInfo getNtpBackgroundImageInfoForThemeCollection() {
        if (mIsDailyUpdateApplied) {
            return NtpCustomizationUtils.readDailyRefreshNtpBackgroundImageInfo();
        }

        return NtpCustomizationUtils.readNtpBackgroundImageInfo();
    }

    /**
     * Reads the background image bitmap for a theme collection. If a daily refresh has been
     * applied, it reads the image for the refreshed theme.
     *
     * @param callback The callback to notice when the image is loaded.
     * @param executor The executor for the loading task.
     * @param profileBaseName The base name of the profile which owns the image.
     */
    public void readNtpBackgroundImageForThemeCollection(
            Callback<@Nullable Bitmap> callback, Executor executor, String profileBaseName) {
        if (mIsDailyUpdateApplied) {
            NtpCustomizationUtils.readDailyRefreshNtpBackgroundImage(
                    callback, executor, profileBaseName);
            return;
        }

        NtpCustomizationUtils.readNtpBackgroundImage(
                callback,
                executor,
                NtpCustomizationUtils.getBackgroundImageFilePathFromSharedPreference(),
                profileBaseName);
    }

    /**
     * Gets the custom background info for a theme collection. If a daily refresh has been applied,
     * it retrieves the info for the refreshed theme.
     */
    public @Nullable CustomBackgroundInfo getNtpCustomBackgroundInfoForThemeCollection() {
        if (mIsDailyUpdateApplied) {
            return NtpCustomizationUtils.getDailyRefreshCustomBackgroundInfoFromSharedPreference();
        }

        return NtpCustomizationUtils.getCustomBackgroundInfoFromSharedPreference();
    }

    /**
     * Returns the file ID hash for a theme collection image, or null when theme sync is off.
     *
     * <p>If a daily refresh just rotated to a new image, the saved path is still the old image, so
     * this hashes the new image's URL. Otherwise, it reads the hash from the saved path.
     *
     * @param customBackgroundInfo The current {@link CustomBackgroundInfo}. Already points to the
     *     new image during a daily refresh.
     */
    public @Nullable String getNtpBackgroundImageFileIdHashForThemeCollection(
            CustomBackgroundInfo customBackgroundInfo) {
        if (!NtpCustomizationUtils.isNTPCustomizationSyncEnabled()) return null;

        if (mIsDailyUpdateApplied) {
            return NtpCustomizationUtils.getFileIdHashFromUrl(customBackgroundInfo.backgroundUrl);
        }

        return NtpCustomizationUtils.getFileIdHashFromFilePath(
                NtpCustomizationUtils.getBackgroundImageFilePathFromSharedPreference());
    }

    /**
     * Returns the next color ID if daily refresh is enabled and hasn't been updated within 24
     * hours.
     *
     * @param currentColorId The current color ID.
     */
    @VisibleForTesting
    public @NtpThemeColorId int maybeApplyDailyRefreshForChromeColor(
            @NtpThemeColorId int currentColorId) {
        if (!isDailyRefreshEnabled(NtpBackgroundType.CHROME_COLOR)) {
            return currentColorId;
        }

        return applyDailyRefreshForChromeColorTheme(currentColorId);
    }

    /**
     * Checks if daily refresh for a theme collection should be applied and updates the status if
     * needed. The refresh is only applied if the next image has been prefetched. The daily refresh
     * info is only saved after the image file has been completely written. Otherwise, the refresh
     * is skipped and the next image is fetched at deferred startup.
     */
    @VisibleForTesting
    public void maybeApplyDailyRefreshForThemeCollection() {
        if (!isDailyRefreshEnabled(THEME_COLLECTION)) {
            return;
        }

        // The refresh is skipped if the next image hasn't been prefetched, e.g., the fetch failed,
        // or the process was killed or the write failed before the image file was completely
        // written, since the daily refresh info is only saved after the image file. The current
        // image is kept. The timestamp is still updated so that the daily refresh isn't applied
        // later in this process, after the activity theme and the NTP background have been loaded
        // from the current image.
        boolean isPrefetched =
                NtpCustomizationUtils.getDailyRefreshCustomBackgroundInfoFromSharedPreference()
                        != null;
        setDailyUpdateStatusForThemeCollection(TimeUtils.currentTimeMillis(), isPrefetched);
    }

    @VisibleForTesting
    boolean isDailyRefreshEnabled(@NtpBackgroundType int backgroundType) {
        if (backgroundType != NtpBackgroundType.CHROME_COLOR
                && backgroundType != THEME_COLLECTION) {
            return false;
        }

        if (backgroundType == NtpBackgroundType.CHROME_COLOR
                && !NtpCustomizationUtils
                        .getIsChromeColorDailyRefreshEnabledFromSharedPreference()) {
            return false;
        }

        if (backgroundType == THEME_COLLECTION) {
            CustomBackgroundInfo customBackgroundInfo =
                    NtpCustomizationUtils.getCustomBackgroundInfoFromSharedPreference();
            if (customBackgroundInfo == null || !customBackgroundInfo.isDailyRefreshEnabled) {
                return false;
            }
        }

        long dailyRefreshHoursMs =
                ChromeFeatureList.sNewTabPageCustomizationThemeDebugDailyRefreshThresholdMs
                        .getValue();

        if (mLastDailyUpdateTimestamp == null) {
            mLastDailyUpdateTimestamp =
                    NtpCustomizationUtils.getDailyRefreshTimestampToSharedPreference();
        }

        return TimeUtils.currentTimeMillis() - mLastDailyUpdateTimestamp > dailyRefreshHoursMs;
    }

    @NtpThemeColorId
    int applyDailyRefreshForChromeColorTheme(@NtpThemeColorId int currentColorId) {
        @NtpThemeColorId int newColorId = getNextColorId(currentColorId);
        setDailyUpdateStatusForChromeColor(newColorId, TimeUtils.currentTimeMillis());
        return newColorId;
    }

    @VisibleForTesting
    static @NtpThemeColorId int getNextColorId(@NtpThemeColorId int currentColorId) {
        @NtpThemeColorId int newColor = currentColorId + 1;
        if (newColor == NtpThemeColorId.NUM_ENTRIES) {
            newColor = NtpThemeColorId.DEFAULT + 1;
        }
        return newColor;
    }

    @VisibleForTesting
    void setDailyUpdateStatusForChromeColor(@NtpThemeColorId int newColorId, long timestamp) {
        mNtpThemeColorId = newColorId;
        mLastDailyUpdateTimestamp = timestamp;
        mIsDailyUpdateApplied = true;
    }

    /**
     * Sets the internal state to indicate that a due daily refresh for a Theme Collection has been
     * applied or skipped.
     *
     * @param timestamp The timestamp of the refresh.
     * @param shouldApply Whether the refresh should be applied, i.e., the next image has been
     *     prefetched. If so, the getters return the prefetched daily refresh data until it's
     *     committed in {@link #maybeSaveDailyRefreshAndReset}. Otherwise, the refresh is skipped.
     */
    @VisibleForTesting
    void setDailyUpdateStatusForThemeCollection(long timestamp, boolean shouldApply) {
        mLastDailyUpdateTimestamp = timestamp;
        mIsDailyUpdateApplied = shouldApply;
        mShouldSkipDailyRefreshForThemeCollection = !shouldApply;
        mNtpThemeColorId = null;
    }

    /**
     * Saves the existing daily refresh settings to the SharedPreference and resets.
     *
     * @param context The Activity context used to build the theme history entry of a rotated Chrome
     *     color; theme colors mustn't be resolved with the application context. It isn't retained.
     */
    public void maybeSaveDailyRefreshAndReset(Context context) {
        if ((!mIsDailyUpdateApplied && !mShouldSkipDailyRefreshForThemeCollection)
                || !NtpCustomizationUtils.isNtpThemeEditableByUser()) {
            return;
        }

        // TODO(crbug.com/595240120): Pass in the profile which owns the background.
        String profileBaseName = NtpCustomizationUtils.getProfileBaseNameForThemeImages();
        if (mNtpThemeColorId != null) {
            NtpCustomizationUtils.setNtpThemeColorIdToSharedPreference(mNtpThemeColorId);
            maybeReplaceDailyRefreshChromeColorInHistory(
                    context, mNtpThemeColorId, profileBaseName);
        }

        // A skipped daily refresh has no prefetched image to commit. A stale daily refresh image
        // file may exist, which mustn't replace the current image.
        if (mIsDailyUpdateApplied
                && NtpCustomizationUtils.getNtpBackgroundTypeFromSharedPreference()
                        == THEME_COLLECTION) {
            NtpCustomizationUtils.commitThemeCollectionDailyRefresh(
                    NtpThemeDailyRefreshManager::maybeReplaceDailyRefreshThemeCollectionInHistory,
                    profileBaseName);
        }

        if (mLastDailyUpdateTimestamp != null) {
            NtpCustomizationUtils.setDailyRefreshTimestampToSharedPreference(
                    mLastDailyUpdateTimestamp);
        }
        discardPendingDailyRefresh();
    }

    /**
     * Replaces the local theme history entry of the Chrome color with daily refresh with the
     * rotated color, so that the entry highlighted in the theme history shows the current color.
     * The entry is found by {@link NtpBackgroundDataColor#equals}, which matches any Chrome color
     * with daily refresh, so there is at most one such entry, and it keeps the platform type it was
     * selected from. No-op if there is no such entry or NTP theme sync is disabled, in which case
     * there is no history.
     *
     * @param context The Activity context, see {@link #maybeSaveDailyRefreshAndReset}.
     * @param colorId The rotated color ID that was just saved to the SharedPreference.
     * @param profileBaseName The base name of the profile which owns the theme history.
     */
    private static void maybeReplaceDailyRefreshChromeColorInHistory(
            Context context, @NtpThemeColorId int colorId, String profileBaseName) {
        if (!NtpCustomizationUtils.isNTPCustomizationSyncEnabled()) return;

        new NtpBackgroundDataManager(context, profileBaseName)
                .maybeReplaceUserSelectedBackgroundInPlace(
                        new NtpBackgroundDataColor(
                                context,
                                PlatformType.ANDROID,
                                colorId,
                                /* isChromeColorDailyRefreshEnabled= */ true));
    }

    /**
     * Replaces the collection's local history entry with the rotated image and deletes the previous
     * image file if nothing else uses it. Runs on a background thread.
     *
     * @param rotatedData The rotated background data after its image file has been moved.
     */
    private static void maybeReplaceDailyRefreshThemeCollectionInHistory(
            NtpBackgroundDataThemeCollection rotatedData) {
        // Use the application context instead of passing an Activity context to a background
        // thread. Safe here: this only updates saved JSON and does not render UI.
        new NtpBackgroundDataManager(
                        ContextUtils.getApplicationContext(), rotatedData.getProfileBaseName())
                .maybeReplaceUserSelectedBackgroundInPlace(rotatedData);
    }

    /**
     * Discards a daily refresh that was applied in memory but not saved to SharedPreferences yet.
     * Called when the background in SharedPreferences is replaced, e.g. by a synced theme or a
     * local selection, so that the getters stop returning the stale rotation and {@link
     * #maybeSaveDailyRefreshAndReset} doesn't save it over the new background.
     */
    public void discardPendingDailyRefresh() {
        mIsDailyUpdateApplied = false;
        mShouldSkipDailyRefreshForThemeCollection = false;
        mLastDailyUpdateTimestamp = null;
        mNtpThemeColorId = null;
    }

    public static NtpThemeDailyRefreshManager createInstanceForTesting() {
        NtpThemeDailyRefreshManager instance = new NtpThemeDailyRefreshManager();
        setInstanceForTesting(instance);
        return instance;
    }

    public static void setInstanceForTesting(NtpThemeDailyRefreshManager instance) {
        sInstanceForTesting = instance;
        ResettersForTesting.register(() -> sInstanceForTesting = null);
    }

    public boolean getIsDailyUpdateAppliedForTesting() {
        return mIsDailyUpdateApplied;
    }

    public boolean getShouldSkipDailyRefreshForThemeCollectionForTesting() {
        return mShouldSkipDailyRefreshForThemeCollection;
    }

    public @Nullable Long getLastDailyUpdateTimestampForTesting() {
        return mLastDailyUpdateTimestamp;
    }

    public @Nullable @NtpThemeColorId Integer getNtpThemeColorIdForTesting() {
        return mNtpThemeColorId;
    }
}
