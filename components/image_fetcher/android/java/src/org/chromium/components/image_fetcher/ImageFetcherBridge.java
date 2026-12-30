// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.image_fetcher;

import android.graphics.Bitmap;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.Callback;
import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.embedder_support.simple_factory_key.SimpleFactoryKeyHandle;
import org.chromium.net.NetError;

/** Provides access to native implementations of ImageFetcher for the given browser context. */
@JNINamespace("image_fetcher")
@NullMarked
public class ImageFetcherBridge {
    private final SimpleFactoryKeyHandle mSimpleFactoryKeyHandle;

    /**
     * Get the ImageFetcherBridge for the given browser context.
     *
     * @param simpleFactoryKeyHandle   The SimpleFactoryKeyHandle for which the ImageFetcherBridge
     *         is returned.
     * @return The ImageFetcherBridge for the given browser context.
     */
    public static ImageFetcherBridge getForSimpleFactoryKeyHandle(
            SimpleFactoryKeyHandle simpleFactoryKeyHandle) {
        ThreadUtils.assertOnUiThread();

        return new ImageFetcherBridge(simpleFactoryKeyHandle);
    }

    /**
     * Creates a ImageFetcherBridge for the given browser context.
     *
     * @param SimpleFactoryKeyHandle The SimpleFactoryKeyHandle for which the ImageFetcherBridge is
     *         returned.
     */
    @VisibleForTesting
    ImageFetcherBridge(SimpleFactoryKeyHandle simpleFactoryKeyHandle) {
        mSimpleFactoryKeyHandle = simpleFactoryKeyHandle;
    }

    /**
     * Get the full path of the given url on disk.
     *
     * @param url The url to hash.
     * @return The full path to the resource on disk.
     */
    public @Nullable String getFilePath(String url) {
        return ImageFetcherBridgeJni.get().getFilePath(mSimpleFactoryKeyHandle, url);
    }

    /**
     * Fetch a gif from native or null if the gif can't be fetched or decoded.
     *
     * @param config The configuration of the image fetcher.
     * @param params The parameters to specify image fetching details.
     * @param callback The callback to call when the gif is ready. The callback will be invoked on
     *     the same thread it was called on.
     */
    public void fetchGif(
            @ImageFetcherConfig int config,
            final ImageFetcher.Params params,
            Callback<ImageDataFetchResult> callback) {
        ImageFetcherBridgeJni.get()
                .fetchImageData(
                        mSimpleFactoryKeyHandle,
                        config,
                        params.url,
                        params.clientName,
                        params.getTrafficAnnotationHash(),
                        params.expirationIntervalMinutes,
                        params.isTrustedSource,
                        params.blockLocalRequests,
                        params.boundDownloadSize,
                        (ImageDataFetchResult dataFetchResult) -> {
                            callback.onResult(dataFetchResult);
                        });
    }

    /**
     * Fetch the image from native, then resize it to the given dimensions.
     *
     * @param config The configuration of the image fetcher.
     * @param params The parameters to specify image fetching details.
     * @param callback The callback to call when the image is ready. The callback will be invoked on
     *     the same thread that it was called on.
     */
    public void fetchImage(
            @ImageFetcherConfig int config,
            final ImageFetcher.Params params,
            Callback<@Nullable Bitmap> callback) {
        ImageFetcherBridgeJni.get()
                .fetchImage(
                        mSimpleFactoryKeyHandle,
                        config,
                        params.url,
                        params.clientName,
                        params.getTrafficAnnotationHash(),
                        params.width,
                        params.height,
                        params.expirationIntervalMinutes,
                        params.blockLocalRequests,
                        params.boundDownloadSize,
                        (ImageFetchResult bitmapFetchResult) -> {
                            if (params.shouldResize) {
                                callback.onResult(
                                        ImageFetcher.resizeImage(
                                                bitmapFetchResult.imageBitmap,
                                                params.width,
                                                params.height));
                            } else {
                                callback.onResult(bitmapFetchResult.imageBitmap);
                            }
                        });
    }

