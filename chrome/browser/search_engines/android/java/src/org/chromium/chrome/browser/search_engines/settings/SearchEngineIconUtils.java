// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.search_engines.settings;

import android.content.Context;
import android.graphics.Bitmap;

import androidx.annotation.Px;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.search_engines.R;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.components.favicon.LargeIconBridge;
import org.chromium.components.favicon.LargeIconBridge.GoogleFaviconServerCallback;
import org.chromium.components.favicon.LargeIconBridge.LargeIconCallback;
import org.chromium.components.search_engines.SearchEngineAssets.FaviconFetcher;
import org.chromium.net.NetworkTrafficAnnotationTag;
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

    // TODO(crbug.com/483929347): Replace this logic with the implementation from
    // SearchEngineService.java and have SearchEngineService call this class to prevent inconsistent
    // icons.
    /**
     * Delivers the cached bitmap synchronously if present in {@code iconCache}; otherwise fetches
     * the favicon for {@code pageUrl} from the Google Favicon Server and invokes {@code callback}
     * if a bitmap is retrieved. Does nothing if {@code pageUrl} is empty or invalid.
     */
    public static void fetchIconFromGoogleServer(
            Context context,
            GURL pageUrl,
            LargeIconBridge largeIconBridge,
            @Nullable Map<GURL, Bitmap> iconCache,
            Callback<Bitmap> callback) {
        if (GURL.isEmptyOrInvalid(pageUrl)) return;
        if (iconCache != null) {
            Bitmap cachedBitmap = iconCache.get(pageUrl);
            if (cachedBitmap != null) {
                callback.onResult(cachedBitmap);
                return;
            }
        }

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
