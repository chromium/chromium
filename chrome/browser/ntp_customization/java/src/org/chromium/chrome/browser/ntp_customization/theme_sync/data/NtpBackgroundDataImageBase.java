// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization.theme_sync.data;

import android.graphics.Bitmap;

import androidx.annotation.ColorInt;
import androidx.annotation.VisibleForTesting;

import org.json.JSONException;
import org.json.JSONObject;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationConfigManager;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.CustomBackgroundInfo;
import org.chromium.chrome.browser.ntp_customization.theme.upload_image.BackgroundImageInfo;

/** Base data class for NTP image-based background data. */
@NullMarked
public abstract class NtpBackgroundDataImageBase extends NtpBackgroundDataBase {
    @VisibleForTesting static final String IS_BITMAP_SAVED_KEY = "isBitmapSaved";

    // The base name of the profile which owns the image file. It isn't saved to JSON, since the
    // history data is saved per profile.
    private final String mProfileBaseName;

    private @Nullable BackgroundImageInfo mBackgroundImageInfo;
    // The mFileIdHash isn't null when NTP theme sync is enabled.
    private @Nullable String mFileIdHash;
    // The mLastUploadImageFilePath isn't null when mFileIdHash isn't null.
    private @Nullable String mLastUploadImageFilePath;
    private @Nullable Bitmap mBitmap;
    private boolean mIsBitmapSaved;
    // The primary seed color of this background. NtpBackgroundDataThemeCollection#equals leaves it
    // out, so that a theme collection entry keeps its identity when the color is lazily computed
    // or updated from sync, whereas NtpBackgroundDataUploadImage#equals compares it. Use
    // #isIdentical to tell whether the color has changed.
    private @Nullable @ColorInt Integer mPrimaryColor;

    /**
     * @param platformType The platform type of the device.
     * @param backgroundImageInfo The background image info containing matrices and window sizes.
     * @param bitmap The local bitmap, not synced.
     * @param primaryColor The primary color of the background image.
     * @param fileIdHash The ID hash of the image file.
     * @param profileBaseName The base name of the profile which owns the image file.
     */
    protected NtpBackgroundDataImageBase(
            @PlatformType int platformType,
            @Nullable BackgroundImageInfo backgroundImageInfo,
            @Nullable Bitmap bitmap,
            @Nullable @ColorInt Integer primaryColor,
            @Nullable String fileIdHash,
            String profileBaseName) {
        super(platformType);
        mProfileBaseName = profileBaseName;
        mBackgroundImageInfo = backgroundImageInfo;
        mBitmap = bitmap;
        mPrimaryColor = primaryColor;

        setFileIdHash(fileIdHash);
    }

    /** Returns the subdirectory name for saving the image file. */
    public abstract String getImageDirName();

    /** Returns the base name of the profile which owns the image file. */
    public String getProfileBaseName() {
        return mProfileBaseName;
    }

    /** Returns the bitmap for preview, or null if not available. */
    public @Nullable Bitmap getPreviewBitmap() {
        return null;
    }

    /** Returns the file path of the last uploaded image. */
    public @Nullable String getLastUploadImageFilePath() {
        return mLastUploadImageFilePath;
    }

    /** Returns the background image info containing matrices and window sizes. */
    public @Nullable BackgroundImageInfo getBackgroundImageInfo() {
        return mBackgroundImageInfo;
    }

    /** Sets the background image info containing matrices and window sizes. */
    public void setBackgroundImageInfo(@Nullable BackgroundImageInfo info) {
        mBackgroundImageInfo = info;
    }

    /** Returns the local bitmap, which is not synced. */
    public @Nullable Bitmap getBitmap() {
        return mBitmap;
    }

    /** Sets the bitmap. */
    public void setBitmap(@Nullable Bitmap bitmap) {
        mBitmap = bitmap;
    }

    /** Returns whether the bitmap has been saved to the device as a file. */
    public boolean isBitmapSaved() {
        return mIsBitmapSaved;
    }

    /**
     * Sets whether the bitmap has been saved to the device as a file.
     *
     * @param isBitmapSaved Whether the bitmap has been saved.
     */
    public void setIsBitmapSaved(boolean isBitmapSaved) {
        mIsBitmapSaved = isBitmapSaved;
    }

    /** Returns the {@link CustomBackgroundInfo} if it's a theme collection, or null otherwise. */
    public @Nullable CustomBackgroundInfo getCustomBackgroundInfo() {
        return null;
    }

