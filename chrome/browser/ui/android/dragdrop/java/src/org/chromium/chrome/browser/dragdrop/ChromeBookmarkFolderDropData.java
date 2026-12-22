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

/**
 * Payload for dragging a bookmark folder.
 *
 * <p>{@link #toClipData()} produces, and {@link #fromClipData(ClipData)} expects:
 *
 * <ul>
 *   <li>{@link ClipDescription}: null label, the single MIME type {@link
 *       MimeTypeUtils#CHROME_MIMETYPE_BOOKMARK_FOLDER}, and extras containing only the active drag
 *       token (see {@link ChromeActiveDragToken}).
 *   <li>{@link ClipData}: one item with null text and null {@link Uri}, and an {@link Intent} with
 *       no action, category, or data whose extras hold the folder ID, folder type, and title.
 * </ul>
 */
@NullMarked
public final class ChromeBookmarkFolderDropData extends ChromeDropDataHolder {
    private static final String EXTRA_FOLDER_ID = "org.chromium.chrome.bookmark.folder_id";

    @VisibleForTesting
    static final String EXTRA_FOLDER_TYPE = "org.chromium.chrome.bookmark.folder_type";

    private static final String EXTRA_FOLDER_TITLE = "org.chromium.chrome.bookmark.folder_title";

    private final BookmarkId mFolderId;
    private final String mTitle;

    public ChromeBookmarkFolderDropData(BookmarkId folderId, String title) {
        mFolderId = folderId;
        mTitle = title;
    }

    /** Returns the dragged folder's ID. */
    public BookmarkId getFolderId() {
        return mFolderId;
    }

    /** Returns the dragged folder's title. */
    public String getTitle() {
        return mTitle;
    }

    /**
     * Returns whether {@code desc} is for a bookmark folder drag started by Chrome that is still in
     * progress. Only reads the ClipDescription, so it doesn't require the ClipData.
     */
    public static boolean isType(@Nullable ClipDescription desc) {
        return MimeTypeUtils.clipDescriptionHasBookmarkFolder(desc)
                && ChromeActiveDragToken.verify(desc);
    }

    /** Returns the folder in {@code clipData}, or null if it doesn't hold a trusted folder. */
    public static @Nullable ChromeBookmarkFolderDropData fromClipData(@Nullable ClipData clipData) {
        Intent intent =
                ChromeDropDataHolder.getIntent(clipData, ChromeBookmarkFolderDropData::isType);
        if (intent == null) return null;
        BookmarkId id =
                ChromeDropDataHolder.getBookmarkId(intent, EXTRA_FOLDER_ID, EXTRA_FOLDER_TYPE);
        String title = intent.getStringExtra(EXTRA_FOLDER_TITLE);
        if (id == null || title == null) return null;
        return new ChromeBookmarkFolderDropData(id, title);
    }

    @Override
    public ClipData toClipData() {
        ClipDescription desc =
                ChromeDropDataHolder.createDescription(
                        MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_FOLDER);

        Intent intent = new Intent();
        intent.putExtra(EXTRA_FOLDER_ID, mFolderId.getId());
        intent.putExtra(EXTRA_FOLDER_TYPE, mFolderId.getType());
        intent.putExtra(EXTRA_FOLDER_TITLE, mTitle);
        // Only bookmark surfaces handle bookmark drags for now, so this exports no text or link
        // data for other drop targets.
        return new ClipData(desc, new ClipData.Item(/* text= */ null, intent, /* uri= */ null));
    }
}
