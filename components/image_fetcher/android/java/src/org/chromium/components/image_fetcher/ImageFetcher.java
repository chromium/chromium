// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.image_fetcher;

import android.graphics.Bitmap;
import android.graphics.ImageDecoder;
import android.graphics.Rect;
import android.media.ThumbnailUtils;
import android.util.Size;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.net.NetworkTrafficAnnotationTag;
import org.chromium.url.GURL;

/**
 * Blueprint and some implementation for image fetching. Use ImageFetcherFactory for any
 * ImageFetcher instantiation.
 */
@NullMarked
public abstract class ImageFetcher {
    // All UMA client names collected here to prevent duplicates. While adding a new client, please
    // update the histogram suffix ImageFetcherClients in histograms.xml as well.
    public static final String ASSISTANT_DETAILS_UMA_CLIENT_NAME = "AssistantDetails";
    public static final String ASSISTANT_INFO_BOX_UMA_CLIENT_NAME = "AssistantInfoBox";
    public static final String AUTOFILL_IMAGE_FETCHER_UMA_CLIENT_NAME = "AutofillImageFetcher";
    public static final String CRYPTIDS_UMA_CLIENT_NAME = "Cryptids";
    public static final String DATA_SHARING_UMA_CLIENT_NAME = "DataSharing";
    public static final String OMNIBOX_UMA_CLIENT_NAME = "Omnibox";
    public static final String FEED_UMA_CLIENT_NAME = "Feed";
    public static final String NTP_ANIMATED_LOGO_UMA_CLIENT_NAME = "NewTabPageAnimatedLogo";
    public static final String PASSWORD_BOTTOM_SHEET_CLIENT_NAME = "PasswordBottomSheet";
    public static final String PRICE_DROP_NOTIFICATION = "PriceDropNotification";
    public static final String POWER_BOOKMARKS_CLIENT_NAME = "PowerBookmarks";
    public static final String QUERY_TILE_UMA_CLIENT_NAME = "QueryTiles";
    public static final String WEB_ID_ACCOUNT_SELECTION_UMA_CLIENT_NAME = "WebIDAccountSelection";
    public static final String WEB_NOTES_UMA_CLIENT_NAME = "WebNotes";
    public static final String PRICE_CHANGE_MODULE_NAME = "PriceChangeModule";
    public static final String TAB_RESUMPTION_MODULE_NAME = "TabResumptionModule";
    public static final String NTP_CUSTOMIZATION_THEME_COLLECTION_NAME =
            "NtpCustomizationThemeCollection";

    /**
     * Encapsulates image fetching customization options. Supports a subset of the native
     * ImageFetcherParams. The image resizing is done in Java.
     */
    public static class Params {
        static final int INVALID_EXPIRATION_INTERVAL = 0;

        /**
         * Creates image fetcher parameters. The image will not be resized.
         *
         * @see {@link #Params(String, String, NetworkTrafficAnnotationTag, int, int, boolean, int,
         *     boolean, boolean, boolean)}.
         */
        public static Params create(
                final GURL url, String clientName, NetworkTrafficAnnotationTag trafficAnnotation) {
            return create(url.getSpec(), clientName, trafficAnnotation);
        }

        /**
         * Creates image fetcher parameters. The image will not be resized.
         *
         * @see {@link #Params(String, String, NetworkTrafficAnnotationTag, int, int, boolean, int,
         *     boolean, boolean, boolean)}.
         */
        @Deprecated
        public static Params create(
                final String url,
                String clientName,
                NetworkTrafficAnnotationTag trafficAnnotation) {
            return new Params(
                    url,
                    clientName,
                    trafficAnnotation,
                    /* width= */ 0,
                    /* height= */ 0,
                    /* shouldResize= */ false,
                    INVALID_EXPIRATION_INTERVAL,
                    /* isTrustedSource= */ false,
                    /* blockLocalRequests= */ false,
                    /* boundDownloadSize= */ false);
        }

        /**
         * Creates image fetcher parameters for an image loaded from a trusted source. The image
         * will not be resized.
         *
         * @see {@link #Params(String, String, NetworkTrafficAnnotationTag, int, int, boolean, int,
         *     boolean, boolean, boolean)}.
         */
        public static Params createFromTrustedSource(
                final GURL url, String clientName, NetworkTrafficAnnotationTag trafficAnnotation) {
            return createFromTrustedSource(url.getSpec(), clientName, trafficAnnotation);
        }

