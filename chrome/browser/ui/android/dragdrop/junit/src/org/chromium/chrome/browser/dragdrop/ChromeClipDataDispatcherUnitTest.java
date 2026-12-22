// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.dragdrop;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyFloat;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.mockito.Mockito.withSettings;

import android.content.ClipData;
import android.content.ClipDescription;
import android.content.Intent;
import android.os.PersistableBundle;
import android.view.DragEvent;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.dragdrop.ChromeDropHandlers.BookmarkFolderHandler;
import org.chromium.chrome.browser.dragdrop.ChromeDropHandlers.BookmarkItemHandler;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkType;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.url.GURL;

/** Unit tests for {@link ChromeClipDataDispatcher}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(manifest = Config.NONE)
public class ChromeClipDataDispatcherUnitTest {
    private static final BookmarkId BOOKMARK_ID = new BookmarkId(42, BookmarkType.NORMAL);
    private static final BookmarkId FOLDER_ID = new BookmarkId(7, BookmarkType.NORMAL);
    private static final String TITLE = "Example";
    private static final GURL URL = new GURL("https://example.com/");
    private static final float X = 12.5f;
    private static final float Y = 34.25f;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private BookmarkFolderHandler mFolderHandler;
    @Mock private BookmarkItemHandler mItemHandler;

    @Before
    public void setUp() {
        ChromeActiveDragToken.beginDrag();
        // Shared defaults; only the onDrop() tests reach the handlers.
        lenient()
                .when(mFolderHandler.onBookmarkFolderDropped(any(), anyFloat(), anyFloat()))
                .thenReturn(true);
        lenient()
                .when(mItemHandler.onBookmarkItemDropped(any(), anyFloat(), anyFloat()))
                .thenReturn(true);
    }

    @After
    public void tearDown() {
        ChromeActiveDragToken.endDrag();
    }

    private ChromeDropHandlers folderOnly() {
        return new ChromeDropHandlers.Builder().setBookmarkFolderHandler(mFolderHandler).build();
    }

    private ChromeDropHandlers itemOnly() {
        return new ChromeDropHandlers.Builder().setBookmarkItemHandler(mItemHandler).build();
    }

    private ChromeDropHandlers both() {
        return new ChromeDropHandlers.Builder()
                .setBookmarkFolderHandler(mFolderHandler)
                .setBookmarkItemHandler(mItemHandler)
                .build();
    }

    private static ChromeDropHandlers neither() {
        return new ChromeDropHandlers.Builder().build();
    }

    private static ClipData folderClip() {
        return new ChromeBookmarkFolderDropData(FOLDER_ID, TITLE).toClipData();
    }

    private static ClipData itemClip() {
        return new ChromeBookmarkItemDropData(BOOKMARK_ID, URL, TITLE).toClipData();
    }

    private static DragEvent dropEvent(ClipData clipData) {
        return dropEvent(clipData, clipData.getDescription());
    }

    private static DragEvent dropEvent(ClipData clipData, ClipDescription desc) {
        // Lenient: a fully populated fake event; not every test path reads every getter (e.g.
        // onDrop() reads the description from the ClipData, not the event).
        DragEvent event = mock(DragEvent.class, withSettings().strictness(Strictness.LENIENT));
        when(event.getAction()).thenReturn(DragEvent.ACTION_DROP);
        when(event.getClipData()).thenReturn(clipData);
        when(event.getClipDescription()).thenReturn(desc);
        when(event.getX()).thenReturn(X);
        when(event.getY()).thenReturn(Y);
        return event;
    }

    // canHandle()

    @Test
    public void testCanHandle_folderHandlerOnly() {
        assertTrue(ChromeClipDataDispatcher.canHandle(folderClip().getDescription(), folderOnly()));
        assertFalse(ChromeClipDataDispatcher.canHandle(itemClip().getDescription(), folderOnly()));
    }

    @Test
    public void testCanHandle_itemHandlerOnly() {
        assertTrue(ChromeClipDataDispatcher.canHandle(itemClip().getDescription(), itemOnly()));
        assertFalse(ChromeClipDataDispatcher.canHandle(folderClip().getDescription(), itemOnly()));
    }

    @Test
    public void testCanHandle_bothHandlers() {
        assertTrue(ChromeClipDataDispatcher.canHandle(folderClip().getDescription(), both()));
        assertTrue(ChromeClipDataDispatcher.canHandle(itemClip().getDescription(), both()));
    }

    @Test
    public void testCanHandle_noHandlers() {
        assertFalse(ChromeClipDataDispatcher.canHandle(folderClip().getDescription(), neither()));
        assertFalse(ChromeClipDataDispatcher.canHandle(itemClip().getDescription(), neither()));
    }

    @Test
    public void testCanHandle_nullDescription() {
        assertFalse(ChromeClipDataDispatcher.canHandle(null, both()));
    }

    @Test
    public void testCanHandle_untrustedOrUnrelatedDrag() {
        ClipDescription plainText =
                new ClipDescription(null, new String[] {ClipDescription.MIMETYPE_TEXT_PLAIN});
        assertFalse(ChromeClipDataDispatcher.canHandle(plainText, both()));

        ClipDescription staleItem = itemClip().getDescription();
        ChromeActiveDragToken.endDrag();
        assertFalse(ChromeClipDataDispatcher.canHandle(staleItem, both()));
    }

    // onDrop()

    @Test
    public void testOnDrop_folderHandlerOnly() {
        assertTrue(ChromeClipDataDispatcher.onDrop(dropEvent(folderClip()), folderOnly()));
        verify(mFolderHandler).onBookmarkFolderDropped(any(), eq(X), eq(Y));

        assertFalse(ChromeClipDataDispatcher.onDrop(dropEvent(itemClip()), folderOnly()));
        verify(mItemHandler, never()).onBookmarkItemDropped(any(), anyFloat(), anyFloat());
    }

    @Test
    public void testOnDrop_itemHandlerOnly() {
        assertTrue(ChromeClipDataDispatcher.onDrop(dropEvent(itemClip()), itemOnly()));
        verify(mItemHandler).onBookmarkItemDropped(any(), eq(X), eq(Y));

        assertFalse(ChromeClipDataDispatcher.onDrop(dropEvent(folderClip()), itemOnly()));
        verify(mFolderHandler, never()).onBookmarkFolderDropped(any(), anyFloat(), anyFloat());
    }

    @Test
    public void testOnDrop_bothHandlers_routesToMatchingHandler() {
        assertTrue(ChromeClipDataDispatcher.onDrop(dropEvent(folderClip()), both()));
        verify(mFolderHandler).onBookmarkFolderDropped(any(), eq(X), eq(Y));
        verify(mItemHandler, never()).onBookmarkItemDropped(any(), anyFloat(), anyFloat());

        assertTrue(ChromeClipDataDispatcher.onDrop(dropEvent(itemClip()), both()));
        verify(mItemHandler).onBookmarkItemDropped(any(), eq(X), eq(Y));
    }

    @Test
    public void testOnDrop_noHandlers() {
        assertFalse(ChromeClipDataDispatcher.onDrop(dropEvent(folderClip()), neither()));
        assertFalse(ChromeClipDataDispatcher.onDrop(dropEvent(itemClip()), neither()));
    }

    @Test
    public void testOnDrop_nullClipData() {
        assertFalse(
                ChromeClipDataDispatcher.onDrop(
                        dropEvent(null, itemClip().getDescription()), both()));
        verify(mItemHandler, never()).onBookmarkItemDropped(any(), anyFloat(), anyFloat());
    }

    @Test
    public void testOnDrop_readsDescriptionFromClipData() {
        // The dispatcher trusts the ClipData's own description, not DragEvent#getClipDescription().
        assertTrue(ChromeClipDataDispatcher.onDrop(dropEvent(itemClip(), null), both()));
        verify(mItemHandler).onBookmarkItemDropped(any(), eq(X), eq(Y));
    }

    @Test
    public void testOnDrop_invalidPayload_returnsFalse() {
        // Valid MIME type and token, but the item lacks the bookmark Intent extras.
        PersistableBundle extras = new PersistableBundle();
        ChromeActiveDragToken.attach(extras);
        ClipDescription desc =
                new ClipDescription(
                        null, new String[] {MimeTypeUtils.CHROME_MIMETYPE_BOOKMARK_FOLDER});
        desc.setExtras(extras);
        ClipData clipData = new ClipData(desc, new ClipData.Item(null, new Intent(), null));

        assertFalse(ChromeClipDataDispatcher.onDrop(dropEvent(clipData), both()));
        verify(mFolderHandler, never()).onBookmarkFolderDropped(any(), anyFloat(), anyFloat());
    }

    @Test
    public void testOnDrop_propagatesHandlerResult() {
        when(mFolderHandler.onBookmarkFolderDropped(any(), anyFloat(), anyFloat()))
                .thenReturn(false);
        when(mItemHandler.onBookmarkItemDropped(any(), anyFloat(), anyFloat())).thenReturn(false);

        assertFalse(ChromeClipDataDispatcher.onDrop(dropEvent(folderClip()), both()));
        assertFalse(ChromeClipDataDispatcher.onDrop(dropEvent(itemClip()), both()));
    }

    @Test
    public void testOnDrop_forwardsPayloadAndCoordinates() {
        ArgumentCaptor<ChromeBookmarkFolderDropData> folderCaptor =
                ArgumentCaptor.forClass(ChromeBookmarkFolderDropData.class);
        ArgumentCaptor<ChromeBookmarkItemDropData> itemCaptor =
                ArgumentCaptor.forClass(ChromeBookmarkItemDropData.class);

        ChromeClipDataDispatcher.onDrop(dropEvent(folderClip()), both());
        ChromeClipDataDispatcher.onDrop(dropEvent(itemClip()), both());

        verify(mFolderHandler).onBookmarkFolderDropped(folderCaptor.capture(), eq(X), eq(Y));
        assertEquals(FOLDER_ID, folderCaptor.getValue().getFolderId());
        assertEquals(TITLE, folderCaptor.getValue().getTitle());

        verify(mItemHandler).onBookmarkItemDropped(itemCaptor.capture(), eq(X), eq(Y));
        assertEquals(BOOKMARK_ID, itemCaptor.getValue().getBookmarkId());
        assertEquals(URL, itemCaptor.getValue().getUrl());
        assertEquals(TITLE, itemCaptor.getValue().getTitle());
    }
}
