// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.read_later;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;

import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.NullableObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneShotCallback;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.ActivityTabProvider.ActivityTabTabObserver;
import org.chromium.chrome.browser.bookmarks.BookmarkManagerOpener;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.BookmarkUiState;
import org.chromium.chrome.browser.bookmarks.BookmarkUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.content_public.browser.WebContents;

/**
 * A {@link BackPressHandler} intercepting back press when the current selected tab is launched from
 * reading list.
 */
@NullMarked
public class ReadingListBackPressHandler implements BackPressHandler, Destroyable {
    private final SettableNonNullObservableSupplier<Boolean> mBackPressChangedSupplier =
            ObservableSuppliers.createNonNull(false);

    private final Activity mActivity;
    private final ActivityTabProvider mActivityTabProvider;
    private final ActivityTabTabObserver mActivityTabTabObserver;
    private final NullableObservableSupplier<BookmarkModel> mBookmarkModelSupplier;
    private final MonotonicObservableSupplier<BookmarkManagerOpener> mBookmarkManagerOpenerSupplier;

    private @Nullable BookmarkId mLastUsedParent;

    /**
     * @param activity The android activity.
     * @param activityTabProvider Provides the current activity tab.
     * @param bookmarkModelSupplier Supplier the BookmarkModel, used to get the last used url of the
     *     bookmarks manager.
     * @param bookmarkManagerOpenerSupplier Supplies the BookmarkManagerOpenerSupplier, used to open
     *     the bookmarks manager.
     */
    public ReadingListBackPressHandler(
            Activity activity,
            ActivityTabProvider activityTabProvider,
            NullableObservableSupplier<BookmarkModel> bookmarkModelSupplier,
            MonotonicObservableSupplier<BookmarkManagerOpener> bookmarkManagerOpenerSupplier) {
        mActivity = activity;
        mActivityTabProvider = activityTabProvider;
        mBookmarkModelSupplier = bookmarkModelSupplier;
        mActivityTabTabObserver =
                new ActivityTabTabObserver(mActivityTabProvider, true) {
                    @Override
                    protected void onObservingDifferentTab(@Nullable Tab tab) {
                        onBackPressStateChanged();

                        // If this tab should intercept back press, start the process of tracking
                        // the last url so that it can be reopened.
                        if (shouldInterceptBackPress()) {
                            new OneShotCallback<>(
                                    bookmarkModelSupplier,
                                    ReadingListBackPressHandler.this::setupLastUsedState);
                        }
                    }
                };
        mBookmarkManagerOpenerSupplier = bookmarkManagerOpenerSupplier;
    }

    // After {@link BookmarkModel} is available, load it then query the last used URL and store it
    // in a {@link BookmarkId} which will be used to handle the back press.
    private void setupLastUsedState(BookmarkModel bookmarkModel) {
        bookmarkModel.finishLoadingBookmarkModel(
                () -> {
                    Profile profile = assumeNonNull(mActivityTabProvider.get()).getProfile();
                    // Note: there's a slight (but unlikely) chance the the user changed the last
                    // used url prior
                    // to tracking it here.
                    BookmarkUiState lastUsedState =
                            BookmarkUiState.createStateFromUrl(
                                    assumeNonNull(mBookmarkManagerOpenerSupplier.get())
                                            .getLastUsedUrl(profile),
                                    bookmarkModel);
                    mLastUsedParent = lastUsedState.getFolder();
                });
    }

    @Override
    public @BackPressResult int handleBackPress() {
        Tab tab = mActivityTabProvider.get();
        if (tab == null) {
            return BackPressResult.FAILURE;
        }
        int result = shouldInterceptBackPress() ? BackPressResult.SUCCESS : BackPressResult.FAILURE;
        // If the last used parent failed to load somehow, fall back to the default Reading List
        // folder (or the local Reading List folder ID if the model is unavailable).
        if (mLastUsedParent == null) {
            mLastUsedParent =
                    BookmarkUtils.getDefaultReadingListFolder(mBookmarkModelSupplier.get());
        }
        assumeNonNull(mBookmarkManagerOpenerSupplier.get())
                .showBookmarkManager(mActivity, tab, tab.getProfile(), mLastUsedParent);

        WebContents webContents = tab.getWebContents();
        if (webContents != null) webContents.dispatchBeforeUnload(false);
        return result;
    }

    @Override
    public boolean invokeBackActionOnEscape() {
        // Escape key presses should not close the tab even if it was opened from the reading list.
        // We do not also implement a custom {@link BackPressHandler#handleEscPress()} since we
        // don't want anything to happen and for the manager to move to the next priority handler.
        return false;
    }

    @Override
    public NonNullObservableSupplier<Boolean> getHandleBackPressChangedSupplier() {
        return mBackPressChangedSupplier;
    }

    @Override
    public void destroy() {
        mActivityTabTabObserver.destroy();
    }

    private void onBackPressStateChanged() {
        mBackPressChangedSupplier.set(shouldInterceptBackPress());
    }

    private boolean shouldInterceptBackPress() {
        Tab tab = mActivityTabProvider.get();
        return tab != null && tab.getLaunchType() == TabLaunchType.FROM_READING_LIST;
    }
}
