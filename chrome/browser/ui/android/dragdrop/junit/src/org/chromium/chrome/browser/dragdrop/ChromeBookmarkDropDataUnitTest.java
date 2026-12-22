// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.dragdrop;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.when;

import android.content.ClipData;
import android.content.ClipDescription;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.PersistableBundle;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkType;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.url.GURL;

/** Unit tests for {@link ChromeBookmarkItemDropData} and {@link ChromeBookmarkFolderDropData}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(manifest = Config.NONE)
public class ChromeBookmarkDropDataUnitTest {
    private static final BookmarkId BOOKMARK_ID = new BookmarkId(42, BookmarkType.NORMAL);
    private static final BookmarkId FOLDER_ID = new BookmarkId(7, BookmarkType.NORMAL);
    private static final String TITLE = "Example";
    private static final GURL URL = new GURL("https://example.com/");

    @Before
    public void setUp() {
        ChromeActiveDragToken.beginDrag();
    }

    @After
    public void tearDown() {
        ChromeActiveDragToken.endDrag();
    }

    private static ClipData itemClip() {
        return new ChromeBookmarkItemDropData(BOOKMARK_ID, URL, TITLE).toClipData();
    }

    private static ClipData folderClip() {
        return new ChromeBookmarkFolderDropData(FOLDER_ID, TITLE).toClipData();
    }

    /** Returns ClipData with a valid active token and the given MIME type and item. */
    private static ClipData clipWithActiveToken(String mimeType, ClipData.Item item) {
        PersistableBundle extras = new PersistableBundle();
        ChromeActiveDragToken.attach(extras);
        ClipDescription desc = new ClipDescription(null, new String[] {mimeType});
        desc.setExtras(extras);
        return new ClipData(desc, item);
    }

    /** Returns a copy of the item ClipData with its URL extra replaced by {@code url}. */
    private static ClipData itemClipWithUrl(String url) {
        ClipData clipData = itemClip();
        Intent intent = clipData.getItemAt(0).getIntent();
        intent.putExtra(ChromeBookmarkItemDropData.EXTRA_URL, url);
        return clipData;
    }

    // Round trips.

    @Test
    public void testItem_roundTrip() {
        ClipData clipData = itemClip();

        assertTrue(ChromeBookmarkItemDropData.isType(clipData.getDescription()));
        ChromeBookmarkItemDropData data = ChromeBookmarkItemDropData.fromClipData(clipData);
        assertNotNull(data);
        assertEquals(BOOKMARK_ID, data.getBookmarkId());
        assertEquals(URL, data.getUrl());
        assertEquals(TITLE, data.getTitle());
    }

    @Test
    public void testFolder_roundTrip() {
        ClipData clipData = folderClip();

        assertTrue(ChromeBookmarkFolderDropData.isType(clipData.getDescription()));
        ChromeBookmarkFolderDropData data = ChromeBookmarkFolderDropData.fromClipData(clipData);
        assertNotNull(data);
        assertEquals(FOLDER_ID, data.getFolderId());
        assertEquals(TITLE, data.getTitle());
    }

    @Test
    public void testRoundTrip_nonNormalBookmarkType() {
        BookmarkId readingListId = new BookmarkId(3, BookmarkType.READING_LIST);
        ChromeBookmarkItemDropData data =
                ChromeBookmarkItemDropData.fromClipData(
                        new ChromeBookmarkItemDropData(readingListId, URL, TITLE).toClipData());
        assertNotNull(data);
        assertEquals(readingListId, data.getBookmarkId());
    }

    // ClipData shape.

    @Test
    public void testDescription_hasNoUserData() {
        for (ClipData clipData : new ClipData[] {itemClip(), folderClip()}) {
            ClipDescription desc = clipData.getDescription();
            assertNull(desc.getLabel());
            PersistableBundle extras = desc.getExtras();
            assertNotNull(extras);
            assertEquals("Only the drag token is expected", 1, extras.keySet().size());
        }
    }

    @Test
    public void testItemAndFolder_exportOnlyBookmarkData() {
        for (ClipData clipData : new ClipData[] {itemClip(), folderClip()}) {
            ClipDescription desc = clipData.getDescription();
            assertEquals(1, desc.getMimeTypeCount());
            assertFalse(desc.hasMimeType(ClipDescription.MIMETYPE_TEXT_PLAIN));
            assertFalse(desc.hasMimeType(ClipDescription.MIMETYPE_TEXT_INTENT));

            ClipData.Item item = clipData.getItemAt(0);
            assertNull(item.getText());
            Intent intent = item.getIntent();
            assertNull(intent.getAction());
            assertNull(intent.getCategories());
            assertNull(intent.getData());
        }
    }

    @Test
    public void testNeverDeclaresUriList() {
        // Drop targets like LocationBarDragDropHandler accept text/uri-list drags early, so
        // bookmark ClipData must not declare it.
        for (ClipData clipData : new ClipData[] {itemClip(), folderClip()}) {
            assertFalse(
                    clipData.getDescription().hasMimeType(ClipDescription.MIMETYPE_TEXT_URILIST));
            assertNull(clipData.getItemAt(0).getUri());
        }
    }

    // Wrong MIME type.

    @Test
    public void testTypesAreNotInterchangeable() {
        assertFalse(ChromeBookmarkFolderDropData.isType(itemClip().getDescription()));
        assertNull(ChromeBookmarkFolderDropData.fromClipData(itemClip()));
        assertFalse(ChromeBookmarkItemDropData.isType(folderClip().getDescription()));
        assertNull(ChromeBookmarkItemDropData.fromClipData(folderClip()));
    }

    @Test
    public void testWrongMimeTypeWithValidToken() {
        ClipData clipData =
                clipWithActiveToken(
                        ClipDescription.MIMETYPE_TEXT_PLAIN, new ClipData.Item(URL.getSpec()));

        assertFalse(ChromeBookmarkItemDropData.isType(clipData.getDescription()));
        assertNull(ChromeBookmarkItemDropData.fromClipData(clipData));
        assertFalse(ChromeBookmarkFolderDropData.isType(clipData.getDescription()));
        assertNull(ChromeBookmarkFolderDropData.fromClipData(clipData));
    }

    // Inactive or mismatched token.

    @Test
    public void testRejectedAfterDragEnds() {
        ClipData item = itemClip();
        ClipData folder = folderClip();

        ChromeActiveDragToken.endDrag();

        assertFalse(ChromeBookmarkItemDropData.isType(item.getDescription()));
        assertNull(ChromeBookmarkItemDropData.fromClipData(item));
        assertFalse(ChromeBookmarkFolderDropData.isType(folder.getDescription()));
        assertNull(ChromeBookmarkFolderDropData.fromClipData(folder));
    }

    @Test
    public void testRejectedFromPreviousDrag() {
        ClipData item = itemClip();
        ClipData folder = folderClip();

        ChromeActiveDragToken.endDrag();
        ChromeActiveDragToken.beginDrag();

        assertFalse(ChromeBookmarkItemDropData.isType(item.getDescription()));
        assertNull(ChromeBookmarkItemDropData.fromClipData(item));
        assertFalse(ChromeBookmarkFolderDropData.isType(folder.getDescription()));
        assertNull(ChromeBookmarkFolderDropData.fromClipData(folder));
    }

    @Test
    public void testRejectsMissingToken() {
        ClipDescription desc =
                new ClipDescription(
                        null, new String[] {MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_ITEM});
        ClipData clipData = new ClipData(desc, itemClip().getItemAt(0));

        assertFalse(ChromeBookmarkItemDropData.isType(desc));
        assertNull(ChromeBookmarkItemDropData.fromClipData(clipData));
    }

    // Missing or invalid item data.

    @Test
    public void testRejectsMissingIntentExtras() {
        ClipData item =
                clipWithActiveToken(
                        MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_ITEM,
                        new ClipData.Item(
                                URL.getSpec(),
                                new Intent(Intent.ACTION_VIEW, Uri.parse(URL.getSpec())),
                                null));
        ClipData folder =
                clipWithActiveToken(
                        MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_FOLDER,
                        new ClipData.Item(null, new Intent(), null));

        assertNull(ChromeBookmarkItemDropData.fromClipData(item));
        assertNull(ChromeBookmarkFolderDropData.fromClipData(folder));
    }

    @Test
    public void testRejectsMissingIntent() {
        ClipData item =
                clipWithActiveToken(
                        MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_ITEM,
                        new ClipData.Item(URL.getSpec()));
        ClipData folder =
                clipWithActiveToken(
                        MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_FOLDER, new ClipData.Item(TITLE));

        assertNull(ChromeBookmarkItemDropData.fromClipData(item));
        assertNull(ChromeBookmarkFolderDropData.fromClipData(folder));
    }

    @Test
    public void testRejectsMissingTitle() {
        ClipData item = itemClip();
        removeExtrasWithValue(item.getItemAt(0).getIntent(), TITLE);
        ClipData folder = folderClip();
        removeExtrasWithValue(folder.getItemAt(0).getIntent(), TITLE);

        assertNull(ChromeBookmarkItemDropData.fromClipData(item));
        assertNull(ChromeBookmarkFolderDropData.fromClipData(folder));
    }

    @Test
    public void testItem_rejectsMissingUrl() {
        ClipData item = itemClip();
        item.getItemAt(0).getIntent().removeExtra(ChromeBookmarkItemDropData.EXTRA_URL);

        assertNull(ChromeBookmarkItemDropData.fromClipData(item));
    }

    @Test
    public void testEmptyTitle_roundTrips() {
        ChromeBookmarkItemDropData item =
                ChromeBookmarkItemDropData.fromClipData(
                        new ChromeBookmarkItemDropData(BOOKMARK_ID, URL, "").toClipData());
        ChromeBookmarkFolderDropData folder =
                ChromeBookmarkFolderDropData.fromClipData(
                        new ChromeBookmarkFolderDropData(FOLDER_ID, "").toClipData());

        assertNotNull(item);
        assertEquals("", item.getTitle());
        assertNotNull(folder);
        assertEquals("", folder.getTitle());
    }

    @Test
    public void testRejectsOutOfRangeBookmarkType() {
        for (int type : new int[] {-1, BookmarkType.LAST + 1}) {
            ClipData item = itemClip();
            item.getItemAt(0)
                    .getIntent()
                    .putExtra(ChromeBookmarkItemDropData.EXTRA_BOOKMARK_TYPE, type);
            ClipData folder = folderClip();
            folder.getItemAt(0)
                    .getIntent()
                    .putExtra(ChromeBookmarkFolderDropData.EXTRA_FOLDER_TYPE, type);

            assertNull(ChromeBookmarkItemDropData.fromClipData(item));
            assertNull(ChromeBookmarkFolderDropData.fromClipData(folder));
        }
    }

    @Test
    public void testItem_rejectsInvalidUrl() {
        assertNull(ChromeBookmarkItemDropData.fromClipData(itemClipWithUrl("not a url")));
    }

    /**
     * Bookmarks may legitimately be bookmarklets (javascript:) or internal pages (chrome://), and
     * dragging them within Chrome must still work, so non-HTTP(S) schemes are preserved. Drop
     * targets decide whether they open such URLs.
     */
    @Test
    public void testItem_preservesNonHttpUrls() {
        for (String spec : new String[] {"javascript:void(0)", "chrome://settings/"}) {
            ChromeBookmarkItemDropData data =
                    ChromeBookmarkItemDropData.fromClipData(itemClipWithUrl(spec));
            assertNotNull(spec, data);
            assertEquals(spec, data.getUrl().getSpec());
        }
    }

    // Null and empty inputs.

    @Test
    public void testNullInputs() {
        assertFalse(ChromeBookmarkItemDropData.isType(null));
        assertNull(ChromeBookmarkItemDropData.fromClipData(null));
        assertFalse(ChromeBookmarkFolderDropData.isType(null));
        assertNull(ChromeBookmarkFolderDropData.fromClipData(null));
    }

    @Test
    public void testEmptyClipData() {
        ClipData item = mock(ClipData.class);
        when(item.getDescription()).thenReturn(itemClip().getDescription());
        when(item.getItemCount()).thenReturn(0);
        ClipData folder = mock(ClipData.class);
        when(folder.getDescription()).thenReturn(folderClip().getDescription());
        when(folder.getItemCount()).thenReturn(0);

        assertNull(ChromeBookmarkItemDropData.fromClipData(item));
        assertNull(ChromeBookmarkFolderDropData.fromClipData(folder));
    }

    /** Removes the Intent's String extras whose value is {@code value}, e.g. the title. */
    private void removeExtrasWithValue(Intent intent, String value) {
        Bundle extras = intent.getExtras();
        assertNotNull(extras);
        for (String key : extras.keySet()) {
            if (value.equals(extras.getString(key))) intent.removeExtra(key);
        }
    }
}
