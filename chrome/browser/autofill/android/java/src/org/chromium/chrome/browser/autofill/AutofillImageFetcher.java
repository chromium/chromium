// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.os.Handler;

import androidx.annotation.VisibleForTesting;
import androidx.appcompat.content.res.AppCompatResources;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.ObserverList;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.autofill.AutofillUiUtils.IconSpecs;
import org.chromium.components.autofill.ImageSize;
import org.chromium.components.autofill.ImageType;
import org.chromium.components.embedder_support.simple_factory_key.SimpleFactoryKeyHandle;
import org.chromium.components.image_fetcher.ImageFetchResult;
import org.chromium.components.image_fetcher.ImageFetcher;
import org.chromium.components.image_fetcher.ImageFetcherConfig;
import org.chromium.components.image_fetcher.ImageFetcherFactory;
import org.chromium.net.NetworkTrafficAnnotationTag;
import org.chromium.url.GURL;

import java.util.HashMap;
import java.util.Map;
import java.util.function.Function;

/** Fetches, and caches credit card art images. */
@NullMarked
public class AutofillImageFetcher {
    private static final NetworkTrafficAnnotationTag TRAFFIC_ANNOTATION =
            NetworkTrafficAnnotationTag.createComplete(
                    "autofill_android_images",
                    """
                    semantics {
                        sender: "Autofill images"
                        description:
                            "Downloads artwork for stored payment methods and loyalty cards "
                            "on Android. The images are hosted on Google static-content servers."
                        trigger:
                            "Autofill data is loaded or refreshed and artwork is missing; a "
                            "failed download may be retried."
                        data:
                            "The artwork URL from Autofill data, including image sizing "
                            "parameters. No payment credentials are sent."
                        destination: GOOGLE_OWNED_SERVICE
                        static_content: true
                        user_data { type: NONE }
                        internal { contacts { owners: "chrome/browser/autofill/OWNERS" } }
                        last_reviewed: "2026-11-17"
                    }
                    policy {
                        cookies_allowed: NO
                        setting:
                            "Users manage their payment methods, loyalty cards and "
                            "synchronization in Chrome settings. Artwork for stored data can "
                            "be fetched when that data is refreshed."
                        chrome_policy {
                            AutofillCreditCardEnabled {
                                policy_options { mode: MANDATORY }
                                AutofillCreditCardEnabled: false
                            }
                        }
                        deprecated_policies: "AutofillCreditCardEnabled"
                    }
                    """);

    /** Observer interface for image fetching events. */
    public interface Observer {
        /**
         * Called when an image has been successfully fetched and added to the in-memory cache.
         *
         * @param url The original URL of the image.
         */
        void onImageFetched(GURL url);
    }

    private static final long REFETCH_DELAY_MS = 120000; // 2 mins.
    private static final int MAX_FETCH_ATTEMPTS = 2;
    // Valuable images should be cached in small and large size on Android.
    public static final int[] VALUABLE_IMAGE_SIZES = new int[] {ImageSize.SMALL, ImageSize.LARGE};

    private final Map<String, Integer> mFetchAttemptCounter = new HashMap<>();
    private final Map<String, Bitmap> mImagesCache = new HashMap<>();
    private final ImageFetcher mImageFetcher;
    private final ObserverList<Observer> mObservers = new ObserverList<>();

    @CalledByNative
    private static AutofillImageFetcher create(SimpleFactoryKeyHandle key) {
        return new AutofillImageFetcher(
                ImageFetcherFactory.createImageFetcher(ImageFetcherConfig.DISK_CACHE_ONLY, key));
    }

    AutofillImageFetcher(ImageFetcher imageFetcher) {
        mImageFetcher = imageFetcher;
    }

    /**
     * Adds an observer to be notified of image fetching events.
     *
     * @param observer The observer to add.
     */
    public void addObserver(Observer observer) {
        mObservers.addObserver(observer);
    }

    /**
     * Removes an observer.
     *
     * @param observer The observer to remove.
     */
    public void removeObserver(Observer observer) {
        mObservers.removeObserver(observer);
    }