        /**
         * Creates image fetcher parameters for an image loaded from a trusted source. The image
         * will not be resized.
         *
         * @see {@link #Params(String, String, NetworkTrafficAnnotationTag, int, int, boolean, int,
         *     boolean, boolean, boolean)}.
         */
        @Deprecated
        public static Params createFromTrustedSource(
                final String url,
                String clientName,
                NetworkTrafficAnnotationTag trafficAnnotation) {
            return new Params(
                    url,
                    clientName,
                    trafficAnnotation,
                    /* width= */ 0,
                    /* height= */ 0,
                    /* shouldResize= */ false,
                    INVALID_EXPIRATION_INTERVAL,
                    /* isTrustedSource= */ true,
                    /* blockLocalRequests= */ false,
                    /* boundDownloadSize= */ false);
        }

        /**
         * Creates image fetcher parameters with image size specified.
         *
         * @see {@link #Params(String, String, NetworkTrafficAnnotationTag, int, int, boolean, int,
         *     boolean, boolean, boolean)}.
         */
        public static Params create(
                final GURL url,
                String clientName,
                NetworkTrafficAnnotationTag trafficAnnotation,
                int width,
                int height) {
            return create(url.getSpec(), clientName, trafficAnnotation, width, height);
        }

        /**
         * Creates parameters using the legacy native traffic annotation.
         *
         * @deprecated Pass a traffic annotation describing the caller's request instead.
         */
        // Retained for the downstream data-sharing caller until it passes an annotation.
        @Deprecated
        public static Params create(final String url, String clientName, int width, int height) {
            return new Params(
                    url,
                    clientName,
                    /* trafficAnnotation= */ null,
                    width,
                    height,
                    /* shouldResize= */ width > 0 && height > 0,
                    INVALID_EXPIRATION_INTERVAL,
                    /* isTrustedSource= */ false,
                    /* blockLocalRequests= */ false,
                    /* boundDownloadSize= */ false);
        }

        /**
         * Creates image fetcher parameters with image size specified.
         *
         * @see {@link #Params(String, String, NetworkTrafficAnnotationTag, int, int, boolean, int,
         *     boolean, boolean, boolean)}.
         */
        @Deprecated
        public static Params create(
                final String url,
                String clientName,
                NetworkTrafficAnnotationTag trafficAnnotation,
                int width,
                int height) {
            boolean shouldResize = (width > 0 && height > 0);
            return new Params(
                    url,
                    clientName,
                    trafficAnnotation,
                    width,
                    height,
                    shouldResize,
                    INVALID_EXPIRATION_INTERVAL,
                    /* isTrustedSource= */ false,
                    /* blockLocalRequests= */ false,
                    /* boundDownloadSize= */ false);
        }

        /**
         * Creates image fetcher parameters with image size specified.
         *
         * @see {@link #Params(String, String, NetworkTrafficAnnotationTag, int, int, boolean, int,
         *     boolean, boolean, boolean)}.
         */
        public static Params createNoResizing(
                final GURL url,
                String clientName,
                NetworkTrafficAnnotationTag trafficAnnotation,
                int width,
                int height) {
            return new Params(
                    url.getSpec(),
                    clientName,
                    trafficAnnotation,
                    width,
                    height,
                    /* shouldResize= */ false,
                    INVALID_EXPIRATION_INTERVAL,
                    /* isTrustedSource= */ false,
                    /* blockLocalRequests= */ false,
                    /* boundDownloadSize= */ false);
        }

        /**
         * Only used in rare cases. Creates image fetcher parameters that keeps the cache file for a
         * certain period of time.
         *
         * @see {@link #Params(String, String, NetworkTrafficAnnotationTag, int, int, boolean, int,
         *     boolean, boolean, boolean)}.
         */
        public static Params createWithExpirationInterval(
                final GURL url,
                String clientName,
                NetworkTrafficAnnotationTag trafficAnnotation,
                int width,
                int height,
                int expirationIntervalMinutes) {
            assert expirationIntervalMinutes > INVALID_EXPIRATION_INTERVAL
                    : "Must specify a positive expiration interval, or use other constructors.";
            boolean shouldResize = (width > 0 && height > 0);
            return new Params(
                    url.getSpec(),
                    clientName,
                    trafficAnnotation,
                    width,
                    height,
                    shouldResize,
                    expirationIntervalMinutes,
                    /* isTrustedSource= */ false,
                    /* blockLocalRequests= */ false,
                    /* boundDownloadSize= */ false);
        }

