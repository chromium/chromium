// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import android.content.Context;

import org.chromium.base.lifetime.DestroyChecker;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.bookmarks.BookmarkModel.BookmarkDeleteObserver;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;

import java.util.Locale;

/** Shows an undo bar when the user modifies bookmarks, allowing them to undo their changes. */
@NullMarked
public class BookmarkUndoController
        implements SnackbarManager.SnackbarController, BookmarkDeleteObserver {
    private static final int SNACKBAR_DURATION_MS = 3000;

    private final BookmarkModel mBookmarkModel;
    private final SnackbarManager mSnackbarManager;
    private final Context mContext;
    private final DestroyChecker mDestroyChecker;

    /**
     * Creates an instance of {@link BookmarkUndoController}.
     *
     * @param context The {@link Context} in which snackbar is shown.
     * @param model The bookmark model.
     * @param snackbarManager SnackManager passed from activity.
     */
    public BookmarkUndoController(
            Context context, BookmarkModel model, SnackbarManager snackbarManager) {
        mBookmarkModel = model;
        mBookmarkModel.addDeleteObserver(this);
        mSnackbarManager = snackbarManager;
        mContext = context;
        mDestroyChecker = new DestroyChecker();
    }

    /** Cleans up this class, unregistering for application notifications from bookmark model. */
    public void destroy() {
        mBookmarkModel.removeDeleteObserver(this);
        mSnackbarManager.dismissSnackbars(this);

        mDestroyChecker.destroy();
    }

    public void setEnabled(boolean enabled) {
        if (enabled) {
            mBookmarkModel.addDeleteObserver(this);
        } else {
            mSnackbarManager.dismissSnackbars(this);
            mBookmarkModel.removeDeleteObserver(this);
        }
    }

    @Override
    public void onAction(@Nullable Object actionData) {
        mDestroyChecker.checkNotDestroyed();

        mBookmarkModel.undo();
        mSnackbarManager.dismissSnackbars(this);
    }

    @Override
    public void onDismissNoAction(@Nullable Object actionData) {
        mDestroyChecker.checkNotDestroyed();
    }

    // BookmarkDeleteObserver implementation.

    /**
     * Called when bookmarks are deleted. Dismisses any active snackbar for this controller before
     * showing the new undo snackbar.
     */
    @Override
    public void onDeleteBookmarks(String[] titles, boolean isUndoable) {
        assert titles != null && titles.length >= 1;
        mSnackbarManager.dismissSnackbars(this);

        Snackbar snackbar;
        if (titles.length == 1) {
            snackbar =
                    Snackbar.make(
                                    titles[0],
                                    this,
                                    Snackbar.TYPE_ACTION,
                                    Snackbar.UMA_BOOKMARK_DELETE_UNDO)
                            .setTemplateText(mContext.getString(R.string.delete_message));
        } else {
            snackbar =
                    Snackbar.make(
                                    String.format(Locale.getDefault(), "%d", titles.length),
                                    this,
                                    Snackbar.TYPE_ACTION,
                                    Snackbar.UMA_BOOKMARK_DELETE_UNDO)
                            .setTemplateText(
                                    mContext.getString(R.string.undo_bar_multiple_delete_message));
        }

        if (isUndoable) {
            snackbar.setAction(mContext.getString(R.string.undo), null);
        }

        mSnackbarManager.showSnackbar(snackbar.setDuration(SNACKBAR_DURATION_MS));
    }
}