    /**
     * Fetches images for the passed in URLs and stores them in cache.
     *
     * @param urls The URLs to fetch the images.
     * @param imageSizes The list of image sizes that should be fetched for each of the above URLs.
     */
    @CalledByNative
    @VisibleForTesting
    void prefetchCardArtImages(
            @JniType("base::span<const GURL>") GURL[] urls, @ImageSize int[] imageSizes) {
        Context context = ContextUtils.getApplicationContext();

        for (GURL url : urls) {
            // Capital One card art image is stored in Chrome binary.
            if (url == null
                    || !url.isValid()
                    || url.getSpec().equals(AutofillUiUtils.CAPITAL_ONE_ICON_URL)) {
                continue;
            }

            for (@ImageSize int size : imageSizes) {
                IconSpecs iconSpecs =
                        IconSpecs.create(context, ImageType.CREDIT_CARD_ART_IMAGE, size);
                String resolvedUrl = iconSpecs.getResolvedIconUrl(url).getSpec();
                Function<Bitmap, Bitmap> treatImageFunction =
                        bitmap ->
                                AutofillUiUtils.resizeAndAddRoundedCornersAndGreyBorder(
                                        bitmap, iconSpecs, true);
                Callback<ImageFetchResult> onImageFetched =
                        bitmapFetchResult ->
                                treatAndCacheImage(
                                        bitmapFetchResult.imageBitmap,
                                        url,
                                        resolvedUrl,
                                        treatImageFunction,
                                        /* imageTypeString= */ "CreditCardArt");
                fetchImage(resolvedUrl, onImageFetched);
            }
        }
    }

    /**
     * Fetches images for the passed in Pix account image URLs, treats and stores them in cache.
     *
     * @param urls The URLs to fetch the images.
     */
    @CalledByNative
    @VisibleForTesting
    void prefetchPixAccountImages(@JniType("base::span<const GURL>") GURL[] urls) {
        for (GURL url : urls) {
            if (url == null || !url.isValid()) {
                continue;
            }

            String resolvedUrl =
                    AutofillImageFetcherUtils.getPixAccountImageUrlWithParams(url).getSpec();
            Function<Bitmap, Bitmap> treatImageFunction =
                    bitmap -> AutofillImageFetcherUtils.treatPixAccountImage(bitmap);
            Callback<ImageFetchResult> onImageFetched =
                    bitmapFetchResult ->
                            treatAndCacheImage(
                                    bitmapFetchResult.imageBitmap,
                                    url,
                                    resolvedUrl,
                                    treatImageFunction,
                                    /* imageTypeString= */ "PixAccountImage");
            fetchImage(resolvedUrl, onImageFetched);
        }
    }

    /**
     * Fetches images for the passed in valuable image URLs, treats and stores them in cache.
     *
     * @param urls The URLs to fetch the images.
     */
    @CalledByNative
    void prefetchValuableImages(@JniType("base::span<const GURL>") GURL[] urls) {
        Context context = ContextUtils.getApplicationContext();

        for (@ImageSize int size : VALUABLE_IMAGE_SIZES) {
            IconSpecs iconSpecs = IconSpecs.create(context, ImageType.VALUABLE_IMAGE, size);
            for (GURL url : urls) {
                if (url == null || !url.isValid()) {
                    continue;
                }
                String resolvedUrl = iconSpecs.getResolvedIconUrl(url).getSpec();
                Callback<ImageFetchResult> onImageFetched =
                        bitmapFetchResult ->
                                treatAndCacheImage(
                                        bitmapFetchResult.imageBitmap,
                                        url,
                                        resolvedUrl,
                                        imageBitmap -> imageBitmap,
                                        /* imageTypeString= */ "ValuableImage");
                fetchImage(resolvedUrl, onImageFetched);
            }
        }
    }

    /**
     * Returns the Pix bank account icon. Prefers Pix account specific image if it exists in cache,
     * else a generic bank icon is returned.
     *
     * @param context {@link Context} to get the resources.
     * @param url The URL for the image.
     * @return {@link Drawable} to be displayed for the Pix account.
     */
    public Drawable getPixAccountIcon(Context context, @Nullable GURL url) {
        GURL resolvedUrl = new GURL("");
        if (url != null && url.isValid()) {
            resolvedUrl = AutofillImageFetcherUtils.getPixAccountImageUrlWithParams(url);
        }

        return getIcon(context, resolvedUrl, R.drawable.ic_account_balance);
    }

    /**
     * Returns the required image if it exists in the image cache, empty object otherwise.
     *
     * @param url The URL of the image.
     * @param iconSpecs The sizing specifications for the image.
     * @return Bitmap image for the passed in URL if it exists in cache, null otherwise.
     */
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public @Nullable Bitmap getImageIfAvailable(GURL url, IconSpecs iconSpecs) {
        GURL resolvedUrl = iconSpecs.getResolvedIconUrl(url);
        // If the card art image exists in the cache, return it.
        return mImagesCache.get(resolvedUrl.getSpec());
    }

