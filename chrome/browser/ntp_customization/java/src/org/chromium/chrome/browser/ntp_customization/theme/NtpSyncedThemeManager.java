// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization.theme;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType.THEME_COLLECTION;

import android.content.Context;
import android.graphics.Bitmap;

import androidx.annotation.ColorInt;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.CallbackController;
import org.chromium.base.ContextUtils;
import org.chromium.base.ObserverList;
import org.chromium.base.ResettersForTesting;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationConfigManager;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorInfo.NtpThemeColorId;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.CustomBackgroundInfo;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataBase;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataColor;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataCustomizedColor;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataThemeCollection;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataUploadImage;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.PlatformType;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.components.image_fetcher.ImageFetcher;

/**
 * Observes the profile's NtpSyncedThemeBridge and reports committed theme changes to it. The
 * manager is process-wide while its state is profile-scoped, so it releases that state when the
 * profile is destroyed.
 */
@NullMarked
public class NtpSyncedThemeManager
        implements NtpSyncedThemeBridge.Observer, ProfileManager.Observer {
    private static @Nullable NtpSyncedThemeManager sInstanceForTesting;

    /** Static class that implements the initialization-on-demand holder idiom. */
    private static class LazyHolder {
        static final NtpSyncedThemeManager INSTANCE = new NtpSyncedThemeManager();
    }

    /** Returns the singleton instance of {@link NtpSyncedThemeManager}. */
    public static NtpSyncedThemeManager getInstance() {
        if (sInstanceForTesting != null) {
            return sInstanceForTesting;
        }
        return LazyHolder.INSTANCE;
    }

    // The application context. Sync callbacks can arrive while no Activity exists, so this is the
    // only context available. It must not be used to derive a color from the theme, e.g. via
    // NtpThemeColorUtils#getDefaultBackgroundColor().
    private final Context mContext;
    private final NtpCustomizationConfigManager mNtpCustomizationConfigManager;
    // The profile this manager is attached to.
    private @Nullable Profile mProfile;
    private @Nullable ImageFetcher mImageFetcher;
    private @Nullable NtpSyncedThemeBridge mNtpSyncedThemeBridge;
    // Cancels the callback of the in-flight download when a newer download starts or the current
    // download is invalidated (by a local theme commit, a synced Chrome color or custom color, a
    // default theme reset, or destroy), so that any stale result is dropped when it arrives. Sync
    // wins over a pre-fetch: a sync update replaces an in-flight pre-fetch, while a pre-fetch is
    // ignored during a sync download.
    private @Nullable CallbackController mDownloadCallbackController;
    // Whether a synced theme collection image is actively downloading via mImageFetcher, i.e. a
    // synced theme is about to be applied, rather than the next image pre-fetched for the local
    // daily refresh.
    private boolean mIsSyncedImageDownloading;
    // Callbacks waiting for initial theme sync and any in-flight sync image download to complete.
    private final ObserverList<Runnable> mReadinessCallbacks = new ObserverList<>();

    private NtpSyncedThemeManager() {
        this(NtpCustomizationConfigManager.getInstance());
    }

    /**
     * Creates a manager that isn't attached to any profile yet; see {@link
     * #onFinishNativeInitialization(Profile)}.
     *
     * @param ntpCustomizationConfigManager The config manager which receives the synced themes and
     *     reports the locally committed ones. Injected so tests can pass a spy or a mock.
     */
    @VisibleForTesting
    NtpSyncedThemeManager(NtpCustomizationConfigManager ntpCustomizationConfigManager) {
        mContext = ContextUtils.getApplicationContext();
        mNtpCustomizationConfigManager = ntpCustomizationConfigManager;
    }

    /**
     * Attaches the manager to the given profile: observes {@link ProfileManager} and the profile's
     * {@link NtpSyncedThemeBridge}, and creates the {@link ImageFetcher}. Calling this again with
     * the same profile is a no-op; calling it with a different profile releases the previous
     * profile's state first. The state is also released when the profile is destroyed.
     *
     * @param profile The original (non-incognito) profile.
     */
    public void onFinishNativeInitialization(Profile profile) {
        // On tablets, this method is called regardless of the policy, so guard here. The policy is
        // fixed for the lifetime of the process.
        if (!NtpCustomizationUtils.isNtpThemeEditableByUser()) return;

        if (mProfile == profile) return;

        if (mProfile != null) {
            destroy();
        }
        ProfileManager.addObserver(this);
        mProfile = profile;
        mImageFetcher = NtpCustomizationUtils.createNetworkImageFetcher(profile);
        mNtpSyncedThemeBridge = NtpSyncedThemeBridge.getForProfile(profile);
        mNtpSyncedThemeBridge.setObserver(this);
        // A theme synced before the observer attached is only stored in native preferences.
        mNtpSyncedThemeBridge.getStoredContinuousThemeAndNotify();
        maybeNotifyReadinessCallbacks();
    }

    /**
     * Releases the profile-dependent state: stops observing {@link ProfileManager} and the {@link
     * NtpSyncedThemeBridge}, destroys the {@link ImageFetcher}, and drops any in-flight download
     * bookkeeping.
     */
    public void destroy() {
        if (mNtpSyncedThemeBridge != null) {
            mNtpSyncedThemeBridge.resetObserver();
            mNtpSyncedThemeBridge = null;
        }
        if (mImageFetcher != null) {
            mImageFetcher.destroy();
            mImageFetcher = null;
        }
        ProfileManager.removeObserver(this);
        mProfile = null;
        invalidateInFlightDownload();
        mReadinessCallbacks.clear();
    }

    @Override
    public void onProfileAdded(Profile profile) {}

    /**
     * Releases the attached profile's state before its KeyedServices, including the native side of
     * {@link NtpSyncedThemeBridge}, are shut down: ProfileImpl's destructor sends this notification
     * first. {@link #destroy()} makes no JNI calls, so it is safe at this point.
     */
    @Override
    public void onProfileDestroyed(Profile profile) {
        if (profile == mProfile) destroy();
    }

    /**
     * Pre-fetches the next image for a daily refresh theme collection if one has not been fetched
     * yet. Called when a collection is applied and at deferred startup.
     */
    public void maybeFetchNextThemeCollectionImage() {
        // Skip if unattached, a theme image (synced or pre-fetched) is already downloading, or a
        // synced theme is waiting to be applied. Applying the synced theme clears the next daily
        // refresh image and fetches a new one if daily refresh is enabled.
        if (mNtpSyncedThemeBridge == null
                || mDownloadCallbackController != null
                || mNtpCustomizationConfigManager.getSyncedNtpBackgroundData() != null) {
            return;
        }

        if (NtpCustomizationUtils.getNtpBackgroundType() != THEME_COLLECTION) {
            return;
        }

        CustomBackgroundInfo customBackgroundInfo =
                NtpCustomizationUtils.getCustomBackgroundInfoFromSharedPreference();
        if (customBackgroundInfo == null || !customBackgroundInfo.isDailyRefreshEnabled) {
            return;
        }

        if (NtpCustomizationUtils.getDailyRefreshCustomBackgroundInfoFromSharedPreference()
                != null) {
            return;
        }

        mNtpSyncedThemeBridge.fetchNextThemeCollectionImage();
    }

    /**
     * Called when the theme collection background in native preferences was updated, either by sync
     * or by the local daily refresh pre-fetching the next image.
     *
     * @param info The {@link CustomBackgroundInfo} containing custom background info.
     * @param primaryColor The synced primary color, or {@code null} if none was provided.
     * @param isImageFromSync True if the background arrived from sync; false if it is the next
     *     image pre-fetched for the local daily refresh.
     */
    @Override
    public void onThemeCollectionImageAvailable(
            @Nullable CustomBackgroundInfo info,
            @Nullable @ColorInt Integer primaryColor,
            boolean isImageFromSync) {
        if (info == null
                || !info.backgroundUrl.isValid()
                || info.backgroundUrl.isEmpty()
                || mImageFetcher == null) {
            return;
        }

        if (isImageFromSync) {
            onContinuousSyncedThemeCollectionImageAvailable(info, primaryColor);
        } else {
            onDailyRefreshImagePrefetchAvailable(info);
        }
    }

    /**
     * Downloads a theme collection image which arrived from sync, unless this device already shows
     * the theme. It supersedes any in-flight download first, including the next image pre-fetched
     * for the local daily refresh, which is the older choice.
     *
     * @param info The {@link CustomBackgroundInfo} containing theme collection metadata.
     * @param primaryColor The synced primary color, or {@code null} if none was provided.
     */
    private void onContinuousSyncedThemeCollectionImageAvailable(
            CustomBackgroundInfo info, @Nullable @ColorInt Integer primaryColor) {
        invalidateInFlightDownload();

        // Only used for the comparison below, so the image fields stay null. A non-null
        // fileIdHash would have the constructor create the image directory on disk.
        NtpBackgroundDataThemeCollection candidate =
                new NtpBackgroundDataThemeCollection(
                        PlatformType.ANDROID,
                        info,
                        /* backgroundImageInfo= */ null,
                        /* bitmap= */ null,
                        primaryColor,
                        /* fileIdHash= */ null,
                        getProfileBaseName());
        if (NtpCustomizationUtils.isSyncedBackgroundPersisted(candidate)) {
            // Native sends its stored theme again at startup. Skip it if this device already uses
            // that theme. With daily refresh, native's copy holds the next image it pre-fetched,
            // not the image shown now, so only the collection is compared.
            maybeNotifyReadinessCallbacks();
            return;
        }

        downloadThemeCollectionImage(info, primaryColor, /* isImageFromSync= */ true);
    }

    /**
     * Downloads the next image which native pre-fetched for the local daily refresh. Native only
     * reports it here (NtpAndroidCustomBackgroundService::NotifyAboutBackgrounds); manual
     * selections and the initial daily refresh setup go to NtpThemeCollectionBridge instead.
     *
     * @param info The {@link CustomBackgroundInfo} containing theme collection metadata.
     */
    private void onDailyRefreshImagePrefetchAvailable(CustomBackgroundInfo info) {
        if (mIsSyncedImageDownloading) {
            // The synced image is the newer user choice, so the pre-fetch mustn't replace it.
            return;
        }

        invalidateInFlightDownload();
        downloadThemeCollectionImage(info, /* primaryColor= */ null, /* isImageFromSync= */ false);
    }

    /**
     * Starts downloading the given image as the in-flight download, replacing any previous one.
     *
     * @param info The {@link CustomBackgroundInfo} containing theme collection metadata.
     * @param primaryColor The synced primary color, or {@code null} if none was provided.
     * @param isImageFromSync True if the image arrived from sync; false if it is the next image
     *     pre-fetched for the local daily refresh.
     */
    private void downloadThemeCollectionImage(
            CustomBackgroundInfo info,
            @Nullable @ColorInt Integer primaryColor,
            boolean isImageFromSync) {
        mDownloadCallbackController = new CallbackController();
        mIsSyncedImageDownloading = isImageFromSync;
        NtpCustomizationUtils.fetchThemeCollectionImage(
                assumeNonNull(mImageFetcher),
                info.backgroundUrl,
                mDownloadCallbackController.makeCancelable(
                        (bitmap) ->
                                handleFetchedThemeCollectionImage(
                                        info, bitmap, primaryColor, isImageFromSync)));
    }

    /**
     * Called when a Chrome color has arrived from sync, or was replayed from native preferences.
     *
     * @param colorId The synced color ID.
     * @param isDailyRefreshEnabled Whether daily refresh is enabled for the color.
     */
    @Override
    public void onChromeColorSynced(@NtpThemeColorId int colorId, boolean isDailyRefreshEnabled) {
        if (colorId <= NtpThemeColorId.DEFAULT || colorId >= NtpThemeColorId.NUM_ENTRIES) {
            onDefaultThemeSynced();
            return;
        }

        invalidateInFlightDownload();

        NtpBackgroundDataColor colorData =
                new NtpBackgroundDataColor(PlatformType.ANDROID, colorId, isDailyRefreshEnabled);
        mNtpCustomizationConfigManager.onSyncedChromeColorChanged(colorData);
        maybeNotifyReadinessCallbacks();
    }

    /**
     * Called when a custom color has arrived from sync, or was replayed from native preferences.
     *
     * @param primaryColorLight The primary color in light mode.
     * @param primaryColorDark The primary color in dark mode.
     * @param backgroundColorLight The background color in light mode.
     * @param backgroundColorDark The background color in dark mode.
     */
    @Override
    public void onCustomColorSynced(
            @ColorInt int primaryColorLight,
            @ColorInt int primaryColorDark,
            @ColorInt int backgroundColorLight,
            @ColorInt int backgroundColorDark) {
        invalidateInFlightDownload();

        NtpBackgroundDataCustomizedColor customizedColorData =
                new NtpBackgroundDataCustomizedColor(
                        PlatformType.ANDROID,
                        primaryColorLight,
                        primaryColorDark,
                        backgroundColorLight,
                        backgroundColorDark);
        mNtpCustomizationConfigManager.onSyncedCustomizedColorChanged(customizedColorData);
        maybeNotifyReadinessCallbacks();
    }

    /** Called when the theme is reset to default from sync. */
    @Override
    public void onDefaultThemeSynced() {
        invalidateInFlightDownload();
        mNtpCustomizationConfigManager.onSyncedDefaultThemeReset();
        maybeNotifyReadinessCallbacks();
    }

    @Override
    public void onThemeSyncReady() {
        maybeNotifyReadinessCallbacks();
    }

    /**
     * Called by {@link NtpCustomizationConfigManager} when an NTP theme change is committed
     * locally, to write it to native for outbound sync.
     *
     * @param data The newly chosen background data, or {@code null} for a reset to default.
     */
    public void onThemeCommitted(@Nullable NtpBackgroundDataBase data) {
        // The user's local selection supersedes any in-flight download. If the download completed
        // first, its staged result was already discarded by
        // NtpCustomizationConfigManager#clearPendingSyncedBackgroundAndSharedPreference.
        invalidateInFlightDownload();
        maybeNotifyReadinessCallbacks();
        if (mNtpSyncedThemeBridge == null) {
            return;
        }

        // 2. Default Chrome Theme
        if (data == null || data.getBackgroundType() == NtpBackgroundType.DEFAULT) {
            mNtpSyncedThemeBridge.resetCustomBackgroundInfo();
            return;
        }

        // 3. Chrome Color Theme
        if (data instanceof NtpBackgroundDataColor colorData) {
            int colorId = colorData.getThemeColorId();
            if (colorId <= NtpThemeColorId.DEFAULT || colorId >= NtpThemeColorId.NUM_ENTRIES) {
                // A color id outside the valid range means "no Chrome color", so commit a reset
                // instead. Mirrors NtpCustomizationConfigManager#onBackgroundDataChanged, which
                // routes NtpThemeColorId.DEFAULT to onBackgroundReset().
                mNtpSyncedThemeBridge.resetCustomBackgroundInfo();
                return;
            }
            mNtpSyncedThemeBridge.setChromeColor(colorData);
            return;
        }

        // 3b. Custom Hex Color Theme
        // Custom color sync is not supported yet; keep it local to this device.
        // TODO(crbug.com/488439751): Support syncing custom hex colors across devices.
        if (data instanceof NtpBackgroundDataCustomizedColor
                || data.getBackgroundType() == NtpBackgroundType.COLOR_FROM_HEX) {
            mNtpSyncedThemeBridge.selectLocalTheme();
            return;
        }

        // 4. Local Uploaded Image
        if (data instanceof NtpBackgroundDataUploadImage) {
            mNtpSyncedThemeBridge.selectLocalTheme();
            return;
        }

        // 5. Theme Collection Image (From Picker or Local History)
        if (data instanceof NtpBackgroundDataThemeCollection collectionData) {
            CustomBackgroundInfo info = collectionData.getCustomBackgroundInfo();
            mNtpSyncedThemeBridge.updateCustomBackgroundPrefsWithColor(
                    info.backgroundUrl,
                    info.collectionId,
                    info.attributionLine1,
                    info.attributionLine2,
                    info.attributionActionUrl,
                    collectionData.getPrimaryColor(),
                    info.isDailyRefreshEnabled);
            return;
        }
    }

    /**
     * Handles the downloaded theme collection bitmap image. A superseded download is canceled via
     * {@link #mDownloadCallbackController} before reaching this method.
     *
     * @param info The {@link CustomBackgroundInfo} containing theme collection metadata.
     * @param bitmap The fetched background image bitmap, or {@code null} if downloading failed.
     * @param syncedPrimaryColor The primary color provided by sync, or {@code null} if not present.
     * @param isImageFromSync True if the image arrived from sync; false if it was pre-fetched for
     *     the local daily refresh.
     */
    private void handleFetchedThemeCollectionImage(
            CustomBackgroundInfo info,
            @Nullable Bitmap bitmap,
            @Nullable @ColorInt Integer syncedPrimaryColor,
            boolean isImageFromSync) {
        resetDownloadCallbackController();
        if (isImageFromSync) {
            onSyncedThemeCollectionImageFetched(info, bitmap, syncedPrimaryColor);
        } else {
            onDailyRefreshImagePrefetched(info, bitmap);
        }
    }

    /** Drops the result of any in-flight download. */
    private void invalidateInFlightDownload() {
        resetDownloadCallbackController();
        mIsSyncedImageDownloading = false;
    }

    /** Cancels and clears the {@link CallbackController} for the in-flight download, if any. */
    private void resetDownloadCallbackController() {
        if (mDownloadCallbackController != null) {
            mDownloadCallbackController.destroy();
            mDownloadCallbackController = null;
        }
    }

    /**
     * Applies a theme collection image synced from another device, and notifies any waiting
     * readiness callbacks. With daily refresh, the image is the first image of the other device.
     * After it is applied, this device picks its own next images.
     *
     * <p>If the download failed, nothing is applied and there is no retry here. Native has saved
     * the synced theme and sends it again at the next startup.
     *
     * @param info The {@link CustomBackgroundInfo} containing theme collection metadata.
     * @param bitmap The fetched background image bitmap, or {@code null} if downloading failed.
     * @param syncedPrimaryColor The primary color provided by sync, or {@code null} if not present.
     */
    private void onSyncedThemeCollectionImageFetched(
            CustomBackgroundInfo info,
            @Nullable Bitmap bitmap,
            @Nullable @ColorInt Integer syncedPrimaryColor) {
        mIsSyncedImageDownloading = false;
        if (bitmap == null) {
            maybeNotifyReadinessCallbacks();
            return;
        }

        NtpBackgroundDataThemeCollection themeCollectionData =
                new NtpBackgroundDataThemeCollection(
                        PlatformType.ANDROID,
                        info,
                        NtpCustomizationUtils.getDefaultBackgroundImageInfo(mContext, bitmap),
                        bitmap,
                        syncedPrimaryColor,
                        /* fileIdHash= */ NtpCustomizationUtils.getFileIdHashFromUrl(
                                info.backgroundUrl),
                        getProfileBaseName());
        mNtpCustomizationConfigManager.onSyncedThemeCollectionImageChanged(themeCollectionData);
        maybeNotifyReadinessCallbacks();
    }

    /**
     * Saves the next image pre-fetched for the local daily refresh.
     *
     * @param info The {@link CustomBackgroundInfo} containing theme collection metadata.
     * @param bitmap The fetched background image bitmap, or {@code null} if downloading failed.
     */
    private void onDailyRefreshImagePrefetched(CustomBackgroundInfo info, @Nullable Bitmap bitmap) {
        if (bitmap == null) return;

        NtpCustomizationUtils.saveDailyRefreshBackgroundInfo(
                info,
                bitmap,
                NtpCustomizationUtils.getDefaultBackgroundImageInfo(mContext, bitmap),
                getProfileBaseName());
    }

    /**
     * Returns the base name of the attached profile. Only called while attached, i.e. from the
     * {@link NtpSyncedThemeBridge} observer or a download callback, which are both released in
     * {@link #destroy()}.
     */
    private String getProfileBaseName() {
        return assumeNonNull(mProfile).getBaseName();
    }

    /**
     * Returns whether the initial Android theme sync has completed and no synced theme collection
     * image download is currently in flight.
     */
    public boolean isSyncedThemeReady() {
        return mNtpSyncedThemeBridge != null
                && mNtpSyncedThemeBridge.isThemeSyncReady()
                && !mIsSyncedImageDownloading;
    }

    /**
     * Registers a one-shot callback to be invoked once {@link #isSyncedThemeReady()} is true. If
     * already ready, the callback is invoked immediately.
     */
    public void addOneShotReadinessCallback(Runnable callback) {
        if (isSyncedThemeReady()) {
            callback.run();
            return;
        }

        mReadinessCallbacks.addObserver(callback);
    }

    /** Removes a previously registered readiness callback. */
    public void removeReadinessCallback(Runnable callback) {
        mReadinessCallbacks.removeObserver(callback);
    }

    /**
     * Notifies all registered readiness callbacks if the synced theme is ready, and clears the
     * registered callbacks afterward.
     */
    private void maybeNotifyReadinessCallbacks() {
        if (!isSyncedThemeReady()) {
            return;
        }

        for (Runnable callback : mReadinessCallbacks) {
            callback.run();
        }
        mReadinessCallbacks.clear();
    }

    /** Returns whether a synced theme collection image is currently downloading. */
    public boolean isContinuousSyncedImageDownloading() {
        return mIsSyncedImageDownloading;
    }

    public static void setInstanceForTesting(@Nullable NtpSyncedThemeManager instance) {
        sInstanceForTesting = instance;
        ResettersForTesting.register(() -> sInstanceForTesting = null);
    }
}
