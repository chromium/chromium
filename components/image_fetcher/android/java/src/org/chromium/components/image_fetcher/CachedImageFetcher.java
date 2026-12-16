// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.image_fetcher;

import android.graphics.Bitmap;
import android.graphics.ImageDecoder;
import android.graphics.ImageDecoder.OnHeaderDecodedListener;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.base.Log;
import org.chromium.base.StreamUtil;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.net.NetError;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;

/** ImageFetcher implementation that uses a disk cache. */
@NullMarked
public class CachedImageFetcher extends ImageFetcher {
    private static final String TAG = "CachedImageFetcher";

    static class ImageLoader {
        private static OnHeaderDecodedListener createResizeListener(
                int targetWidth, int targetHeight) {
            return (decoder, info, source) ->
                    ImageFetcher.configureDecoderForResize(
                            decoder, info, targetWidth, targetHeight);
        }

        /**
         * Attempt to load an image from disk with the given filepath.
         *
         * @param filePath The path to the image on disk (including the filename).
         * @param targetWidth The desired width in pixels, or <= 0 to decode at full resolution.
         * @param targetHeight The desired height in pixels, or <= 0 to decode at full resolution.
         * @return The Bitmap that's on disk or null if the there's no file or the decoding failed.
         */
        @Nullable Bitmap tryToLoadImageFromDisk(
                @Nullable String filePath, int targetWidth, int targetHeight) {
            if (filePath == null) return null;
            File file = new File(filePath);
            if (!file.exists()) return null;
            try {
                return ImageDecoder.decodeBitmap(
                        ImageDecoder.createSource(file),
                        createResizeListener(targetWidth, targetHeight));
            } catch (IOException | OutOfMemoryError e) {
                Log.w(TAG, "Failed to decode: %s", filePath, e);
                return null;
            }
        }

        /**
         * Attempt to load a GIF from disk with the given filepath.
         *
         * @param filePath The path to the GIF on disk (including the filename).
         * @return The GIF data that's on disk or null if there's no file or reading failed.
         */
        byte @Nullable [] tryToLoadGifFromDisk(@Nullable String filePath) {
            if (filePath == null) return null;

            FileInputStream fileInputStream = null;
            try {
                File file = new File(filePath);
                byte[] fileBytes = new byte[(int) file.length()];
                fileInputStream = new FileInputStream(filePath);

                int bytesRead = fileInputStream.read(fileBytes);
                if (bytesRead != fileBytes.length) return null;

                return fileBytes;
            } catch (IOException e) {
                Log.w(TAG, "Failed to read: %s", filePath, e);
                return null;
            } finally {
                StreamUtil.closeQuietly(fileInputStream);
            }
        }
    }

    private final ImageLoader mImageLoader;

    /**
     * Creates a CachedImageFetcher with the given bridge.
     *
     * @param imageFetcherBridge Bridge used to interact with native.
     * @param imageLoader Delegate used to load
     */
    CachedImageFetcher(ImageFetcherBridge imageFetcherBridge, ImageLoader imageLoader) {
        super(imageFetcherBridge);
        mImageLoader = imageLoader;
    }

    @Override
    public void destroy() {
        // Do nothing, this lives for the lifetime of the application.
    }

    /** Tries to load the gif from disk, if not it falls back to the bridge. */
    @Override
    public void fetchGif(
            final ImageFetcher.Params params, Callback<ImageDataFetchResult> callback) {
        long startTimeMillis = System.currentTimeMillis();
        PostTask.postTask(
                TaskTraits.USER_VISIBLE,
                () -> {
                    // Try to read the gif from disk, then post back to the ui thread.
                    String filePath = getImageFetcherBridge().getFilePath(params.url);
                    byte[] cachedGifData = mImageLoader.tryToLoadGifFromDisk(filePath);
                    PostTask.postTask(
                            TaskTraits.UI_USER_VISIBLE,
                            () -> {
                                continueFetchGifAfterDisk(
                                        params,
                                        callback,
                                        cachedGifData,
                                        startTimeMillis,
                                        filePath != null);
                            });
                });
    }

    @VisibleForTesting
    void continueFetchGifAfterDisk(
            final ImageFetcher.Params params,
            Callback<ImageDataFetchResult> callback,
            byte @Nullable [] cachedGifData,
            long startTimeMillis,
            boolean hasFilePath) {
        if (cachedGifData != null) {
            callback.onResult(
                    new ImageDataFetchResult(
                            cachedGifData,
                            new RequestMetadata("image/gif", -1, NetError.OK, "from_cache")));
            reportEvent(params.clientName, ImageFetcherEvent.JAVA_DISK_CACHE_HIT);
            getImageFetcherBridge().reportCacheHitTime(params.clientName, startTimeMillis);
            postUpdateImageMetadata(params.url);
        } else {
            if (hasFilePath) {
                reportEvent(params.clientName, ImageFetcherEvent.CACHE_MISS);
            }
            getImageFetcherBridge()
                    .fetchGif(
                            getConfig(),
                            params,
                            (ImageDataFetchResult gifFromNativeFetchResult) -> {
                                if (gifFromNativeFetchResult.imageData == null) {
                                    gifFromNativeFetchResult =
                                            new ImageDataFetchResult(
                                                    new byte[0],
                                                    new RequestMetadata(
                                                            "image/gif",
                                                            -1,
                                                            NetError.OK,
                                                            "from_native_empty_result"));
                                }
                                callback.onResult(gifFromNativeFetchResult);
                                getImageFetcherBridge()
                                        .reportTotalFetchTimeFromNative(
                                                params.clientName, startTimeMillis);
                            });
        }
    }