    /**
     * Fetch the image from native, then resize it to the given dimensions.
     *
     * @param config The configuration of the image fetcher.
     * @param params The parameters to specify image fetching details.
     * @param callback The callback to call when the image is ready. The callback will be invoked on
     *     the same thread that it was called on.
     */
    public void fetchImageWithRequestMetadata(
            @ImageFetcherConfig int config,
            final ImageFetcher.Params params,
            Callback<ImageFetchResult> callback) {
        ImageFetcherBridgeJni.get()
                .fetchImage(
                        mSimpleFactoryKeyHandle,
                        config,
                        params.url,
                        params.clientName,
                        params.getTrafficAnnotationHash(),
                        params.width,
                        params.height,
                        params.expirationIntervalMinutes,
                        params.blockLocalRequests,
                        params.boundDownloadSize,
                        (ImageFetchResult bitmapFetchResult) -> {
                            if (params.shouldResize) {
                                callback.onResult(
                                        new ImageFetchResult(
                                                ImageFetcher.resizeImage(
                                                        bitmapFetchResult.imageBitmap,
                                                        params.width,
                                                        params.height),
                                                bitmapFetchResult.requestMetadata));
                            } else {
                                callback.onResult(bitmapFetchResult);
                            }
                        });
    }

    /**
     * Report a metrics event.
     *
     * @param clientName The UMA client name to report the metrics to.
     * @param eventId The event to report.
     */
    public void reportEvent(String clientName, @ImageFetcherEvent int eventId) {
        ImageFetcherBridgeJni.get().reportEvent(clientName, eventId);
    }

    /**
     * Report a timing event for a cache hit.
     *
     * @param clientName The UMA client name to report the metrics to.
     * @param startTimeMillis The start time (in milliseconds) of the request, used to measure the
     *      total duration.
     */
    public void reportCacheHitTime(String clientName, long startTimeMillis) {
        ImageFetcherBridgeJni.get().reportCacheHitTime(clientName, startTimeMillis);
    }

    /**
     * Report a timing event for a call to native
     *
     * @param clientName The UMA client name to report the metrics to.
     * @param startTimeMillis The start time (in milliseconds) of the request, used to measure the
     *      total duration.
     */
    public void reportTotalFetchTimeFromNative(String clientName, long startTimeMillis) {
        ImageFetcherBridgeJni.get().reportTotalFetchTimeFromNative(clientName, startTimeMillis);
    }

    /**
     * Updates the last-used metadata timestamp for a disk-cached image hit served in Java. Must be
     * called on the UI thread.
     *
     * @param url The URL of the cached image.
     */
    public void updateImageMetadata(String url) {
        ThreadUtils.assertOnUiThread();
        ImageFetcherBridgeJni.get().updateImageMetadata(mSimpleFactoryKeyHandle, url);
    }

    @CalledByNative
    @VisibleForTesting
    static RequestMetadata createRequestMetadata(
            @JniType("std::string") String mimeType,
            int httpResponseCode,
            @NetError int netError,
            @JniType("std::string") String contentLocationHeader) {
        return new RequestMetadata(mimeType, httpResponseCode, netError, contentLocationHeader);
    }

    @CalledByNative
    private static ImageDataFetchResult createImageDataFetchResult(
            @JniType("base::span<const uint8_t>") byte[] imageData,
            RequestMetadata requestMetadata) {
        return new ImageDataFetchResult(imageData, requestMetadata);
    }

    @CalledByNative
    private static ImageFetchResult createImageFetchResult(
            @JniType("SkBitmap") @Nullable Bitmap bitmap, RequestMetadata requestMetadata) {
        return new ImageFetchResult(bitmap, requestMetadata);
    }

    @NativeMethods
    interface Natives {
        // Native methods
        @JniType("std::optional<std::string>")
        @Nullable String getFilePath(
                SimpleFactoryKeyHandle simpleFactoryKeyHandle, @JniType("std::string") String url);

        void fetchImageData(
                SimpleFactoryKeyHandle simpleFactoryKeyHandle,
                @ImageFetcherConfig int config,
                @JniType("std::string") String url,
                @JniType("std::string") String clientName,
                int trafficAnnotationHash,
                int expirationIntervalMinutes,
                boolean isTrustedSource,
                boolean blockLocalRequests,
                boolean boundDownloadSize,
                Callback<ImageDataFetchResult> callback);

        void fetchImage(
                SimpleFactoryKeyHandle simpleFactoryKeyHandle,
                @ImageFetcherConfig int config,
                @JniType("std::string") String url,
                @JniType("std::string") String clientName,
                int trafficAnnotationHash,
                int frameWidth,
                int frameHeight,
                int expirationIntervalMinutes,
                boolean blockLocalRequests,
                boolean boundDownloadSize,
                Callback<ImageFetchResult> callback);

        void reportEvent(@JniType("std::string") String clientName, int eventId);

        void reportCacheHitTime(@JniType("std::string") String clientName, long startTimeMillis);

        void reportTotalFetchTimeFromNative(
                @JniType("std::string") String clientName, long startTimeMillis);

        void updateImageMetadata(SimpleFactoryKeyHandle simpleFactoryKeyHandle, String url);
    }
}
