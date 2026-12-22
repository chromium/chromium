// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.dragdrop;

import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/**
 * Immutable allowlist of typed drop handlers registered by a destination view. The handlers set on
 * the {@link Builder} indicate which drag types the destination accepts; leave a handler unset to
 * reject that type.
 */
@NullMarked
public final class ChromeDropHandlers {
    /** Handles a bookmark folder dropped at (xPx, yPx) in the destination view's coordinates. */
    @FunctionalInterface
    public interface BookmarkFolderHandler {
        boolean onBookmarkFolderDropped(ChromeBookmarkFolderDropData data, float xPx, float yPx);
    }

    /** Handles a bookmark dropped at (xPx, yPx) in the destination view's coordinates. */
    @FunctionalInterface
    public interface BookmarkItemHandler {
        boolean onBookmarkItemDropped(ChromeBookmarkItemDropData data, float xPx, float yPx);
    }

    private final @Nullable BookmarkFolderHandler mBookmarkFolderHandler;
    private final @Nullable BookmarkItemHandler mBookmarkItemHandler;

    private ChromeDropHandlers(Builder builder) {
        mBookmarkFolderHandler = builder.mBookmarkFolderHandler;
        mBookmarkItemHandler = builder.mBookmarkItemHandler;
    }

    @Nullable BookmarkFolderHandler getBookmarkFolderHandler() {
        return mBookmarkFolderHandler;
    }

    @Nullable BookmarkItemHandler getBookmarkItemHandler() {
        return mBookmarkItemHandler;
    }

    /** Builder for {@link ChromeDropHandlers}. */
    public static final class Builder {
        private @MonotonicNonNull BookmarkFolderHandler mBookmarkFolderHandler;
        private @MonotonicNonNull BookmarkItemHandler mBookmarkItemHandler;

        public Builder setBookmarkFolderHandler(BookmarkFolderHandler handler) {
            mBookmarkFolderHandler = handler;
            return this;
        }

        public Builder setBookmarkItemHandler(BookmarkItemHandler handler) {
            mBookmarkItemHandler = handler;
            return this;
        }

        public ChromeDropHandlers build() {
            return new ChromeDropHandlers(this);
        }
    }
}
