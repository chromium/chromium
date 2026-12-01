// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.search_engines.settings;

import android.content.Context;
import android.graphics.Bitmap;
import android.widget.ImageView;

import androidx.annotation.Px;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.search_engines.R;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconUtils;
import org.chromium.components.favicon.LargeIconBridge;
import org.chromium.components.favicon.LargeIconBridge.GoogleFaviconServerCallback;
import org.chromium.components.favicon.LargeIconBridge.LargeIconCallback;
import org.chromium.components.search_engines.SearchEngineAssets.FaviconFetcher;
import org.chromium.net.NetworkTrafficAnnotationTag;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModel.WritableObjectPropertyKey;
import org.chromium.url.GURL;

import java.util.Map;

/** Utilities for fetching search engine icons. */
@NullMarked
public class SearchEngineIconUtils {
    private static final NetworkTrafficAnnotationTag TRAFFIC_ANNOTATION =
            NetworkTrafficAnnotationTag.createComplete(
                    "search_engine_adapter",
                    """
                    semantics {
                        sender: 'SearchEngineAdapter'
                        description: 'Sends a request to a Google server to retrieve the favicon bitmap.'
                        trigger:
                            'A request is sent when the user opens search engine settings and Chrome does '
                            'not have a favicon.'
                        data: 'Search engine URL and desired icon size.'
                        destination: GOOGLE_OWNED_SERVICE
                        static_content: true
                        internal {
                            contacts {
                                email: 'chrome-signin-team@google.com'
                            }
                            contacts {
                                email: 'triploblastic@google.com'
                            }
                        }
                        user_data {
                            type: NONE
                        }
                        last_reviewed: '2023-12-04'
                    }
                    policy {
                        cookies_allowed: NO
                        policy_exception_justification: 'Not implemented.'
                        setting: 'This feature cannot be disabled by settings.'
                    }\
                    """);

    /**
     * Creates a {@link FaviconFetcher} backed by {@link FaviconHelper} with host-level fallback for
     * local favicon lookups.
     */
    public static FaviconFetcher createFaviconFetcher(Profile profile) {
        return createFaviconFetcher(profile, new FaviconHelper());
    }

    /**
     * Creates a {@link FaviconFetcher} backed by the supplied {@link FaviconHelper} with host-level
     * fallback for local favicon lookups.
     */
    @VisibleForTesting
    public static FaviconFetcher createFaviconFetcher(
            Profile profile, FaviconHelper faviconHelper) {
        return new FaviconFetcher() {
            @Override
            public boolean fetch(
                    GURL originUrl, @Px int desiredSizePx, Callback<@Nullable Bitmap> callback) {
                return faviconHelper.getLocalFaviconImageForURL(
                        profile,
                        originUrl,
                        desiredSizePx,
                        /* fallbackToHost= */ true,
                        (image, iconUrl) -> callback.onResult(image));
            }

            @Override
            public void destroy() {
                faviconHelper.destroy();
            }
        };
    }

    /**
     * Updates the provided ImageView with the Search Engine icon. It checks the cache (if exists),
     * built-in resources, and falls back to fetching from the Google Server.
     *
     * @param context Context for resources.
     * @param logoView The ImageView to update.
     * @param builtInIcon The built-in icon for the search engine, if available.
     * @param pageUrl The web page URL associated with the search engine. This is used to query the
     *     local database or Google Favicon Server for the site's icon.
     * @param largeIconBridge The bridge to fetch icons.
     * @param iconCache Optional: A map to store/retrieve fetched bitmaps.
     */
    public static void updateIcon(
            Context context,
            ImageView logoView,
            @Nullable Bitmap builtInIcon,
            GURL pageUrl,
            LargeIconBridge largeIconBridge,
            @Nullable Map<GURL, Bitmap> iconCache) {
        if (getIconFromCacheOrBuiltIn(builtInIcon, pageUrl, iconCache, logoView::setImageBitmap)) {
            return;
        }

        // Use a placeholder image while trying to fetch the logo.
        int uiElementSizeInPx =
                context.getResources().getDimensionPixelSize(R.dimen.search_engine_favicon_size);
        logoView.setImageBitmap(
                FaviconUtils.createGenericFaviconBitmap(context, uiElementSizeInPx, null));

        fetchIconFromGoogleServer(
                context, pageUrl, largeIconBridge, iconCache, logoView::setImageBitmap);
    }

