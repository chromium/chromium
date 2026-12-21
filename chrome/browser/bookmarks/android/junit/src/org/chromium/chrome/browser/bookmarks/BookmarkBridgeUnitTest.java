// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.nullable;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.partnerbookmarks.PartnerBookmark;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkType;

/** Unit tests for {@link BookmarkBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BookmarkBridgeUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private BookmarkBridge.Natives mBookmarkBridgeNatives;
    @Mock private Profile mProfile;
    @Mock private BookmarkModel.PartnerBookmarkIteratorProvider mIteratorProvider;
    @Mock private PartnerBookmark.BookmarkIterator mIterator;
    @Captor private ArgumentCaptor<Callback<PartnerBookmark.BookmarkIterator>> mCallbackCaptor;

    private BookmarkBridge mBookmarkBridge;

    @Before
    public void setUp() {
        BookmarkBridgeJni.setInstanceForTesting(mBookmarkBridgeNatives);
        mBookmarkBridge = new BookmarkBridge(/* nativeBookmarkBridge= */ 1L, mProfile);
    }

    @Test
    public void testAreAccountBookmarkFoldersActiveAfterDestroy() {
        mBookmarkBridge.destroy();

        assertFalse(mBookmarkBridge.areAccountBookmarkFoldersActive());
        verify(mBookmarkBridgeNatives, never()).areAccountBookmarkFoldersActive(anyLong());
    }

    @Test
    public void testPartnerIteratorCallbackAfterDestroyClosesIterator() {
        BookmarkBridge.setPartnerBookmarkIteratorProviderForTesting(mIteratorProvider);
        mBookmarkBridge.finishLoadingBookmarkModel(() -> {});
        verify(mIteratorProvider).getIterator(mCallbackCaptor.capture());

        mBookmarkBridge.destroy();
        mCallbackCaptor.getValue().onResult(mIterator);

        verify(mIterator).close();
    }

    @Test
    public void testAddFolderGuardsAndDelegation() {
        BookmarkId normalParent = new BookmarkId(/* id= */ 10L, BookmarkType.NORMAL);
        BookmarkId readingListParent = new BookmarkId(/* id= */ 11L, BookmarkType.READING_LIST);
        BookmarkId partnerParent = new BookmarkId(/* id= */ 12L, BookmarkType.PARTNER);
        BookmarkId createdFolder = new BookmarkId(/* id= */ 20L, BookmarkType.NORMAL);

        // Unloaded model returns null without invoking native.
        assertNull(mBookmarkBridge.addFolder(normalParent, /* index= */ 0, "Folder"));

        // Loaded model rejects null parent, non-NORMAL parents, and negative indices.
        mBookmarkBridge.bookmarkModelLoaded();
        assertNull(mBookmarkBridge.addFolder(/* parent= */ null, /* index= */ 0, "Folder"));
        assertNull(mBookmarkBridge.addFolder(readingListParent, /* index= */ 0, "Folder"));
        assertNull(mBookmarkBridge.addFolder(partnerParent, /* index= */ 0, "Folder"));
        assertNull(mBookmarkBridge.addFolder(normalParent, /* index= */ -1, "Folder"));
        verify(mBookmarkBridgeNatives, never())
                .addFolder(anyLong(), nullable(BookmarkId.class), anyInt(), anyString());

        // Valid loaded call delegates to native.
        when(mBookmarkBridgeNatives.addFolder(
                        /* nativeBookmarkBridge= */ 1L, normalParent, /* index= */ 0, "Folder"))
                .thenReturn(createdFolder);
        assertEquals(
                createdFolder, mBookmarkBridge.addFolder(normalParent, /* index= */ 0, "Folder"));

        // Destroyed bridge returns null without invoking native again.
        mBookmarkBridge.destroy();
        assertNull(mBookmarkBridge.addFolder(normalParent, /* index= */ 0, "Folder"));
        verify(mBookmarkBridgeNatives, times(1))
                .addFolder(anyLong(), nullable(BookmarkId.class), anyInt(), anyString());
    }
}