        /**
         * Returns a copy of these parameters that refuses private network and loopback addresses.
         */
        public Params withLocalRequestsBlocked() {
            return new Params(
                    url,
                    clientName,
                    trafficAnnotation,
                    width,
                    height,
                    shouldResize,
                    expirationIntervalMinutes,
                    isTrustedSource,
                    /* blockLocalRequests= */ true,
                    boundDownloadSize);
        }

        /**
         * Returns a copy of these parameters that bounds the download size to the native bounded
         * download limit.
         */
        public Params withBoundedDownloadSize() {
            return new Params(
                    url,
                    clientName,
                    trafficAnnotation,
                    width,
                    height,
                    shouldResize,
                    expirationIntervalMinutes,
                    isTrustedSource,
                    blockLocalRequests,
                    /* boundDownloadSize= */ true);
        }

        /**
         * Creates a new Params.
         *
         * @param url URL to fetch the image from.
         * @param clientName Name of the cached image fetcher client to report UMA metrics for.
         * @param trafficAnnotation Describes the request, or null to use the legacy native
         *     annotation.
         * @param width The bitmap's desired width (in pixels). For a multi-resolution image such as
         *     an .ico, the desired width affects which .ico frame is selected.
         * @param height The bitmap's desired height (in pixels). For a multi-resolution image such
         *     as an .ico, the desired height affects which .ico frame is selected.
         * @param shouldResize Whether the downloaded bitmaps should be resized to `width` and
         *     `height`.
         * @param expirationIntervalMinutes Specified in rare cases. The length of time in minutes
         *     to keep the cache file on disk. Any value <= 0 will be ignored.
         * @param isTrustedSource Whether the image is being loaded from a trusted source.
         * @param blockLocalRequests Whether the network fetch refuses private and loopback IPs.
         * @param boundDownloadSize Whether the download is capped to the native bounded size limit.
         */
        private Params(
                String url,
                String clientName,
                @Nullable NetworkTrafficAnnotationTag trafficAnnotation,
                int width,
                int height,
                boolean shouldResize,
                int expirationIntervalMinutes,
                boolean isTrustedSource,
                boolean blockLocalRequests,
                boolean boundDownloadSize) {
            assert expirationIntervalMinutes >= INVALID_EXPIRATION_INTERVAL
                    : "Expiration interval should be non negative.";

            this.url = url;
            this.clientName = clientName;
            this.trafficAnnotation = trafficAnnotation;
            this.width = width;
            this.height = height;
            this.shouldResize = shouldResize;
            this.expirationIntervalMinutes = expirationIntervalMinutes;
            this.isTrustedSource = isTrustedSource;
            this.blockLocalRequests = blockLocalRequests;
            this.boundDownloadSize = boundDownloadSize;
        }

        /** Returns -1 for the legacy native annotation; annotation hashes are nonnegative. */
        int getTrafficAnnotationHash() {
            return trafficAnnotation == null ? -1 : trafficAnnotation.getHashCode();
        }

        @Override
        public boolean equals(Object other) {
            if (other == this) return true;
            if (!(other instanceof ImageFetcher.Params)) return false;

            ImageFetcher.Params otherParams = (ImageFetcher.Params) other;
            return url.equals(otherParams.url)
                    && clientName.equals(otherParams.clientName)
                    && getTrafficAnnotationHash() == otherParams.getTrafficAnnotationHash()
                    && width == otherParams.width
                    && height == otherParams.height
                    && shouldResize == otherParams.shouldResize
                    && expirationIntervalMinutes == otherParams.expirationIntervalMinutes
                    && isTrustedSource == otherParams.isTrustedSource
                    && blockLocalRequests == otherParams.blockLocalRequests
                    && boundDownloadSize == otherParams.boundDownloadSize;
        }