    /**
     * Sets the primary color of the background image.
     *
     * @param primaryColor The primary color to set.
     */
    public void setPrimaryColor(@Nullable @ColorInt Integer primaryColor) {
        mPrimaryColor = primaryColor;
    }

    /** Returns the primary color of the background image. */
    public @Nullable @ColorInt Integer getPrimaryColor() {
        return mPrimaryColor;
    }

    /** Returns the file ID hash of the background image. */
    public @Nullable String getFileIdHash() {
        return mFileIdHash;
    }

    /**
     * Sets the file ID hash of the background image and updates the last upload image file path.
     *
     * @param fileIdHash The file ID hash to set.
     */
    public void setFileIdHash(@Nullable String fileIdHash) {
        mFileIdHash = fileIdHash;
        if (mFileIdHash != null) {
            mLastUploadImageFilePath =
                    NtpCustomizationUtils.createThemeImageFileInDir(
                                    mFileIdHash, getImageDirName(), mProfileBaseName)
                            .getAbsolutePath();
        } else {
            mLastUploadImageFilePath = null;
        }
    }

    // NtpBackgroundDataBase implementations.
    @Override
    public void getBitmapOrLoadImage(Callback<@Nullable Bitmap> onImageLoadedCallback) {
        if (mBitmap != null) {
            onImageLoadedCallback.onResult(mBitmap);
            return;
        }

        NtpBackgroundDataBase currentBackgroundData =
                NtpCustomizationConfigManager.getInstance().getNtpBackgroundData();
        if (currentBackgroundData instanceof NtpBackgroundDataImageBase imageBaseData
                && hasSameImage(imageBaseData)) {
            borrowFromCurrentBackground(imageBaseData);
            onImageLoadedCallback.onResult(mBitmap);
        } else if (getPreviewBitmap() != null) {
            onImageLoadedCallback.onResult(getPreviewBitmap());
        } else {
            NtpBackgroundDataUtils.loadImage(
                    (result) -> {
                        mBitmap = result;
                        onImageLoadedCallback.onResult(mBitmap);
                    },
                    mLastUploadImageFilePath,
                    mProfileBaseName);
        }
    }

    /**
     * Returns whether this background and {@code other} show the same image, whatever their colors,
     * so that the bitmap and the image file of one fit the other. See the class comment of {@link
     * NtpBackgroundDataBase}.
     *
     * <p>{@link #equals} is enough for an uploaded image, since it compares the image file. A theme
     * collection compares the image URL instead, see {@link
     * NtpBackgroundDataThemeCollection#hasSameImage}.
     */
    public boolean hasSameImage(@Nullable NtpBackgroundDataBase other) {
        return equals(other);
    }

    /**
     * Borrows the bitmap of the current background, which shows the same image as this one, as well
     * as its {@link BackgroundImageInfo}, primary color and file ID hash if this one doesn't have
     * them yet. This completes e.g. a recommended theme collection card, which only has a preview
     * bitmap, so that it can be applied without fetching the image.
     *
     * @param currentBackgroundData The current background, which shows the same image as this one.
     */
    private void borrowFromCurrentBackground(NtpBackgroundDataImageBase currentBackgroundData) {
        mBitmap = currentBackgroundData.getBitmap();
        if (mBackgroundImageInfo == null) {
            mBackgroundImageInfo = currentBackgroundData.getBackgroundImageInfo();
        }
        if (mPrimaryColor == null) {
            mPrimaryColor = currentBackgroundData.getPrimaryColor();
        }
        if (mFileIdHash == null) {
            setFileIdHash(currentBackgroundData.getFileIdHash());
        }
    }

    @Override
    public JSONObject toJson() throws JSONException {
        JSONObject json = super.toJson();
        json.put(IS_BITMAP_SAVED_KEY, mIsBitmapSaved);
        if (mPrimaryColor != null) {
            json.put(PRIMARY_COLOR_KEY, mPrimaryColor);
        }
        if (mFileIdHash != null) {
            json.put(FILE_ID_HASH_KEY, mFileIdHash);
        }
        if (mBackgroundImageInfo != null) {
            json.put(BACKGROUND_IMAGE_INFO_KEY, mBackgroundImageInfo.toJson());
        }
        return json;
    }

    /** Reads the isBitmapSaved value from the given JSON and sets it on this object. */
    public void setIsBitmapSavedFromJson(JSONObject json) {
        setIsBitmapSaved(json.optBoolean(IS_BITMAP_SAVED_KEY, false));
    }

    @Override
    public @Nullable Bitmap getImageBitmapForTesting() {
        return mBitmap;
    }
}