    /**
     * Updates the provided PropertyModel with the Search Engine icon. It checks the cache (if
     * exists), built-in resources, and falls back to fetching from the Google Server.
     *
     * @param context Context for resources.
     * @param model The PropertyModel to update.
     * @param propertyKey The key for the icon property in the model.
     * @param builtInIcon The built-in icon for the search engine, if available.
     * @param pageUrl The web page URL associated with the search engine. This is used to query the
     *     local database or Google Favicon Server for the site's icon.
     * @param largeIconBridge The bridge to fetch icons.
     * @param iconCache Optional: A map to store/retrieve fetched bitmaps.
     */
    public static void updateIcon(
            Context context,
            PropertyModel model,
            WritableObjectPropertyKey<Bitmap> propertyKey,
            @Nullable Bitmap builtInIcon,
            GURL pageUrl,
            LargeIconBridge largeIconBridge,
            @Nullable Map<GURL, Bitmap> iconCache) {
        if (getIconFromCacheOrBuiltIn(
                builtInIcon, pageUrl, iconCache, (bitmap) -> model.set(propertyKey, bitmap))) {
            return;
        }

        // Use a placeholder image while trying to fetch the logo.
        int uiElementSizeInPx =
                context.getResources().getDimensionPixelSize(R.dimen.search_engine_favicon_size);
        model.set(
                propertyKey,
                FaviconUtils.createGenericFaviconBitmap(context, uiElementSizeInPx, null));

        fetchIconFromGoogleServer(
                context,
                pageUrl,
                largeIconBridge,
                iconCache,
                (bitmap) -> model.set(propertyKey, bitmap));
    }

    private static boolean getIconFromCacheOrBuiltIn(
            @Nullable Bitmap builtInIcon,
            GURL pageUrl,
            @Nullable Map<GURL, Bitmap> iconCache,
            Callback<Bitmap> callback) {
        if (iconCache != null && iconCache.containsKey(pageUrl)) {
            callback.onResult(iconCache.get(pageUrl));
            return true;
        }

        if (builtInIcon != null) {
            if (iconCache != null) {
                iconCache.put(pageUrl, builtInIcon);
            }
            callback.onResult(builtInIcon);
            return true;
        }
        return false;
    }

    // TODO(crbug.com/483929347): Replace this logic with the implementation from
    // SearchEngineService.java and have SearchEngineService call this class to prevent inconsistent
    // icons.
    private static void fetchIconFromGoogleServer(
            Context context,
            GURL pageUrl,
            LargeIconBridge largeIconBridge,
            @Nullable Map<GURL, Bitmap> iconCache,
            Callback<Bitmap> callback) {
        int uiElementSizeInPx =
                context.getResources().getDimensionPixelSize(R.dimen.search_engine_favicon_size);

        LargeIconCallback onFaviconAvailable =
                (icon, fallbackColor, isFallbackColorDefault, iconType) -> {
                    if (icon != null) {
                        callback.onResult(icon);
                        if (iconCache != null) {
                            iconCache.put(pageUrl, icon);
                        }
                    }
                };

        GoogleFaviconServerCallback googleServerCallback =
                (status) -> {
                    // Update the time the icon was last requested to avoid automatic eviction
                    // from cache.
                    largeIconBridge.touchIconFromGoogleServer(pageUrl);
                    // The search engine logo will be fetched from google servers, so the actual
                    // size of the image is controlled by LargeIconService configuration.
                    // minSizePx=1 is used to accept logo of any size.
                    largeIconBridge.getLargeIconForUrl(
                            pageUrl,
                            /* minSizePx= */ 1,
                            /* desiredSizePx= */ uiElementSizeInPx,
                            onFaviconAvailable);
                };
        // If the icon already exists in the cache no network request will be made, but the
        // callback will be triggered nonetheless.
        largeIconBridge.getLargeIconOrFallbackStyleFromGoogleServerSkippingLocalCache(
                pageUrl,
                /* shouldTrimPageUrlPath= */ true,
                TRAFFIC_ANNOTATION,
                googleServerCallback);
    }
}
