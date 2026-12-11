// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.partnerbookmarks;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.shadows.ShadowContentResolver;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.partnerbookmarks.PartnerBookmark.BookmarkIterator;

import java.util.NoSuchElementException;
import java.util.concurrent.atomic.AtomicReference;

/** Unit tests for {@link PartnerBookmarksProviderIterator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class PartnerBookmarksProviderIteratorTest {
    private static final String PROVIDER_AUTHORITY = "com.android.partnerbookmarks";
    private static final String[] FULL_COLUMNS = {
        "_id", "url", "title", "type", "parent", "favicon", "touchicon"
    };
    private static final int BOOKMARK_TYPE_BOOKMARK = 1;
    private static final int BOOKMARK_TYPE_FOLDER = 2;

    @Test
    public void createIfAvailable_ValidCursor_ReturnsIteratorAndQueriesExpectedUri() {
        MatrixCursor cursor = new MatrixCursor(FULL_COLUMNS);
        cursor.addRow(
                new Object[] {
                    1L, "https://one.example", "One", BOOKMARK_TYPE_BOOKMARK, 0L, null, null
                });
        FakePartnerBookmarksProvider provider =
                new FakePartnerBookmarksProvider(cursor, /* exception= */ null);

        BookmarkIterator iterator = createIterator(provider);

        assertEquals(
                Uri.parse("content://com.android.partnerbookmarks/bookmarks"), provider.mLastUri);
        assertEquals("type DESC, _id ASC", provider.mLastSortOrder);
        assertTrue(iterator.hasNext());
        assertEquals(1L, iterator.next().mId);
        iterator.close();
    }

    @Test
    public void createIfAvailable_NullCursor_ReturnsEmptyFallbackIterator() {
        BookmarkIterator iterator = createIterator((Cursor) null);

        assertFalse(iterator.hasNext());
        assertThrows(NoSuchElementException.class, iterator::next);
        // close() should be a no-op on the fallback iterator.
        iterator.close();
    }

    @Test
    public void createIfAvailable_ThrowingProvider_ReturnsEmptyFallbackIterator() {
        FakePartnerBookmarksProvider provider =
                new FakePartnerBookmarksProvider(
                        /* cursor= */ null, new SecurityException("provider denied"));

        BookmarkIterator iterator = createIterator(provider);

        assertFalse(iterator.hasNext());
        assertThrows(NoSuchElementException.class, iterator::next);
        iterator.close();
    }

    @Test
    public void hasNextAndNext_EmptyCursor() {
        BookmarkIterator iterator = createIterator(new MatrixCursor(FULL_COLUMNS));

        assertFalse(iterator.hasNext());
        assertThrows(NoSuchElementException.class, iterator::next);
        iterator.close();
    }

    @Test
    public void hasNextAndNext_MultipleRows_IteratesAllThenThrowsPastEnd() {
        MatrixCursor cursor = new MatrixCursor(FULL_COLUMNS);
        cursor.addRow(new Object[] {1L, null, "Folder", BOOKMARK_TYPE_FOLDER, 0L, null, null});
        cursor.addRow(
                new Object[] {
                    2L, "https://two.example", "Two", BOOKMARK_TYPE_BOOKMARK, 1L, null, null
                });
        BookmarkIterator iterator = createIterator(cursor);

        assertTrue(iterator.hasNext());
        PartnerBookmark first = iterator.next();
        assertNotNull(first);
        assertEquals(1L, first.mId);

        assertTrue(iterator.hasNext());
        PartnerBookmark second = iterator.next();
        assertNotNull(second);
        assertEquals(2L, second.mId);

        assertFalse(iterator.hasNext());
        assertThrows(NoSuchElementException.class, iterator::next);
        iterator.close();
    }

    @Test
    public void next_ParsesFolderBookmarkParentIdsAndIconBlobs() {
        byte[] favicon = new byte[] {10, 20, 30};
        byte[] touchicon = new byte[] {40, 50, 60};
        MatrixCursor cursor = new MatrixCursor(FULL_COLUMNS);
        cursor.addRow(
                new Object[] {1L, null, "Partner Root", BOOKMARK_TYPE_FOLDER, 0L, null, null});
        cursor.addRow(
                new Object[] {
                    2L,
                    "https://example.com",
                    "Example",
                    BOOKMARK_TYPE_BOOKMARK,
                    1L,
                    favicon,
                    touchicon
                });
        BookmarkIterator iterator = createIterator(cursor);

        PartnerBookmark folder = iterator.next();
        assertNotNull(folder);
        assertEquals(1L, folder.mId);
        assertEquals(PartnerBookmarksReader.ROOT_FOLDER_ID, folder.mParentId);
        assertTrue(folder.mIsFolder);
        assertNull(folder.mUrl);
        assertEquals("Partner Root", folder.mTitle);
        assertNull(folder.mFavicon);
        assertNull(folder.mTouchicon);

        PartnerBookmark bookmark = iterator.next();
        assertNotNull(bookmark);
        assertEquals(2L, bookmark.mId);
        assertEquals(1L, bookmark.mParentId);
        assertFalse(bookmark.mIsFolder);
        assertEquals("https://example.com", bookmark.mUrl);
        assertEquals("Example", bookmark.mTitle);
        assertArrayEquals(favicon, bookmark.mFavicon);
        assertArrayEquals(touchicon, bookmark.mTouchicon);

        iterator.close();
    }

    @Test
    public void next_ReservedContainerIdZero_Dropped() {
        MatrixCursor cursor = new MatrixCursor(FULL_COLUMNS);
        cursor.addRow(
                new Object[] {
                    0L,
                    "https://container.example",
                    "Container",
                    BOOKMARK_TYPE_FOLDER,
                    0L,
                    null,
                    null
                });
        BookmarkIterator iterator = createIterator(cursor);

        assertTrue(iterator.hasNext());
        assertNull(iterator.next());
        assertFalse(iterator.hasNext());
        iterator.close();
    }

    @Test
    public void next_NonFolderNullUrlDropped_FolderNullUrlKept() {
        MatrixCursor cursor = new MatrixCursor(FULL_COLUMNS);
        cursor.addRow(
                new Object[] {
                    1L, null, "Bookmark Without Url", BOOKMARK_TYPE_BOOKMARK, 0L, null, null
                });
        cursor.addRow(
                new Object[] {
                    2L, null, "Folder Without Url", BOOKMARK_TYPE_FOLDER, 0L, null, null
                });
        BookmarkIterator iterator = createIterator(cursor);

        assertNull(iterator.next());

        PartnerBookmark folder = iterator.next();
        assertNotNull(folder);
        assertEquals(2L, folder.mId);
        assertTrue(folder.mIsFolder);
        assertNull(folder.mUrl);
        assertEquals("Folder Without Url", folder.mTitle);
        iterator.close();
    }

    @Test
    public void next_NullTitle_DroppedForBookmarkAndFolder() {
        MatrixCursor cursor = new MatrixCursor(FULL_COLUMNS);
        cursor.addRow(
                new Object[] {
                    1L, "https://notitle.example", null, BOOKMARK_TYPE_BOOKMARK, 0L, null, null
                });
        cursor.addRow(new Object[] {2L, null, null, BOOKMARK_TYPE_FOLDER, 0L, null, null});
        BookmarkIterator iterator = createIterator(cursor);

        assertNull(iterator.next());
        assertNull(iterator.next());
        assertFalse(iterator.hasNext());
        iterator.close();
    }

    @Test
    public void next_MissingColumn_ReturnsNull() {
        MatrixCursor cursor =
                new MatrixCursor(new String[] {"_id", "url", "title", "type", "parent", "favicon"});
        cursor.addRow(
                new Object[] {
                    1L, "https://missing-col.example", "Title", BOOKMARK_TYPE_BOOKMARK, 0L, null
                });
        BookmarkIterator iterator = createIterator(cursor);

        assertTrue(iterator.hasNext());
        assertNull(iterator.next());
        iterator.close();
    }

    @Test
    public void close_ClosesUnderlyingCursor() {
        MatrixCursor cursor = new MatrixCursor(FULL_COLUMNS);
        BookmarkIterator iterator = createIterator(cursor);

        assertFalse(cursor.isClosed());
        iterator.close();
        assertTrue(cursor.isClosed());
    }

    private BookmarkIterator createIterator(Cursor cursor) {
        return createIterator(new FakePartnerBookmarksProvider(cursor, /* exception= */ null));
    }

    private BookmarkIterator createIterator(FakePartnerBookmarksProvider provider) {
        ShadowContentResolver.registerProviderInternal(PROVIDER_AUTHORITY, provider);
        AtomicReference<BookmarkIterator> result = new AtomicReference<>();
        PartnerBookmarksProviderIterator.createIfAvailable(result::set);
        RobolectricUtil.runAllBackgroundAndUi();
        BookmarkIterator iterator = result.get();
        assertNotNull(iterator);
        return iterator;
    }

    private static class FakePartnerBookmarksProvider extends ContentProvider {
        private final Cursor mCursor;
        private final RuntimeException mException;

        private Uri mLastUri;
        private String mLastSortOrder;

        FakePartnerBookmarksProvider(Cursor cursor, RuntimeException exception) {
            mCursor = cursor;
            mException = exception;
        }

        @Override
        public boolean onCreate() {
            return true;
        }

        @Override
        public Cursor query(
                Uri uri,
                String[] projection,
                String selection,
                String[] selectionArgs,
                String sortOrder) {
            mLastUri = uri;
            mLastSortOrder = sortOrder;
            if (mException != null) {
                throw mException;
            }
            return mCursor;
        }

        @Override
        public String getType(Uri uri) {
            return null;
        }

        @Override
        public Uri insert(Uri uri, ContentValues values) {
            return null;
        }

        @Override
        public int delete(Uri uri, String selection, String[] selectionArgs) {
            return 0;
        }

        @Override
        public int update(Uri uri, ContentValues values, String selection, String[] selectionArgs) {
            return 0;
        }
    }
}