        @Override
        public int hashCode() {
            int result = (url != null) ? url.hashCode() : 0;
            result = 31 * result + ((clientName != null) ? clientName.hashCode() : 0);
            result = 31 * result + getTrafficAnnotationHash();
            result = 31 * result + width;
            result = 31 * result + height;
            result = 2 * result + (shouldResize ? 1 : 0);
            result = 31 * result + expirationIntervalMinutes;
            result = 2 * result + (isTrustedSource ? 1 : 0);
            result = 2 * result + (blockLocalRequests ? 1 : 0);
            result = 2 * result + (boundDownloadSize ? 1 : 0);
            return result;
        }

        /** The url to fetch the image from. */
        public final String url;

        /** Name of the cached image fetcher client to report UMA metrics for. */
        public final String clientName;

        /**
         * Describes the feature that requested the image; null for legacy callers. Not used for
         * cache identity.
         */
        public final @Nullable NetworkTrafficAnnotationTag trafficAnnotation;

        /**
         * Has an effect if either: - `url` refers to a multi-resolution image such as .ico. OR -
         * `shouldResize` == true.
         *
         * <p>If `url` refers to a multi-resolution image, `width` and `height` affect which frame
         * of the multi-resolution image is returned in callback. Example: `url`: image.ico
         * (contains 16x16 and 32x32 frames) `width`: 31 `height`: 31 `shouldResize`: false 32x32
         * frame from image.ico will be returned.
         *
         * <p>If `shouldResize` == true, the selected frame of the downloaded bitmap will be resized
         * to `width` and `height`.
         */
        public final int width;

        public final int height;

        /** Whether the downloaded bitmaps should be resized to `width` and `height`. */
        public final boolean shouldResize;

        /**
         * Only specifies in rare cases to keep the cache file on disk for certain period of time.
         * Measured in minutes. Any value <= 0 will be ignored.
         */
        public final int expirationIntervalMinutes;

        /** Whether the image is being loaded from a trusted source. */
        public final boolean isTrustedSource;

        /** Whether the network fetch refuses private network and loopback addresses. */
        public final boolean blockLocalRequests;

        /** Whether the download is capped to the native bounded size limit. */
        public final boolean boundDownloadSize;
    }

    /** Base class that can be used for testing. */
    public abstract static class ImageFetcherForTesting extends ImageFetcher {
        public ImageFetcherForTesting() {}
    }

    // Singleton ImageFetcherBridge.
    @SuppressWarnings("NullAway.Init")
    private ImageFetcherBridge mImageFetcherBridge;

    /** Copy-constructor to support composite instances of ImageFetcher. */
    public ImageFetcher(ImageFetcher imageFetcher) {
        mImageFetcherBridge = imageFetcher.getImageFetcherBridge();
    }

    /** Base constructor that takes an ImageFetcherBridge. */
    public ImageFetcher(ImageFetcherBridge imageFetcherBridge) {
        mImageFetcherBridge = imageFetcherBridge;
    }

    /** Test constructor */
    private ImageFetcher() {}

    protected ImageFetcherBridge getImageFetcherBridge() {
        return mImageFetcherBridge;
    }

    /**
     * Try to resize the given image if the conditions are met.
     *
     * @param bitmap The input bitmap, will be recycled if scaled.
     * @param width The desired width of the output.
     * @param height The desired height of the output.
     * @return The resized image, or the original image if the conditions aren't met.
     */
    @VisibleForTesting
    public static @Nullable Bitmap resizeImage(@Nullable Bitmap bitmap, int width, int height) {
        if (bitmap != null
                && width > 0
                && height > 0
                && bitmap.getWidth() != width
                && bitmap.getHeight() != height) {
            /* The resizing rules are the as follows:
            (1) The image will be scaled up (if smaller) in a way that maximizes the area of the
            source bitmap that's in the destination bitmap.
            (2) A crop is made in the middle of the bitmap for the given size (width, height).
            The x/y are placed appropriately (conceptually just think of it as a properly sized
            chunk taken from the middle). */
            return ThumbnailUtils.extractThumbnail(
                    bitmap, width, height, ThumbnailUtils.OPTIONS_RECYCLE_INPUT);
        } else {
            return bitmap;
        }
    }