    /**
     * Fetches image for the given URL and passes it to the callback.
     *
     * @param resolvedUrl The final URL including any params to fetch the image.
     * @param onImageFetched The callback to be called with the fetched image.
     */
    private void fetchImage(String resolvedUrl, Callback<ImageFetchResult> onImageFetched) {
        if (mImagesCache.containsKey(resolvedUrl)) {
            return;
        }

        // Update the attempt count for fetching the image.
        int fetchAttemptCount = mFetchAttemptCounter.getOrDefault(resolvedUrl, 0);
        mFetchAttemptCounter.put(resolvedUrl, fetchAttemptCount + 1);

        ImageFetcher.Params params =
                ImageFetcher.Params.create(
                        resolvedUrl,
                        ImageFetcher.AUTOFILL_IMAGE_FETCHER_UMA_CLIENT_NAME,
                        TRAFFIC_ANNOTATION);
        mImageFetcher.fetchImageWithRequestMetadata(params, onImageFetched);
    }

    /**
     * Adds enhancements to {@code bitmap} by applying {@code treatImageFunction}, and caches it. If
     * image fetching fails, retries fetching {@code MAX_FETCH_ATTEMPTS - 1} times with a delay of
     * {@code REFETCH_DELAY_MS} between each attempt.
     *
     * @param bitmap The Bitmap fetched from server.
     * @param originalUrl The original URL of the image.
     * @param resolvedUrl The key against which the treated Bitmap is cached.
     * @param treatImageFunction Imagetreatment function.
     * @param imageTypeString String representing the type of image, used for logging histograms. It
     *     corresponds to the "AutofillImage" variant in the histograms.xml file.
     */
    private void treatAndCacheImage(
            @Nullable Bitmap bitmap,
            GURL originalUrl,
            String resolvedUrl,
            Function<Bitmap, Bitmap> treatImageFunction,
            String imageTypeString) {
        String histogramPrefix = "Autofill.ImageFetcher." + imageTypeString;
        String overallSuccessHistogram = histogramPrefix + ".OverallResultOnBrowserStart";

        RecordHistogram.recordBooleanHistogram(histogramPrefix + ".Result", bitmap != null);

        if (bitmap != null) {
            RecordHistogram.recordBooleanHistogram(overallSuccessHistogram, /* sample= */ true);

            mImagesCache.put(resolvedUrl, treatImageFunction.apply(bitmap));
            for (Observer observer : mObservers) {
                observer.onImageFetched(originalUrl);
            }
            return;
        }

        // Image fetching failed, and max retry attempts reached.
        if (mFetchAttemptCounter.getOrDefault(resolvedUrl, 0) >= MAX_FETCH_ATTEMPTS) {
            RecordHistogram.recordBooleanHistogram(overallSuccessHistogram, /* sample= */ false);
            return;
        }

        // Image fetching failed, and max retry attempts not reached -> retry fetch after a delay.
        Callback<ImageFetchResult> onImageFetched =
                bitmapFetchResult ->
                        treatAndCacheImage(
                                bitmapFetchResult.imageBitmap,
                                originalUrl,
                                resolvedUrl,
                                treatImageFunction,
                                imageTypeString);
        Handler handler = new Handler();
        handler.postDelayed(() -> fetchImage(resolvedUrl, onImageFetched), REFETCH_DELAY_MS);
    }

    /**
     * Returns a custom image cached with `cachedUrl` as key if it exists. Else returns resource
     * corresponding to `defaultIconId`.
     *
     * @param context {@link Context} to get the resources.
     * @param resolvedUrl The key for the cached custom image.
     * @param defaultIconId Resource id of the default fallback icon.
     * @return {@link Drawable} which is either the custom icon corresponding to `cachedUrl` from
     *     cache or the fallback icon corresponding to `defaultIconId` from resources. Prefers
     *     former over latter.
     */
    private Drawable getIcon(Context context, GURL resolvedUrl, int defaultIconId) {
        if (resolvedUrl.isValid() && mImagesCache.containsKey(resolvedUrl.getSpec())) {
            return new BitmapDrawable(
                    context.getResources(), mImagesCache.get(resolvedUrl.getSpec()));
        }

        return AppCompatResources.getDrawable(context, defaultIconId);
    }

    /**
     * Add an image to the in-memory cache of images.
     *
     * @param url The URL that should be used as the key for the cache.
     * @param bitmap The image to be cached.
     */
    public void addImageToCacheForTesting(GURL url, Bitmap bitmap) {
        mImagesCache.put(url.getSpec(), bitmap);
    }

    Map<String, Bitmap> getCachedImagesForTesting() {
        return mImagesCache;
    }

    /** Clears the in-memory cache of images. */
    public void clearCachedImagesForTesting() {
        mImagesCache.clear();
    }
}
