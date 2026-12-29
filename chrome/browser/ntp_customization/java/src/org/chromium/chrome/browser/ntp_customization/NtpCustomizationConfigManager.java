// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType.IMAGE_FROM_DISK;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType.THEME_COLLECTION;

import android.content.Context;
import android.graphics.Bitmap;

import androidx.annotation.ColorInt;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.CalledByNativeForTesting;

import org.chromium.base.ContextUtils;
import org.chromium.base.ObserverList;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.TimeUtils;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType;
import org.chromium.chrome.browser.ntp_customization.policy.NtpCustomizationPolicyManager;
import org.chromium.chrome.browser.ntp_customization.theme.NtpSyncedThemeManager;
import org.chromium.chrome.browser.ntp_customization.theme.NtpThemeStateProvider;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorFromHexInfo;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorInfo;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorInfo.NtpThemeColorId;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorUtils;
import org.chromium.chrome.browser.ntp_customization.theme.daily_refresh.NtpThemeDailyRefreshManager;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.CustomBackgroundInfo;
import org.chromium.chrome.browser.ntp_customization.theme.upload_image.BackgroundImageInfo;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataBase;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataColor;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataCustomizedColor;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataImageBase;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataManager;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataThemeCollection;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataUploadImage;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.PlatformType;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.url_constants.UrlOverrideUtils;

import java.util.List;
import java.util.concurrent.Executor;

/** Manages the NTP's background configuration and notifies listeners of changes. */
@NullMarked
public class NtpCustomizationConfigManager {
    public static final Executor EXECUTOR =
            (Runnable r) -> PostTask.postTask(TaskTraits.USER_BLOCKING_MAY_BLOCK, r);

    private final boolean mIsNtpCustomizationSyncEnabled;
    // The base name of the profile which owns the background image files.
    // TODO(crbug.com/595240120): Keep the background per profile.
    private final String mProfileBaseName;

    private @NtpBackgroundType int mBackgroundType;
    // The theme collection info that the user has currently chosen.
    private @Nullable CustomBackgroundInfo mCustomBackgroundInfo;
    private @Nullable Bitmap mOriginalBitmap;
    private @Nullable BackgroundImageInfo mBackgroundImageInfo;
    private @Nullable NtpBackgroundDataBase mNtpBackgroundData;
    private @Nullable Bitmap mDefaultSearchEngineLogoImage;
    private @Nullable NtpThemeStateProvider mNtpThemeStateProvider;
    private @Nullable NtpBackgroundDataManager mNtpBackgroundDataManager;
    private boolean mIsMvtToggleOn;

    /** An interface to get NewTabPage's configuration updates. */
    public interface HomepageStateListener {
        /** Called when the state of the toggle for the Most Visited Tiles section changes. */
        default void onMvtToggleChanged() {}

        /**
         * Called when a customized homepage background image is chosen.
         *
         * @param originalBitmap The new background image drawable.
         * @param backgroundImageInfo The {@link BackgroundImageInfo} object containing the portrait
         *     and landscape matrices.
         * @param fromInitialization Whether the update of the background comes from the
         *     initialization of the {@link NtpCustomizationConfigManager}, i.e, loading the image
         *     from the device.
         * @param oldType The previously set background type for NTPs.
         * @param newType The new background type of NTPs.
         */
        default void onBackgroundImageChanged(
                Bitmap originalBitmap,
                BackgroundImageInfo backgroundImageInfo,
                boolean fromInitialization,
                @NtpBackgroundType int oldType,
                @NtpBackgroundType int newType) {}

        /**
         * Called when the user chooses a customized homepage background color or resets to the
         * default Chrome's color.
         *
         * @param ntpThemeColorInfo The NtpThemeColorInfo for color theme.
         * @param fromInitialization Whether the update of the background comes from the
         *     initialization of the {@link NtpCustomizationConfigManager}, i.e, loading the image
         *     from the device.
         * @param oldType The previously set background type for NTPs.
         * @param newType The new background type of NTPs.
         */
        default void onBackgroundColorChanged(
                NtpThemeColorInfo ntpThemeColorInfo,
                boolean fromInitialization,
                @NtpBackgroundType int oldType,
                @NtpBackgroundType int newType) {}

        /**
         * Called when the user resets the NTP's background to default.
         *
         * @param oldType The previously set background type for NTPs.
         */
        default void onBackgroundReset(@NtpBackgroundType int oldType) {}
    }

    private static @Nullable NtpCustomizationConfigManager sInstanceForTesting;

    /** Static class that implements the initialization-on-demand holder idiom. */
    private static class LazyHolder {
        static final NtpCustomizationConfigManager sInstance = new NtpCustomizationConfigManager();
    }

    private final ObserverList<HomepageStateListener> mHomepageStateListeners =
            new ObserverList<>();
    private @Nullable NtpBackgroundDataBase mSyncedNtpBackgroundData;
    // Whether a synced theme (including a reset to default, where mSyncedNtpBackgroundData is
    // null) has replaced the persisted theme in this process and hasn't been applied yet. An
    // Activity computes its dynamic colors from the persisted theme when it is created, so it is
    // stale until maybeApplyBackgroundUpdateFromDeviceSync() recreates it.
    private boolean mIsPersistedThemeReplacedBySync;

    /** Returns the singleton instance of NtpCustomizationConfigManager. */
    public static NtpCustomizationConfigManager getInstance() {
        if (sInstanceForTesting != null) {
            return sInstanceForTesting;
        }
        return NtpCustomizationConfigManager.LazyHolder.sInstance;
    }