    /**
     * Configures {@code decoder} to decode as a software bitmap and, when valid target dimensions
     * are provided and both source dimensions differ from the target, scale and center-crop to
     * {@code targetWidth} x {@code targetHeight}.
     *
     * @param decoder The {@link ImageDecoder} to configure.
     * @param info Metadata about the encoded image being decoded.
     * @param targetWidth The desired width in pixels, or {@code <= 0} to skip resizing.
     * @param targetHeight The desired height in pixels, or {@code <= 0} to skip resizing.
     */
    static void configureDecoderForResize(
            ImageDecoder decoder, ImageDecoder.ImageInfo info, int targetWidth, int targetHeight) {
        // Force software-backed bitmaps; hardware bitmaps fail on software Canvas draws and pixel
        // reads.
        decoder.setAllocator(ImageDecoder.ALLOCATOR_SOFTWARE);
        // Skip resizing if either target dimension is non-positive, for parity with resizeImage.
        if (targetWidth <= 0 || targetHeight <= 0) return;
        Size size = info.getSize();
        int width = size.getWidth();
        int height = size.getHeight();
        if (width <= 0 || height <= 0) return;
        // Skip scaling and cropping when either source dimension already matches, for parity with
        // resizeImage.
        if (width == targetWidth || height == targetHeight) return;
        double scale = Math.max((double) targetWidth / width, (double) targetHeight / height);
        long scaledWidth = Math.max((long) targetWidth, Math.round(scale * width));
        long scaledHeight = Math.max((long) targetHeight, Math.round(scale * height));
        // Skip scaling if the uncropped target would overflow int or exceed Android's 2 GiB
        // allocation cap (8 bytes/pixel conservatively covers ARGB_8888 and RGBA_F16).
        if (scaledWidth > Integer.MAX_VALUE
                || scaledHeight > Integer.MAX_VALUE
                || scaledWidth > Integer.MAX_VALUE / 8L / scaledHeight) {
            return;
        }
        int targetScaledWidth = (int) scaledWidth;
        int targetScaledHeight = (int) scaledHeight;
        decoder.setTargetSize(targetScaledWidth, targetScaledHeight);
        if (targetScaledWidth != targetWidth || targetScaledHeight != targetHeight) {
            int left = (targetScaledWidth - targetWidth) / 2;
            int top = (targetScaledHeight - targetHeight) / 2;
            decoder.setCrop(new Rect(left, top, left + targetWidth, top + targetHeight));
        }
    }

    /**
     * Report an event metric.
     *
     * @param clientName Name of the cached image fetcher client to report UMA metrics for.
     * @param eventId The event to be reported
     */
    public void reportEvent(String clientName, @ImageFetcherEvent int eventId) {
        mImageFetcherBridge.reportEvent(clientName, eventId);
    }

    /**
     * Fetch the gif for the given url.
     *
     * @param params The parameters to specify image fetching details. If using CachedImageFetcher
     *     to fetch images and gifs, use separate {@link Params#clientName} for them.
     * @param callback The function which will be called when the image is ready; will be called
     *     with null result if fetching fails.
     */
    public abstract void fetchGif(
            ImageFetcher.Params params, Callback<ImageDataFetchResult> callback);

    /**
     * Fetches the image based on customized parameters specified.
     *
     * @param params The parameters to specify image fetching details.
     * @param callback The function which will be called when the image is ready; will be called
     *     with null result if fetching fails;
     */
    public abstract void fetchImage(Params params, Callback<@Nullable Bitmap> callback);

    /**
     * Fetches the image based on customized parameters specified. This has the same functionality
     * as fetchImage but returns an ImageFetchResult that contains both Bitmap and RequestMetadata.
     *
     * @param params The parameters to specify image fetching details.
     * @param callback The function which will be called when the image is ready; will be called
     *     with null imageBitmap field in the ImageFetchResult if fetching fails;
     */
    public abstract void fetchImageWithRequestMetadata(
            Params params, Callback<ImageFetchResult> callback);

    /** Clear the cache of any bitmaps that may be in-memory. */
    public abstract void clear();

    /**
     * Returns the type of Image Fetcher this is based on class arrangements. See
     * image_fetcher_service.h for a detailed description of the available configurations.
     *
     * @return the type of the image fetcher this class maps to in native.
     */
    public abstract @ImageFetcherConfig int getConfig();

    /** Destroy method, called to clear resources to prevent leakage. */
    public abstract void destroy();
}