    @Override
    public void fetchImage(final Params params, Callback<@Nullable Bitmap> callback) {
        long startTimeMillis = System.currentTimeMillis();
        PostTask.postTask(
                TaskTraits.USER_VISIBLE,
                () -> {
                    // Try to read the bitmap from disk, then post back to the ui thread.
                    String filePath = getImageFetcherBridge().getFilePath(params.url);
                    Bitmap bitmap =
                            mImageLoader.tryToLoadImageFromDisk(
                                    filePath,
                                    params.shouldResize ? params.width : 0,
                                    params.shouldResize ? params.height : 0);
                    PostTask.postTask(
                            TaskTraits.UI_USER_VISIBLE,
                            () -> {
                                continueFetchImageAfterDisk(
                                        params,
                                        callback,
                                        bitmap,
                                        startTimeMillis,
                                        filePath != null);
                            });
                });
    }

    @Override
    public void fetchImageWithRequestMetadata(
            final Params params, Callback<ImageFetchResult> callback) {
        long startTimeMillis = System.currentTimeMillis();
        PostTask.postTask(
                TaskTraits.USER_VISIBLE,
                () -> {
                    // Try to read the bitmap from disk, then post back to the ui thread.
                    String filePath = getImageFetcherBridge().getFilePath(params.url);
                    Bitmap bitmap =
                            mImageLoader.tryToLoadImageFromDisk(
                                    filePath,
                                    params.shouldResize ? params.width : 0,
                                    params.shouldResize ? params.height : 0);
                    PostTask.postTask(
                            TaskTraits.UI_USER_VISIBLE,
                            () -> {
                                continueFetchImageWithRequestMetadataAfterDisk(
                                        params,
                                        callback,
                                        bitmap,
                                        startTimeMillis,
                                        filePath != null);
                            });
                });
    }

    @VisibleForTesting
    void continueFetchImageAfterDisk(
            final ImageFetcher.Params params,
            Callback<@Nullable Bitmap> callback,
            @Nullable Bitmap cachedBitmap,
            long startTimeMillis,
            boolean hasFilePath) {
        if (cachedBitmap != null) {
            callback.onResult(cachedBitmap);
            reportEvent(params.clientName, ImageFetcherEvent.JAVA_DISK_CACHE_HIT);
            getImageFetcherBridge().reportCacheHitTime(params.clientName, startTimeMillis);
            postUpdateImageMetadata(params.url);
        } else {
            if (hasFilePath) {
                reportEvent(params.clientName, ImageFetcherEvent.CACHE_MISS);
            }
            getImageFetcherBridge()
                    .fetchImage(
                            getConfig(),
                            params,
                            (@Nullable Bitmap bitmapFromNative) -> {
                                callback.onResult(bitmapFromNative);
                                getImageFetcherBridge()
                                        .reportTotalFetchTimeFromNative(
                                                params.clientName, startTimeMillis);
                            });
        }
    }

    @VisibleForTesting
    void continueFetchImageWithRequestMetadataAfterDisk(
            final ImageFetcher.Params params,
            Callback<ImageFetchResult> callback,
            @Nullable Bitmap cachedBitmap,
            long startTimeMillis,
            boolean hasFilePath) {
        if (cachedBitmap != null) {
            callback.onResult(
                    new ImageFetchResult(
                            cachedBitmap,
                            new RequestMetadata("unknown", -1, NetError.OK, "from_cache")));
            reportEvent(params.clientName, ImageFetcherEvent.JAVA_DISK_CACHE_HIT);
            getImageFetcherBridge().reportCacheHitTime(params.clientName, startTimeMillis);
            postUpdateImageMetadata(params.url);
        } else {
            if (hasFilePath) {
                reportEvent(params.clientName, ImageFetcherEvent.CACHE_MISS);
            }
            getImageFetcherBridge()
                    .fetchImageWithRequestMetadata(
                            getConfig(),
                            params,
                            (ImageFetchResult bitmapFromNativeFetchResult) -> {
                                callback.onResult(bitmapFromNativeFetchResult);
                                getImageFetcherBridge()
                                        .reportTotalFetchTimeFromNative(
                                                params.clientName, startTimeMillis);
                            });
        }
    }

    private void postUpdateImageMetadata(String url) {
        PostTask.postTask(
                TaskTraits.UI_BEST_EFFORT, () -> getImageFetcherBridge().updateImageMetadata(url));
    }

    @Override
    public void clear() {}

    @Override
    public @ImageFetcherConfig int getConfig() {
        return ImageFetcherConfig.DISK_CACHE_ONLY;
    }
}
