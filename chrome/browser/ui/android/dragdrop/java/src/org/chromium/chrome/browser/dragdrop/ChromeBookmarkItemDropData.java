// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.dragdrop;

import android.content.ClipData;
import android.content.ClipDescription;
import android.content.Intent;
import android.net.Uri;

import androidx.annotation.VisibleForTesting;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.url.GURL;

/**
 * Payload for dragging a bookmark (non-folder).
 *
 * <p>{@link #toClipData()} produces, and {@link #fromClipData(ClipData)} expects:
 *
 * <ul>
 *   <li>{@link ClipDescription}: null label, the single MIME type {@link
 *       MimeTypeUtils#CHROME_MIMETYPE_BOOKMARK_ITEM}, and extras containing only the active drag
 *       token (see {@link ChromeActiveDragToken}).
 *   <li>{@link ClipData}: one item with null text and null {@link Uri}, and an {@link Intent} with
 *       no action, category, or data whose extras hold the bookmark ID, bookmark type, title, and
 *       URL.
 * </ul>
 */
@NullMarked
public final class ChromeBookmarkItemDropData extends ChromeDropDataHolder {
    private static final String EXTRA_BOOKMARK_ID = "org.chromium.chrome.bookmark.id";

    @VisibleForTesting
    static final String EXTRA_BOOKMARK_TYPE = "org.chromium.chrome.bookmark.type";

    private static final String EXTRA_TITLE = "org.chromium.chrome.bookmark.title";

    @VisibleForTesting static final String EXTRA_URL = "org.chromium.chrome.bookmark.url";

    private final BookmarkId mBookmarkId;
    private final GURL mUrl;
    private final String mTitle;

    public ChromeBookmarkItemDropData(BookmarkId bookmarkId, GURL url, String title) {
        mBookmarkId = bookmarkId;
        mUrl = url;
        mTitle = title;
    }

    /** Returns the dragged bookmark's ID. */
    public BookmarkId getBookmarkId() {
        return mBookmarkId;
    }

    /** Returns the dragged bookmark's URL. */
    public GURL getUrl() {
        return mUrl;
    }

    /** Returns the dragged bookmark's title. */
    public String getTitle() {
        return mTitle;
    }

    /**
     * Returns whether {@code desc} is for a bookmark drag started by Chrome that is still in
     * progress. Only reads the ClipDescription, so it doesn't require the ClipData.
     */
    public static boolean isType(@Nullable ClipDescription desc) {
        return MimeTypeUtils.clipDescriptionHasBookmarkItem(desc)
                && ChromeActiveDragToken.verify(desc);
    }

    /** Returns the bookmark in {@code clipData}, or null if it doesn't hold a trusted bookmark. */
    public static @Nullable ChromeBookmarkItemDropData fromClipData(@Nullable ClipData clipData) {
        Intent intent =
                ChromeDropDataHolder.getIntent(clipData, ChromeBookmarkItemDropData::isType);
        if (intent == null) return null;
        BookmarkId id =
                ChromeDropDataHolder.getBookmarkId(intent, EXTRA_BOOKMARK_ID, EXTRA_BOOKMARK_TYPE);
        String title = intent.getStringExtra(EXTRA_TITLE);
        String spec = intent.getStringExtra(EXTRA_URL);
        if (id == null || title == null || spec == null) return null;
        GURL url = new GURL(spec);
        if (!url.isValid()) return null;
        return new ChromeBookmarkItemDropData(id, url, title);
    }

    @Override
    public ClipData toClipData() {
        ClipDescription desc =
                ChromeDropDataHolder.createDescription(MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_ITEM);

        Intent intent = new Intent();
        intent.putExtra(EXTRA_BOOKMARK_ID, mBookmarkId.getId());
        intent.putExtra(EXTRA_BOOKMARK_TYPE, mBookmarkId.getType());
        intent.putExtra(EXTRA_TITLE, mTitle);
        intent.putExtra(EXTRA_URL, mUrl.getSpec());
        // Only bookmark surfaces handle bookmark drags for now, so like bookmark folders this
        // exports no text or link data for other drop targets.
        return new ClipData(desc, new ClipData.Item(/* text= */ null, intent, /* uri= */ null));
    }
}
