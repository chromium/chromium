// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.dragdrop;

import android.content.ClipData;
import android.content.ClipDescription;
import android.content.Intent;
import android.os.PersistableBundle;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkType;

import java.util.function.Predicate;

/** Base class for ClipData-backed drag payloads. */
@NullMarked
public abstract class ChromeDropDataHolder {
    /** Serializes this payload into an Android ClipData for View#startDragAndDrop(). */
    public abstract ClipData toClipData();

    /**
     * Returns a {@link ClipDescription} with a null label, only {@code mimeType}, and extras
     * containing only the active drag token. The description is visible to every window on
     * ACTION_DRAG_STARTED, so it carries nothing user-identifying.
     */
    protected static ClipDescription createDescription(String mimeType) {
        ClipDescription desc = new ClipDescription(/* label= */ null, new String[] {mimeType});
        PersistableBundle extras = new PersistableBundle();
        ChromeActiveDragToken.attach(extras);
        desc.setExtras(extras);
        return desc;
    }

    /**
     * Returns the {@link Intent} of the first item in {@code clipData} if its description passes
     * {@code isType}, or null otherwise.
     */
    protected static @Nullable Intent getIntent(
            @Nullable ClipData clipData, Predicate<ClipDescription> isType) {
        if (clipData == null || clipData.getItemCount() == 0) return null;
        if (!isType.test(clipData.getDescription())) return null;
        return clipData.getItemAt(0).getIntent();
    }

    /**
     * Returns the {@link BookmarkId} stored in {@code intent}'s {@code idExtra} and {@code
     * typeExtra}, or null if either is missing or the type is out of range.
     */
    protected static @Nullable BookmarkId getBookmarkId(
            Intent intent, String idExtra, String typeExtra) {
        if (!intent.hasExtra(idExtra) || !intent.hasExtra(typeExtra)) return null;
        int type = intent.getIntExtra(typeExtra, -1);
        if (type < BookmarkType.NORMAL || type > BookmarkType.LAST) return null;
        return new BookmarkId(intent.getLongExtra(idExtra, 0), type);
    }
}
