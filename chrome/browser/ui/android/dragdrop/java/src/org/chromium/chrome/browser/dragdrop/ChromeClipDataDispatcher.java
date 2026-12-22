// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.dragdrop;

import android.content.ClipData;
import android.content.ClipDescription;
import android.view.DragEvent;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/**
 * Stateless dispatcher mapping a ClipDescription / DragEvent to a destination's {@link
 * ChromeDropHandlers}. Types are checked most-specific first.
 */
@NullMarked
public final class ChromeClipDataDispatcher {
    private ChromeClipDataDispatcher() {}

    /** Call on ACTION_DRAG_STARTED. Returns whether a registered handler may accept the drag. */
    public static boolean canHandle(@Nullable ClipDescription desc, ChromeDropHandlers handlers) {
        if (desc == null) return false;
        if (handlers.getBookmarkFolderHandler() != null
                && ChromeBookmarkFolderDropData.isType(desc)) {
            return true;
        }
        return handlers.getBookmarkItemHandler() != null && ChromeBookmarkItemDropData.isType(desc);
    }

    /**
     * Call on ACTION_DROP. Converts the ClipData to the matching data class and calls the
     * registered handler. Returns whether the drop was handled.
     */
    public static boolean onDrop(DragEvent event, ChromeDropHandlers handlers) {
        assert event.getAction() == DragEvent.ACTION_DROP;
        ClipData clipData = event.getClipData();
        if (clipData == null) return false;
        ClipDescription desc = clipData.getDescription();
        if (desc == null) return false;
        float x = event.getX();
        float y = event.getY();

        ChromeDropHandlers.BookmarkFolderHandler folderHandler =
                handlers.getBookmarkFolderHandler();
        if (folderHandler != null && ChromeBookmarkFolderDropData.isType(desc)) {
            ChromeBookmarkFolderDropData data = ChromeBookmarkFolderDropData.fromClipData(clipData);
            return data != null && folderHandler.onBookmarkFolderDropped(data, x, y);
        }

        ChromeDropHandlers.BookmarkItemHandler itemHandler = handlers.getBookmarkItemHandler();
        if (itemHandler != null && ChromeBookmarkItemDropData.isType(desc)) {
            ChromeBookmarkItemDropData data = ChromeBookmarkItemDropData.fromClipData(clipData);
            return data != null && itemHandler.onBookmarkItemDropped(data, x, y);
        }

        return false;
    }
}