    /**
     * Loads persisted NTP customization state. Expects {@code
     * ChromeBaseAppCompatActivity.applyDynamicColors()} to have run daily refresh first.
     */
    @VisibleForTesting
    public NtpCustomizationConfigManager() {
        mBackgroundType = NtpCustomizationUtils.getNtpBackgroundType();
        mIsNtpCustomizationSyncEnabled = NtpCustomizationUtils.isNTPCustomizationSyncEnabled();
        mProfileBaseName = NtpCustomizationUtils.getProfileBaseNameForThemeImages();
        mIsMvtToggleOn =
                ChromeSharedPreferences.getInstance()
                        .readBoolean(ChromePreferenceKeys.IS_MVT_VISIBLE, true);
        switch (mBackgroundType) {
            case NtpBackgroundType.IMAGE_FROM_DISK -> initImageFromDisk();
            case NtpBackgroundType.THEME_COLLECTION -> initThemeCollection();
            case NtpBackgroundType.CHROME_COLOR -> initChromeColor();
            case NtpBackgroundType.COLOR_FROM_HEX -> initColorFromHex();
            case NtpBackgroundType.DEFAULT -> {}
        }
    }

    private void initImageFromDisk() {
        String filePath = NtpCustomizationUtils.getBackgroundImageFilePathFromSharedPreference();
        String fileIdHash = NtpCustomizationUtils.getFileIdHashFromFilePath(filePath);
        BackgroundImageInfo imageInfo = NtpCustomizationUtils.readNtpBackgroundImageInfo();
        @ColorInt
        Integer primaryColor =
                NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference();
        mNtpBackgroundData =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        imageInfo,
                        /* bitmap= */ null,
                        primaryColor,
                        fileIdHash,
                        mProfileBaseName);
        NtpCustomizationUtils.readNtpBackgroundImage(
                (bitmap) -> onBackgroundImageLoadedFromDisk(bitmap, imageInfo),
                EXECUTOR,
                filePath,
                mProfileBaseName);
    }

    private void initThemeCollection() {
        NtpThemeDailyRefreshManager ntpThemeDailyRefreshManager =
                NtpThemeDailyRefreshManager.getInstance();
        CustomBackgroundInfo customBackgroundInfo =
                ntpThemeDailyRefreshManager.getNtpCustomBackgroundInfoForThemeCollection();
        if (customBackgroundInfo == null) {
            // The theme collection can't be restored if its info is missing or invalid. Clears the
            // persisted background data and falls back to the default background without notifying
            // listeners (called during creation) or deleting image files (avoids UI-thread disk
            // I/O).
            mBackgroundType = NtpBackgroundType.DEFAULT;
            NtpCustomizationUtils.removeAllNtpBackgroundDataFromSharedPreference();
            return;
        }

        String fileIdHash =
                ntpThemeDailyRefreshManager.getNtpBackgroundImageFileIdHashForThemeCollection(
                        customBackgroundInfo);
        BackgroundImageInfo imageInfo =
                ntpThemeDailyRefreshManager.getNtpBackgroundImageInfoForThemeCollection();
        @ColorInt
        Integer primaryColor = ntpThemeDailyRefreshManager.getNtpThemeColorForThemeCollection();
        mCustomBackgroundInfo = customBackgroundInfo;
        mNtpBackgroundData =
                new NtpBackgroundDataThemeCollection(
                        PlatformType.ANDROID,
                        customBackgroundInfo,
                        imageInfo,
                        /* bitmap= */ null,
                        primaryColor,
                        fileIdHash,
                        mProfileBaseName);
        ntpThemeDailyRefreshManager.readNtpBackgroundImageForThemeCollection(
                (bitmap) -> onBackgroundImageLoadedFromDisk(bitmap, imageInfo),
                EXECUTOR,
                mProfileBaseName);
    }

    private void initChromeColor() {
        @NtpThemeColorId
        int colorId =
                NtpThemeDailyRefreshManager.getInstance().getNtpThemeColorIdForChromeColorTheme();
        mNtpBackgroundData =
                new NtpBackgroundDataColor(
                        PlatformType.ANDROID,
                        colorId,
                        NtpCustomizationUtils
                                .getIsChromeColorDailyRefreshEnabledFromSharedPreference());
    }

    private void initColorFromHex() {
        @ColorInt
        Integer effectivePolicyThemeColor = NtpCustomizationUtils.getEffectivePolicyThemeColor();
        if (effectivePolicyThemeColor != null) {
            mNtpBackgroundData =
                    new NtpBackgroundDataCustomizedColor(
                            PlatformType.ANDROID,
                            NtpCustomizationPolicyManager.createPolicyThemeColorInfo(
                                    effectivePolicyThemeColor));
            return;
        }

        @ColorInt
        Integer primaryColorLight =
                NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference();
        if (primaryColorLight == null) {
            mBackgroundType = NtpBackgroundType.DEFAULT;
            clearPersistedBackgroundData();
            return;
        }

        @ColorInt
        Integer primaryColorDark =
                NtpCustomizationUtils.getCustomizedPrimaryColorDarkFromSharedPreference();
        @ColorInt
        Integer backgroundColorLight =
                NtpCustomizationUtils.getBackgroundColorFromSharedPreference();
        @ColorInt
        Integer backgroundColorDark =
                NtpCustomizationUtils.getBackgroundColorDarkFromSharedPreference();
        mNtpBackgroundData =
                new NtpBackgroundDataCustomizedColor(
                        PlatformType.ANDROID,
                        new NtpThemeColorFromHexInfo(
                                backgroundColorLight,
                                backgroundColorDark != null
                                        ? backgroundColorDark
                                        : backgroundColorLight,
                                primaryColorLight,
                                primaryColorDark != null ? primaryColorDark : primaryColorLight));
    }

    @VisibleForTesting
    void onBackgroundImageLoadedFromDisk(
            @Nullable Bitmap bitmap, @Nullable BackgroundImageInfo imageInfo) {
        // Ignore stale completions from the async startup read if the background was reset or
        // replaced before disk I/O finished.
        if ((mBackgroundType != IMAGE_FROM_DISK && mBackgroundType != THEME_COLLECTION)
                || mOriginalBitmap != null) {
            return;
        }

        if (bitmap == null) {
            // TODO(crbug.com/423579377): need to update the trailing icons in the NTP appearance
            // bottom sheet.
            // If the persisted background was replaced by sync in the meantime, keep the staged
            // SharedPreferences so maybeApplyBackgroundUpdateFromDeviceSync() can apply them.
            if (!mIsPersistedThemeReplacedBySync) {
                clearPersistedBackgroundData();
            }
            onBackgroundReset();
            return;
        }

        if (mNtpBackgroundData != null
                && mNtpBackgroundData
                        instanceof NtpBackgroundDataImageBase ntpBackgroundDataImageBase) {
            ntpBackgroundDataImageBase.setBitmap(bitmap);
        }
        onBackgroundImageChangedImpl(
                bitmap, imageInfo, NtpBackgroundType.DEFAULT, /* fromInitialization= */ true);
    }

    /**
     * Adds a {@link HomepageStateListener} to receive updates when the home modules state changes.
     *
     * @param listener The listener instance to add.
     * @param skipNotify Whether to skip being notified immediately.
     */
    public void addListener(HomepageStateListener listener, boolean skipNotify) {
        mHomepageStateListeners.addObserver(listener);
        if (skipNotify) return;

        switch (mBackgroundType) {
            case IMAGE_FROM_DISK, NtpBackgroundType.THEME_COLLECTION -> {
                if (mOriginalBitmap != null) {
                    // It is possible that when addListener() is called, the background image hasn't
                    // been loaded, skip notifying the listener now.
                    BackgroundImageInfo backgroundImageInfo = mBackgroundImageInfo;
                    if (backgroundImageInfo == null) {
                        backgroundImageInfo =
                                NtpCustomizationUtils.getDefaultBackgroundImageInfo(
                                        ContextUtils.getApplicationContext(), mOriginalBitmap);
                    }
                    listener.onBackgroundImageChanged(
                            mOriginalBitmap,
                            backgroundImageInfo,
                            /* fromInitialization= */ true,
                            NtpBackgroundType.DEFAULT,
                            mBackgroundType);
                }
            }
            case NtpBackgroundType.CHROME_COLOR, NtpBackgroundType.COLOR_FROM_HEX -> {
                NtpThemeColorInfo colorInfo = getNtpThemeColorInfo();
                if (colorInfo != null) {
                    listener.onBackgroundColorChanged(
                            colorInfo,
                            /* fromInitialization= */ true,
                            NtpBackgroundType.DEFAULT,
                            mBackgroundType);
                }
            }

            case NtpBackgroundType.DEFAULT -> listener.onBackgroundReset(mBackgroundType);
        }
    }

    /**
     * Removes the given listener from the state listener list.
     *
     * @param listener The listener to remove.
     */
    public void removeListener(HomepageStateListener listener) {
        mHomepageStateListeners.removeObserver(listener);
    }

    /**
     * Called when users selected a new NTP background theme.
     *
     * @param backgroundData The selected NTP background theme data.
     */
    public void onBackgroundDataChanged(@Nullable NtpBackgroundDataBase backgroundData) {
        onBackgroundDataChanged(backgroundData, /* shouldNotifySyncedThemeManager= */ true);
    }

    /**
     * Called when users selected a new NTP background theme, or when an incoming sync update is
     * applied.
     *
     * @param backgroundData The selected NTP background theme data.
     * @param shouldNotifySyncedThemeManager True if the change should be committed to native via
     *     {@link NtpSyncedThemeManager} (e.g. for local user selection), false if it is from
     *     incoming sync.
     */
    public void onBackgroundDataChanged(
            @Nullable NtpBackgroundDataBase backgroundData,
            boolean shouldNotifySyncedThemeManager) {
        clearPendingSyncedBackgroundAndSharedPreference(backgroundData);

        if (backgroundData == null
                || backgroundData.getBackgroundType() == NtpBackgroundType.DEFAULT
                || (backgroundData instanceof NtpBackgroundDataColor ntpBackgroundDataColor
                        && ntpBackgroundDataColor.getThemeColorId() == NtpThemeColorId.DEFAULT)
                || (backgroundData instanceof NtpBackgroundDataImageBase imageBaseData
                        && imageBaseData.getBitmap() == null)) {
            backgroundData = null;
            onBackgroundReset();
        } else {
            // Persists the new background type. The rest of the new background's data is persisted
            // by the type specific handlers below.
            NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                    backgroundData.getBackgroundType());

            if (backgroundData instanceof NtpBackgroundDataColor
                    || backgroundData.getBackgroundType() == NtpBackgroundType.COLOR_FROM_HEX) {
                onBackgroundColorChanged(backgroundData);
            } else if (backgroundData instanceof NtpBackgroundDataUploadImage uploadImageData) {
                onUploadedImageSelected(uploadImageData);
            } else if (backgroundData
                    instanceof NtpBackgroundDataThemeCollection themeCollectionData) {
                onThemeCollectionImageSelected(themeCollectionData);
            }
        }

        if (shouldNotifySyncedThemeManager) {
            NtpSyncedThemeManager.getInstance().onThemeCommitted(backgroundData);
        }

        if (backgroundData instanceof NtpBackgroundDataThemeCollection themeCollectionData
                && themeCollectionData.getCustomBackgroundInfo().isDailyRefreshEnabled) {
            // Pre-fetch the next image for a daily refresh collection. This must run after
            // onThemeCommitted() because native reads the collection from prefs.
            NtpSyncedThemeManager.getInstance().maybeFetchNextThemeCollectionImage();
        }
    }

    /**
     * Called when a user uploaded image is selected.
     *
     * @param uploadImageData The {@link NtpBackgroundDataUploadImage} object containing the
     *     background image and info.
     */
    private void onUploadedImageSelected(NtpBackgroundDataUploadImage uploadImageData) {
        @NtpBackgroundType int oldType = mBackgroundType;

        mBackgroundType = IMAGE_FROM_DISK;
        mNtpBackgroundData = uploadImageData;
        mCustomBackgroundInfo = null;
        // Saves the file path to the SharedPreference.
        NtpCustomizationUtils.setBackgroundImageFilePathToSharedPreference(
                NtpCustomizationUtils.getBackgroundImageFileFromPath(
                                uploadImageData.getLastUploadImageFilePath(),
                                uploadImageData.getProfileBaseName())
                        .getAbsolutePath());

        Bitmap bitmap = assumeNonNull(uploadImageData.getBitmap());
        BackgroundImageInfo backgroundImageInfo =
                assumeNonNull(uploadImageData.getBackgroundImageInfo());

        boolean fromHistoryData = uploadImageData.getPrimaryColor() != null;
        // If this upload image data is selected from history item list, the primary color and image
        // bitmap have been saved to disk before. Thus, we don't need to pick the primary color or
        // save the bitmap again, but only update the current primary color to the Shared
        // Preference.
        NtpCustomizationUtils.saveBackgroundInfo(
                uploadImageData, fromHistoryData ? null : bitmap, backgroundImageInfo);

        onBackgroundImageChanged(bitmap, backgroundImageInfo, oldType);
    }

    /**
     * Called when a Chrome theme collection image is selected.
     *
     * @param themeCollectionData The {@link NtpBackgroundDataThemeCollection} object containing the
     *     theme collection info and background image info.
     */
    private void onThemeCollectionImageSelected(
            NtpBackgroundDataThemeCollection themeCollectionData) {
        @NtpBackgroundType int oldType = mBackgroundType;
        mBackgroundType = NtpBackgroundType.THEME_COLLECTION;
        mCustomBackgroundInfo = themeCollectionData.getCustomBackgroundInfo();
        mNtpBackgroundData = themeCollectionData;

        onBackgroundImageChanged(
                assumeNonNull(themeCollectionData.getBitmap()),
                themeCollectionData.getBackgroundImageInfo(),
                oldType);
        saveThemeCollectionInfoToSharedPreference(themeCollectionData);
    }

    /**
     * Called when a new theme collection image has been received from Chrome Sync. Saves the synced
     * background info and bitmap asynchronously and caches the synced theme data. Ignored if the
     * theme collection is already persisted on this device.
     *
     * <p>Note: We only persist the synced image file path, background type, and background metadata
     * (CustomBackgroundInfo, matrices, and primary color) to SharedPreferences and disk, and cache
     * the synced theme data in {@code mSyncedNtpBackgroundData} here without modifying the active
     * in-memory state ({@code mNtpBackgroundData}). The cached {@code mSyncedNtpBackgroundData} is
     * applied by {@link #maybeApplyBackgroundUpdateFromDeviceSync()} when the NTP becomes active.
     *
     * @param themeCollectionData The synced background theme collection data.
     */
    public void onSyncedThemeCollectionImageChanged(
            NtpBackgroundDataThemeCollection themeCollectionData) {
        if (!maybeClearForSyncedBackground(themeCollectionData)) return;

        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.THEME_COLLECTION);
        saveThemeCollectionInfoToSharedPreference(themeCollectionData);

        // Caches the synced theme data to apply it in maybeApplyBackgroundUpdateFromDeviceSync().
        mSyncedNtpBackgroundData = themeCollectionData;
        mIsPersistedThemeReplacedBySync = true;
    }

    /**
     * Called when a new Chrome color theme has been received from Chrome Sync. Ignored if the
     * Chrome color is already persisted on this device.
     *
     * @param colorData The synced Chrome color data.
     */
    public void onSyncedChromeColorChanged(NtpBackgroundDataColor colorData) {
        if (!maybeClearForSyncedBackground(colorData)) return;

        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.CHROME_COLOR);
        saveChromeColorInfoToSharedPreference(colorData);

        mSyncedNtpBackgroundData = colorData;
        mIsPersistedThemeReplacedBySync = true;
    }

    /**
     * Called when a new custom color theme has been received from Chrome Sync. Ignored if the
     * custom color is already persisted on this device.
     *
     * @param customizedColorData The synced custom color data.
     */
    public void onSyncedCustomizedColorChanged(
            NtpBackgroundDataCustomizedColor customizedColorData) {
        if (!maybeClearForSyncedBackground(customizedColorData)) return;

        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.COLOR_FROM_HEX);
        NtpCustomizationUtils.saveThemeColorFromHexInfoToSharedPreference(
                customizedColorData.getNtpThemeColorFromHexInfo());

        mSyncedNtpBackgroundData = customizedColorData;
        mIsPersistedThemeReplacedBySync = true;
    }

    /**
     * Called when a theme reset to default has been received from Chrome Sync. Ignored if the
     * default theme is already persisted on this device.
     */
    public void onSyncedDefaultThemeReset() {
        if (!maybeClearForSyncedBackground(/* syncedBackgroundData= */ null)) return;

        mIsPersistedThemeReplacedBySync = true;
    }

    /**
     * Clears the pending synced background and SharedPreferences for a synced background, unless it
     * is already persisted on this device. The active in-memory state isn't changed.
     *
     * @param syncedBackgroundData The background data received from Chrome Sync, or null for the
     *     default background.
     * @return True if the data was cleared and the synced background should be saved; false if it
     *     is already persisted and nothing was changed.
     */
    private boolean maybeClearForSyncedBackground(
            @Nullable NtpBackgroundDataBase syncedBackgroundData) {
        if (NtpCustomizationUtils.isSyncedBackgroundPersisted(syncedBackgroundData)) return false;

        clearPendingSyncedBackgroundAndSharedPreference(syncedBackgroundData);
        return true;
    }

    /**
     * Clears the background data before a new background is saved:
     *
     * <ul>
     *   <li>The pending synced background in memory, i.e. {@code mSyncedNtpBackgroundData}. Its
     *       image file is cleaned up if unused, unless the new background shows the same image.
     *   <li>All the NTP background data in SharedPreferences, which may belong to the active or the
     *       pending synced background.
     * </ul>
     *
     * @param newBackgroundData The new background to save, or null if resetting to default.
     */
    private void clearPendingSyncedBackgroundAndSharedPreference(
            @Nullable NtpBackgroundDataBase newBackgroundData) {
        clearPersistedBackgroundData();

        // The pending synced background is replaced here, so delete its image file if unused. This
        // must come after the SharedPreferences are cleared above. Before that, they still say this
        // file is the current background, and the file would be kept. Skip the delete if the new
        // background shows the same image.
        if (mSyncedNtpBackgroundData instanceof NtpBackgroundDataImageBase imageBaseData
                && !imageBaseData.hasSameImage(newBackgroundData)) {
            getNtpBackgroundDataManager().maybeDeleteUnusedImageFiles(List.of(imageBaseData));
        }
        mSyncedNtpBackgroundData = null;
        mIsPersistedThemeReplacedBySync = false;
    }

    /**
     * Persists the theme collection's image file path, background info, matrices and primary color
     * to SharedPreferences, and saves the bitmap to disk if it isn't saved on this device yet (e.g.
     * when newly selected, synced or from remote history). Also records the daily refresh timestamp
     * if daily refresh is enabled.
     */
    private static void saveThemeCollectionInfoToSharedPreference(
            NtpBackgroundDataThemeCollection themeCollectionData) {
        NtpCustomizationUtils.setBackgroundImageFilePathToSharedPreference(
                NtpCustomizationUtils.getBackgroundImageFileFromPath(
                                themeCollectionData.getLastUploadImageFilePath(),
                                themeCollectionData.getProfileBaseName())
                        .getAbsolutePath());
        NtpCustomizationUtils.saveBackgroundInfo(
                themeCollectionData,
                themeCollectionData.isBitmapSaved() ? null : themeCollectionData.getBitmap(),
                assumeNonNull(themeCollectionData.getBackgroundImageInfo()));
        NtpCustomizationUtils.maybeUpdateDailyRefreshTimestamp(
                TimeUtils.currentTimeMillis(),
                NtpBackgroundType.THEME_COLLECTION,
                themeCollectionData.getCustomBackgroundInfo());
    }

    /**
     * Persists the Chrome color's color id and daily refresh setting to SharedPreferences. Also
     * records the daily refresh timestamp if daily refresh is enabled.
     */
    private static void saveChromeColorInfoToSharedPreference(NtpBackgroundDataColor colorData) {
        NtpCustomizationUtils.setNtpThemeColorIdToSharedPreference(colorData.getThemeColorId());
        NtpCustomizationUtils.setIsChromeColorDailyRefreshEnabledToSharedPreference(
                colorData.isChromeColorDailyRefreshEnabled());
        // Save the daily refresh setting first because maybeUpdateDailyRefreshTimestamp() reads it.
        NtpCustomizationUtils.maybeUpdateDailyRefreshTimestamp(
                TimeUtils.currentTimeMillis(),
                NtpBackgroundType.CHROME_COLOR,
                /* customBackgroundInfo= */ null);
    }

    /**
     * Notifies listeners about the NTP's background image change.
     *
     * @param bitmap The new background image bitmap before transformations.
     * @param backgroundImageInfo The {@link BackgroundImageInfo} object containing the portrait and
     *     landscape matrices.
     * @param oldBackgroundType The previous type of the NTP's background.
     */
    @VisibleForTesting
    void onBackgroundImageChanged(
            Bitmap bitmap,
            @Nullable BackgroundImageInfo backgroundImageInfo,
            @NtpBackgroundType int oldBackgroundType) {
        onBackgroundImageChangedImpl(
                bitmap, backgroundImageInfo, oldBackgroundType, /* fromInitialization= */ false);
    }

    private void onBackgroundImageChangedImpl(
            Bitmap bitmap,
            @Nullable BackgroundImageInfo backgroundImageInfo,
            @NtpBackgroundType int oldBackgroundType,
            boolean fromInitialization) {
        mOriginalBitmap = bitmap;
        mBackgroundImageInfo =
                backgroundImageInfo == null
                        ? NtpCustomizationUtils.getDefaultBackgroundImageInfo(
                                ContextUtils.getApplicationContext(), bitmap)
                        : backgroundImageInfo;

        notifyBackgroundImageChanged(
                bitmap, mBackgroundImageInfo, fromInitialization, oldBackgroundType);
    }

    /**
     * Notifies listeners about the NTP's background color change: 1) If a new customized color is
     * chosen: save the selected background color to the SharedPreference. 2) If resting to Chrome's
     * default color: delete the color key from the SharedPreference.
     *
     * @param backgroundData : The selected NTP background theme data.
     */
    private void onBackgroundColorChanged(NtpBackgroundDataBase backgroundData) {
        NtpThemeColorInfo colorInfo =
                NtpThemeColorUtils.getNtpThemeColorInfoFromNtpBackgroundData(backgroundData);
        assert colorInfo != null;

        @NtpBackgroundType
        int backgroundType =
                colorInfo instanceof NtpThemeColorFromHexInfo
                        ? NtpBackgroundType.COLOR_FROM_HEX
                        : NtpBackgroundType.CHROME_COLOR;

        @NtpBackgroundType int oldType = mBackgroundType;
        mBackgroundType = backgroundType;

        mNtpBackgroundData = backgroundData;

        if (mBackgroundType == NtpBackgroundType.CHROME_COLOR) {
            cleanupImageInfoAndNotifyBackgroundColorChangeImpl(oldType);

            assert backgroundData instanceof NtpBackgroundDataColor;
            saveChromeColorInfoToSharedPreference((NtpBackgroundDataColor) backgroundData);
        }

        if (colorInfo instanceof NtpThemeColorFromHexInfo colorFromHexInfo) {
            cleanupImageInfoAndNotifyBackgroundColorChangeImpl(oldType);

            NtpCustomizationUtils.saveThemeColorFromHexInfoToSharedPreference(colorFromHexInfo);
        }
    }

    /**
     * Maybe save the NtpBackgroundDataBase instance to the user selection local history list in the
     * SharedPreference. This will be called when the NTP customization bottom sheet is closed with
     * a new customized NTP theme is selected, or when a synced background theme is applied.
     */
    public void maybeSaveUserSelectedBackgroundTypeToSharedPreference() {
        if (!mIsNtpCustomizationSyncEnabled || mNtpBackgroundData == null) return;

        getNtpBackgroundDataManager()
                .saveUserSelectedBackgroundTypeToSharedPreference(mNtpBackgroundData);
    }

    /**
     * Returns the {@link NtpBackgroundDataManager} instance, creating one lazily if necessary.
     *
     * @return The {@link NtpBackgroundDataManager} instance.
     */
    private NtpBackgroundDataManager getNtpBackgroundDataManager() {
        if (mNtpBackgroundDataManager == null) {
            mNtpBackgroundDataManager = new NtpBackgroundDataManager(mProfileBaseName);
        }
        return mNtpBackgroundDataManager;
    }

    private void cleanupImageInfoAndNotifyBackgroundColorChangeImpl(
            @NtpBackgroundType int oldType) {
        cleanupBackgroundImage(oldType);
        notifyBackgroundColorChanged(/* fromInitialization= */ false, oldType);
    }

    /**
     * Notifies listeners about the NTP's customized background is reset. The SharedPreferences
     * should be cleaned up by the caller.
     */
    private void onBackgroundReset() {
        @NtpBackgroundType int oldType = mBackgroundType;
        mBackgroundType = NtpBackgroundType.DEFAULT;
        mNtpBackgroundData = null;

        cleanupBackgroundImage(oldType);
        notifyBackgroundReset(oldType);
    }

    /**
     * Notifies the NTP's background image is changed.
     *
     * @param originalBitmap The new background image bitmap before transformations.
     * @param backgroundImageInfo The {@link BackgroundImageInfo} object containing the portrait and
     *     landscape matrices.
     * @param fromInitialization Whether the update of the background comes from the initialization
     *     of the {@link NtpCustomizationConfigManager}, i.e, loading the image from the device.
     */
    @VisibleForTesting
    public void notifyBackgroundImageChanged(
            Bitmap originalBitmap,
            BackgroundImageInfo backgroundImageInfo,
            boolean fromInitialization,
            @NtpBackgroundType int oldType) {
        for (HomepageStateListener listener : mHomepageStateListeners) {
            listener.onBackgroundImageChanged(
                    originalBitmap,
                    backgroundImageInfo,
                    fromInitialization,
                    oldType,
                    mBackgroundType);
        }

        notifyNtpThemeStateProvider();
    }

    /**
     * Notifies the NTP's background color is changed.
     *
     * @param fromInitialization Whether the update of the background comes from the initialization
     *     of the {@link NtpCustomizationConfigManager}, i.e,loading the image from the device.
     * @param oldType The previously set background type for NTP.
     */
    @VisibleForTesting
    public void notifyBackgroundColorChanged(
            boolean fromInitialization, @NtpBackgroundType int oldType) {
        NtpThemeColorInfo ntpThemeColorInfo =
                NtpThemeColorUtils.getNtpThemeColorInfoFromNtpBackgroundData(mNtpBackgroundData);
        for (HomepageStateListener listener : mHomepageStateListeners) {
            listener.onBackgroundColorChanged(
                    assumeNonNull(ntpThemeColorInfo), fromInitialization, oldType, mBackgroundType);
        }

        notifyNtpThemeStateProvider();
    }

    /**
     * Notifies the NTP's background color is changed.
     *
     * @param oldType The previously set background type for NTP.
     */
    @VisibleForTesting
    void notifyBackgroundReset(@NtpBackgroundType int oldType) {
        for (HomepageStateListener listener : mHomepageStateListeners) {
            listener.onBackgroundReset(oldType);
        }

        notifyNtpThemeStateProvider();
    }

    /** Returns the user's preference for whether the Most Visited Tiles section is visible. */
    public boolean getPrefIsMvtToggleOn() {
        return mIsMvtToggleOn;
    }

    /**
     * Sets the user preference for whether the Most Visited Tiles section is visible.
     *
     * @param isMvtToggleOn True to show the section, false to hide it.
     */
    public void setPrefIsMvtToggleOn(boolean isMvtToggleOn) {
        mIsMvtToggleOn = isMvtToggleOn;
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.IS_MVT_VISIBLE, isMvtToggleOn);

        // Notifies all the listeners.
        for (HomepageStateListener listener : mHomepageStateListeners) {
            listener.onMvtToggleChanged();
        }
    }

    /** Gets the NTP's background image type. */
    public @NtpBackgroundType int getBackgroundType() {
        return mBackgroundType;
    }

    /** Returns the {@link NtpBackgroundDataBase} instance representing the current theme. */
    public @Nullable NtpBackgroundDataBase getNtpBackgroundData() {
        return mNtpBackgroundData;
    }

    /**
     * Returns the current background color for NTP. Needs to use the Activity's context rather than
     * the application's context, which isn't themed and will provide a wrong color.
     *
     * @param context The current Activity context. It is themed and can provide the correct color.
     */
    public @ColorInt int getBackgroundColor(Context context) {
        return NtpThemeColorUtils.getBackgroundColorFromNtpBackgroundData(
                context, mNtpBackgroundData);
    }

    public @Nullable CustomBackgroundInfo getCustomBackgroundInfo() {
        return mCustomBackgroundInfo;
    }

    public @Nullable NtpThemeColorInfo getNtpThemeColorInfo() {
        return NtpThemeColorUtils.getNtpThemeColorInfoFromNtpBackgroundData(mNtpBackgroundData);
    }

    public void setDefaultSearchEngineLogoBitmap(@Nullable Bitmap logoBitmap) {
        mDefaultSearchEngineLogoImage = logoBitmap;
    }

    public @Nullable Bitmap getDefaultSearchEngineLogoBitmap() {
        return mDefaultSearchEngineLogoImage;
    }

    /**
     * Sets a NtpCustomizationConfigManager instance for testing.
     *
     * @param instance The instance to set.
     */
    public static void setInstanceForTesting(@Nullable NtpCustomizationConfigManager instance) {
        sInstanceForTesting = instance;
        ResettersForTesting.register(() -> sInstanceForTesting = null);
    }

    public void setNtpBackgroundDataForTesting(@Nullable NtpBackgroundDataBase backgroundData) {
        mNtpBackgroundData = backgroundData;
    }

    public @Nullable BackgroundImageInfo getBackgroundImageInfoForTesting() {
        return mBackgroundImageInfo;
    }

    public int getListenersSizeForTesting() {
        return mHomepageStateListeners.size();
    }

    public void setBackgroundTypeForTesting(@NtpBackgroundType int backgroundType) {
        mBackgroundType = backgroundType;
    }

    /**
     * Cleans up the in-memory background image state when switching to a non-image background. When
     * switching away from an image background, also deletes the image files if sync is disabled.
     * Otherwise, the files may be shared with the theme history lists and are cleaned up by
     * NtpBackgroundDataManager.
     *
     * @param oldType The previous type of the NTP's background.
     */
    private void cleanupBackgroundImage(@NtpBackgroundType int oldType) {
        mBackgroundImageInfo = null;
        mOriginalBitmap = null;
        mCustomBackgroundInfo = null;
        if (mIsNtpCustomizationSyncEnabled) return;

        if (oldType == IMAGE_FROM_DISK || oldType == THEME_COLLECTION) {
            NtpCustomizationUtils.deleteAllNtpBackgroundImageFiles(mProfileBaseName);
        }
    }

    /** Clears persisted background prefs and discards any pending daily refresh for them. */
    private static void clearPersistedBackgroundData() {
        NtpCustomizationUtils.removeAllNtpBackgroundDataFromSharedPreference();
        NtpThemeDailyRefreshManager.getInstance().discardPendingDailyRefresh();
    }

    /**
     * Notifies the NtpThemeStateProvider when the NTP's customize background is changed. This
     * should be called after notifying NTPs.
     */
    private void notifyNtpThemeStateProvider() {
        // Notifies NtpThemeStateProvider last to ensure the NTP Tab has already processed its
        // update. The Tab must first recompute its light icon tint state, as this state is
        // subsequently queried by AdjustedTopUiThemeColorProvider.
        if (mNtpThemeStateProvider == null) {
            mNtpThemeStateProvider = NtpThemeStateProvider.getInstance();
        }
        mNtpThemeStateProvider.notifyCustomBackgroundChanged();
    }

    public void resetForTesting() {
        mHomepageStateListeners.clear();
        mBackgroundType = NtpBackgroundType.DEFAULT;
        mNtpBackgroundData = null;
        mSyncedNtpBackgroundData = null;
        mIsPersistedThemeReplacedBySync = false;
        mBackgroundImageInfo = null;
        mOriginalBitmap = null;
        mCustomBackgroundInfo = null;
        NtpCustomizationUtils.removeAllNtpBackgroundDataFromSharedPreference();
        NtpCustomizationUtils.deleteAllNtpBackgroundImageFiles(mProfileBaseName);
        mIsMvtToggleOn = false;
    }

    /**
     * Called when the NTP comes to the foreground. Applies the synced theme that replaced the
     * persisted theme since the Activity was created, if any, and recreates the Activity so that
     * its dynamic colors follow.
     */
    public void maybeApplyBackgroundUpdateFromDeviceSync() {
        if (mIsPersistedThemeReplacedBySync) {
            // Applies the staged synced background, or resets to default if there is none.
            onBackgroundDataChanged(
                    mSyncedNtpBackgroundData, /* shouldNotifySyncedThemeManager= */ false);
            maybeSaveUserSelectedBackgroundTypeToSharedPreference();
            // Recreate the Activity to safely apply the new image AND the new OS-level dynamic
            // theme colors together.
            if (mNtpThemeStateProvider != null) {
                mNtpThemeStateProvider.notifyApplyThemeChanges();
            }
        }

        mSyncedNtpBackgroundData = null;
        mIsPersistedThemeReplacedBySync = false;
    }

    void setCustomBackgroundInfoForTesting(CustomBackgroundInfo customBackgroundInfo) {
        mCustomBackgroundInfo = customBackgroundInfo;
    }

    @Nullable Bitmap getOriginalBitmapForTesting() {
        return mOriginalBitmap;
    }

    public void setNtpBackgroundDataManagerForTesting(NtpBackgroundDataManager manager) {
        mNtpBackgroundDataManager = manager;
    }

    public @Nullable NtpBackgroundDataBase getSyncedNtpBackgroundData() {
        return mSyncedNtpBackgroundData;
    }

    /**
     * Called from C++ {@code ThemeServiceAndroid} when a Chrome preset color theme is selected
     * (e.g. from the WebUI Customize Chrome side panel).
     *
     * @param themeColorId The selected preset color ID.
     * @param shouldResetImageBackground True if a coalesced {@code UseDefaultTheme()} should clear
     *     an active or staged NTP image background before applying the color.
     */
    @CalledByNative
    @VisibleForTesting
    static void onChromeColorSelectedFromNative(
            @NtpThemeColorId int themeColorId, boolean shouldResetImageBackground) {
        getInstance()
                .applyThemeFromNative(
                        shouldResetImageBackground,
                        /* skipOsThemeColor= */ false,
                        new NtpBackgroundDataColor(
                                PlatformType.ANDROID,
                                themeColorId,
                                /* isChromeColorDailyRefreshEnabled= */ false));
    }

    /**
     * Called from C++ {@code ThemeServiceAndroid} when a custom seed color or grayscale theme is
     * selected (e.g. from the WebUI Customize Chrome side panel).
     *
     * @param primaryLight Primary color in light mode.
     * @param primaryDark Primary color in dark mode.
     * @param backgroundLight Background color in light mode.
     * @param backgroundDark Background color in dark mode.
     * @param shouldResetImageBackground True if a coalesced {@code UseDefaultTheme()} should clear
     *     an active or staged NTP image background before applying the color.
     */
    @CalledByNative
    @VisibleForTesting
    static void onCustomColorSelectedFromNative(
            @ColorInt int primaryLight,
            @ColorInt int primaryDark,
            @ColorInt int backgroundLight,
            @ColorInt int backgroundDark,
            boolean shouldResetImageBackground) {
        getInstance()
                .applyThemeFromNative(
                        shouldResetImageBackground,
                        /* skipOsThemeColor= */ false,
                        new NtpBackgroundDataCustomizedColor(
                                PlatformType.ANDROID,
                                primaryLight,
                                primaryDark,
                                backgroundLight,
                                backgroundDark));
    }

    /**
     * Called from C++ {@code ThemeServiceAndroid} when the default theme or default color is
     * selected (e.g. from the WebUI Customize Chrome side panel).
     *
     * @param shouldResetImageBackground True when invoked from {@code UseDefaultTheme()} ("Reset to
     *     default Chrome"), which resets an active NTP image background; false for a color-only
     *     reset, which preserves an active NTP image background.
     * @param skipOsThemeColor True to skip OS dynamic wallpaper colors and use Chrome's baseline
     *     blue; false to follow OS dynamic wallpaper colors.
     */
    @CalledByNative
    @VisibleForTesting
    static void onDefaultThemeSelectedFromNative(
            boolean shouldResetImageBackground, boolean skipOsThemeColor) {
        getInstance()
                .applyThemeFromNative(
                        shouldResetImageBackground, skipOsThemeColor, /* backgroundData= */ null);
    }

    private boolean hasActiveOrStagedImageBackground() {
        @NtpBackgroundType int effectiveType = mBackgroundType;
        if (mIsPersistedThemeReplacedBySync) {
            effectiveType =
                    mSyncedNtpBackgroundData != null
                            ? mSyncedNtpBackgroundData.getBackgroundType()
                            : NtpBackgroundType.DEFAULT;
        }
        return effectiveType == IMAGE_FROM_DISK || effectiveType == THEME_COLLECTION;
    }

    private void applyThemeFromNative(
            boolean shouldResetImageBackground,
            boolean skipOsThemeColor,
            @Nullable NtpBackgroundDataBase backgroundData) {
        // ThemeServiceAndroid blocks an active BrowserThemeColor via UsingPolicyTheme(), but Java
        // caches both policies in NtpCustomizationPolicyManager until restart. Check here to
        // avoid mutating state or recreating Activities if BrowserThemeColor was cleared
        // mid-session, or when NTPCustomBackgroundEnabled is false (WebUI still allows color picks,
        // while Java disables and wipes all NTP theme colors).
        if (!NtpCustomizationUtils.isNtpThemeCustomizationEnabledByPolicy()
                || NtpCustomizationUtils.getEffectivePolicyThemeColor() != null) {
            return;
        }
        // Color-only picks in WebUI preserve an active or staged native NTP background image so the
        // Java UI keeps the image's extracted theme color; only "Reset to default Chrome" clears
        // it. When the WebUI NTP override is active, any saved native NTP image is legacy and
        // should not block WebUI color picks.
        if (!shouldResetImageBackground
                && !UrlOverrideUtils.isWebUiNtpOverrideEnabled()
                && hasActiveOrStagedImageBackground()) {
            return;
        }

        // isIdentical() compares the background type via equals(), so no separate mBackgroundType
        // check is needed.
        assert (mNtpBackgroundData == null) == (mBackgroundType == NtpBackgroundType.DEFAULT);
        boolean isSameBackground =
                mNtpBackgroundData == null
                        ? backgroundData == null
                        : mNtpBackgroundData.isIdentical(backgroundData);
        // No-op if the active theme and OS-color setting already match (and no pending Sync update
        // has replaced persisted prefs), avoiding redundant Activity recreations and outbound Sync
        // commits. Checked here rather than in C++ (like maybeClearForSyncedBackground()) because
        // this state lives only in Java and can diverge from ThemeService.
        if (!mIsPersistedThemeReplacedBySync
                && isSameBackground
                && NtpCustomizationUtils.shouldSkipOsThemeColor() == skipOsThemeColor) {
            return;
        }
        onBackgroundDataChanged(backgroundData);
        if (skipOsThemeColor) {
            NtpCustomizationUtils.setShouldSkipOsThemeColor(/* skip= */ true);
        }
        // Recreate the Activity to safely apply the new background AND the new OS-level dynamic
        // theme colors together.
        NtpThemeStateProvider.getInstance().notifyApplyThemeChanges();
    }

    @CalledByNativeForTesting
    private static @NtpBackgroundType int getBackgroundTypeForTesting() {
        return getInstance().getBackgroundType();
    }

    @CalledByNativeForTesting
    private static boolean shouldSkipOsThemeColorForTesting() {
        return NtpCustomizationUtils.shouldSkipOsThemeColor();
    }

    @CalledByNativeForTesting
    private static @NtpThemeColorId int getThemeColorIdForTesting() {
        return NtpCustomizationUtils.getNtpThemeColorIdFromSharedPreference();
    }

    @CalledByNativeForTesting
    private static @ColorInt int getPrimaryColorLightForTesting() {
        Integer color = NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference();
        return color != null ? color : 0;
    }

    @CalledByNativeForTesting
    private static void setUploadedImageBackgroundForTesting() {
        NtpCustomizationConfigManager manager = getInstance();
        manager.mBackgroundType = IMAGE_FROM_DISK;
        // Populate mNtpBackgroundData directly (without calling initImageFromDisk()) to keep the
        // invariant with mBackgroundType without starting an async disk read.
        manager.mNtpBackgroundData =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        /* backgroundImageInfo= */ null,
                        /* bitmap= */ null,
                        /* primaryColor= */ null,
                        /* fileIdHash= */ null,
                        manager.mProfileBaseName);
    }

    @CalledByNativeForTesting
    private static void resetFromNativeForTesting() {
        getInstance().resetForTesting(); // IN-TEST
    }
}
