// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.junit.Assert.assertFalse;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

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

/** Unit tests for {@link BookmarkBridge} teardown guards. */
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
}
