// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.util.Pair;

import org.jni_zero.JniType;

import org.chromium.base.Callback;
import org.chromium.base.CallbackController;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.page_image_service.ImageServiceBridge;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper.DefaultFaviconHelper;
import org.chromium.chrome.browser.ui.favicon.FaviconUtils;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkItem;
import org.chromium.components.browser_ui.widget.RoundedIconGenerator;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.image_fetcher.ImageFetcher;
import org.chromium.components.power_bookmarks.PowerBookmarkMeta;
import org.chromium.net.NetworkTrafficAnnotationTag;
import org.chromium.page_image_service.mojom.ClientId;
import org.chromium.url.GURL;

import java.util.Iterator;

/** Class which encapsulates fetching images for bookmarks. */
@NullMarked
public class BookmarkImageFetcher {
    private static final NetworkTrafficAnnotationTag TRAFFIC_ANNOTATION =
            NetworkTrafficAnnotationTag.createComplete(
                    "bookmark_android_images",
                    """
                    semantics {
                        sender: "Bookmark images"
                        description:
                            "Downloads representative images to illustrate bookmarks and "
                            "bookmark folders."
                        trigger:
                            "The bookmarks interface requests a preview that is not cached. "
                            "The URL comes from shopping bookmark metadata or Page Image "
                            "Service."
                        data:
                            "The image URL associated with a bookmarked page, including any "
                            "path and query parameters."
                        destination: OTHER
                        destination_other:
                            "The image server named by bookmark metadata or Page Image "
                            "Service."
                        user_data { type: SENSITIVE_URL }
                        internal { contacts { owners: "chrome/browser/bookmarks/OWNERS" } }
                        last_reviewed: "2026-11-17"
                    }
                    policy {
                        cookies_allowed: NO
                        setting:
                            "Users can turn off bookmark synchronization in Chrome settings. "
                            "Page Image Service checks bookmark Sync consent before looking up "
                            "new image URLs. Images from existing bookmark metadata or cached "
                            "URLs may still be downloaded when displaying bookmarks."
                        chrome_policy { SyncDisabled { SyncDisabled: true } }
                        chrome_policy {
                            SyncTypesListDisabled {
                                SyncTypesListDisabled: { entries: "bookmarks" }
                            }
                        }
                    }
                    """);

    private final Profile mProfile;
    private final Context mContext;
    private final BookmarkModel mBookmarkModel;
    private final CallbackController mCallbackController = new CallbackController();
    private final ImageFetcher mImageFetcher;
    private final RoundedIconGenerator mRoundedIconGenerator;
    private final ImageServiceBridge mImageServiceBridge;
    private final FaviconHelper mFaviconHelper;
    private final DefaultFaviconHelper mDefaultFaviconHelper;

    /**
     * @param profile The current profile to use.
     * @param context The context used to create drawables.
     * @param bookmarkModel The bookmark model used to query information on bookmarks.
     * @param imageFetcher The image fetcher used to fetch images.
     * @param roundedIconGenerator The rounded icon generator.
     */
    public BookmarkImageFetcher(
            Profile profile,
            Context context,
            BookmarkModel bookmarkModel,
            ImageFetcher imageFetcher,
            RoundedIconGenerator roundedIconGenerator) {
        this(
                profile,
                context,
                bookmarkModel,
                imageFetcher,
                roundedIconGenerator,
                new ImageServiceBridge(
                        ClientId.BOOKMARKS,
                        ImageFetcher.POWER_BOOKMARKS_CLIENT_NAME,
                        TRAFFIC_ANNOTATION,
                        profile.getOriginalProfile(),
                        imageFetcher),
                new FaviconHelper(),
                new DefaultFaviconHelper());
    }

    BookmarkImageFetcher(
            Profile profile,
            Context context,
            BookmarkModel bookmarkModel,
            ImageFetcher imageFetcher,
            RoundedIconGenerator roundedIconGenerator,
            ImageServiceBridge imageServiceBridge,
            FaviconHelper faviconHelper,
            DefaultFaviconHelper defaultFaviconHelper) {
        mProfile = profile;
        mContext = context;
        mBookmarkModel = bookmarkModel;
        mImageFetcher = imageFetcher;
        mRoundedIconGenerator = roundedIconGenerator;
        mImageServiceBridge = imageServiceBridge;
        mFaviconHelper = faviconHelper;
        mDefaultFaviconHelper = defaultFaviconHelper;
    }

    /** Destroys this object. */
    public void destroy() {
        mCallbackController.destroy();
        mImageServiceBridge.destroy();
        mFaviconHelper.destroy();
    }

    /**
     * Returns the first two images for the given folder.
     *
     * @param folder The folder to fetch the images for.
     * @param imageSize The size of the image.
     * @param callback The callback to receive the images.
     */
    public void fetchFirstTwoImagesForFolder(
            BookmarkItem folder,
            int imageSize,
            Callback<Pair<@Nullable Drawable, @Nullable Drawable>> callback) {
        fetchFirstTwoImagesForFolderImpl(
                mBookmarkModel.getChildIds(folder.getId()).iterator(),
                /* firstDrawable= */ null,
                /* secondDrawable= */ null,
                imageSize,
                callback);
    }

    /**
     * Returns a drawable with the image for the given bookmark. If none is found, then it falls
     * back to the favicon
     *
     * @param item The bookmark to fetch the image for.
     * @param imageSize The size for the image.
     * @param callback The callback to receive the image.
     */
    public void fetchImageForBookmarkWithFaviconFallback(
            BookmarkItem item, int imageSize, Callback<Drawable> callback) {
        Callback<@Nullable Drawable> imageCallback =
                drawable -> {
                    if (drawable == null) {
                        fetchFaviconForBookmark(item, callback);
                    } else {
                        callback.onResult(drawable);
                    }
                };
        imageCallback = mCallbackController.makeCancelable(imageCallback);

        fetchImageForBookmark(item, imageSize, imageCallback);
    }

    /**
     * Fetches a favicon for the given bookmark.
     *
     * @param item The bookmark to fetch the image for.
     * @param callback The callback to receive the favicon.
     */
    public void fetchFaviconForBookmark(BookmarkItem item, Callback<Drawable> callback) {
        GURL faviconUrl = item.getUrl();
        int faviconDisplaySize = BookmarkViewUtils.getFaviconDisplaySize(mContext.getResources());
        FaviconHelper.FaviconImageCallback faviconCallback =
                (Bitmap image,
                        @JniType("GURL")
                        GURL _) ->
                        callback.onResult(
                                FaviconUtils.getIconDrawableWithFilter(
                                        image,
                                        faviconUrl,
                                        mRoundedIconGenerator,
                                        mDefaultFaviconHelper,
                                        mContext,
                                        faviconDisplaySize));

        if (item.isAccountBookmark()) {
            mFaviconHelper.getForeignFaviconImageForURL(
                    mProfile,
                    faviconUrl,
                    faviconDisplaySize,
                    /* fallbackToHost= */ true,
                    faviconCallback);
        } else {
            mFaviconHelper.getLocalFaviconImageForURL(
                    mProfile,
                    faviconUrl,
                    faviconDisplaySize,
                    /* fallbackToHost= */ true,
                    faviconCallback);
        }
    }

    private void fetchImageForBookmark(
            BookmarkItem item, int imageSize, Callback<@Nullable Drawable> callback) {
        Callback<@Nullable Bitmap> imageCallback =
                image -> {
                    if (image == null) {
                        callback.onResult(null);
                    } else {
                        callback.onResult(new BitmapDrawable(mContext.getResources(), image));
                    }
                };
        imageCallback = mCallbackController.makeCancelable(imageCallback);

        // Price-tracable bookmarks already have image URLs in their metadata. Prioritize that meta
        // when it's available because the coverage is much higher.
        PowerBookmarkMeta meta = mBookmarkModel.getPowerBookmarkMeta(item.getId());
        if (meta != null && meta.hasShoppingSpecifics() && meta.hasLeadImage()) {
            // The lead image url originates from sync data, which is not trustworthy. Restrict the
            // fetch to https urls so that a malicious peer can't make the browser process issue
            // requests to arbitrary endpoints (e.g. on the local network).
            GURL leadImageUrl = new GURL(meta.getLeadImage().getUrl());
            if (leadImageUrl.isValid()
                    && UrlConstants.HTTPS_SCHEME.equals(leadImageUrl.getScheme())) {
                mImageFetcher.fetchImage(
                        ImageFetcher.Params.create(
                                        leadImageUrl,
                                        ImageFetcher.POWER_BOOKMARKS_CLIENT_NAME,
                                        TRAFFIC_ANNOTATION,
                                        imageSize,
                                        imageSize)
                                .withLocalRequestsBlocked()
                                .withBoundedDownloadSize(),
                        imageCallback);
                return;
            }
        }

        // This call may invoke the callback immediately if the url is cached.
        mImageServiceBridge.fetchImageFor(
                item.isAccountBookmark(), item.getUrl(), imageSize, imageCallback);
    }

    private void fetchFirstTwoImagesForFolderImpl(
            Iterator<BookmarkId> childIdIterator,
            @Nullable Drawable firstDrawable,
            @Nullable Drawable secondDrawable,
            int imageSize,
            Callback<Pair<@Nullable Drawable, @Nullable Drawable>> callback) {
        if (!childIdIterator.hasNext() || (firstDrawable != null && secondDrawable != null)) {
            callback.onResult(new Pair<>(firstDrawable, secondDrawable));
            return;
        }

        BookmarkId id = childIdIterator.next();
        BookmarkItem item = mBookmarkModel.getBookmarkById(id);

        // It's possible that a child was removed during fetching. In that case, just continue on
        // to the next child.
        if (item == null) {
            fetchFirstTwoImagesForFolderImpl(
                    childIdIterator, firstDrawable, secondDrawable, imageSize, callback);
            return;
        }

        Callback<@Nullable Drawable> imageCallback =
                drawable -> {
                    Drawable newFirstDrawable = firstDrawable;
                    Drawable newSecondDrawable = secondDrawable;
                    if (newFirstDrawable == null) {
                        newFirstDrawable = drawable;
                    } else {
                        newSecondDrawable = drawable;
                    }
                    fetchFirstTwoImagesForFolderImpl(
                            childIdIterator,
                            newFirstDrawable,
                            newSecondDrawable,
                            imageSize,
                            callback);
                };
        imageCallback = mCallbackController.makeCancelable(imageCallback);

        fetchImageForBookmark(item, imageSize, imageCallback);
    }
}
