// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.partnerbookmarks;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.content.Context;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.partnercustomizations.PartnerBrowserCustomizations;
import org.chromium.chrome.browser.profiles.Profile;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.NoSuchElementException;
import java.util.concurrent.atomic.AtomicLong;
import java.util.function.Function;

/** Unit tests for PartnerBookmarksReader. */
@RunWith(BaseRobolectricTestRunner.class)
public class PartnerBookmarksReaderTest {

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Context mContextMock;
    @Mock private Profile mProfileMock;
    @Mock private PartnerBookmarksReader.Natives mJniMock;
    @Mock private PartnerBrowserCustomizations mBrowserCustomizations;
    @Mock private PartnerBookmarksReader.FaviconUpdateObserver mFaviconObserverMock;
    @Mock private PartnerBookmarksReader.FaviconUpdateObserver mRemovedFaviconObserverMock;
    @Captor private ArgumentCaptor<Runnable> mBrowserCustomizationsInitCallback;

    private final List<PartnerBookmarksReader.FaviconUpdateObserver> mAddedObservers =
            new ArrayList<>();

    @Before
    public void setUp() {
        PartnerBookmarksReaderJni.setInstanceForTesting(mJniMock);
        doNothing()
                .when(mBrowserCustomizations)
                .setOnInitializeAsyncFinished(mBrowserCustomizationsInitCallback.capture());
    }

    @After
    public void tearDown() {
        for (PartnerBookmarksReader.FaviconUpdateObserver observer : mAddedObservers) {
            PartnerBookmarksReader.removeFaviconUpdateObserver(observer);
        }
        mAddedObservers.clear();
        new PartnerBookmarksFaviconThrottle().clearEntries();
    }

    /**
     * Utility to decrease code duplication across the different tests in this suite.
     *
     * @param browserCustomizationsInitialized Whether the partner customizations is initialized.
     *     Used to test the potential async initialization of the class.
     * @param nativePartnerBookmarksReader The native partner bookmarks reader is null. Used to test
     *     potential failure paths when the profile is null.
     */
    PartnerBookmarksReader createPartnerBookmarksReader(
            boolean browserCustomizationsInitialized, boolean hasNullNativePointer) {
        when(mBrowserCustomizations.isInitialized()).thenReturn(browserCustomizationsInitialized);
        return new PartnerBookmarksReader(
                mContextMock,
                mBrowserCustomizations,
                hasNullNativePointer
                        ? PartnerBookmarksReader.NULL_NATIVE_POINTER
                        : PartnerBookmarksReader.NULL_NATIVE_POINTER + 1);
    }

    @Test
    public void partnerBrowserCustomizations_BookmarkEditingDisabled_AlreadyInitialized() {
        createPartnerBookmarksReader(
                /* browserCustomizationsInitialized= */ true, /* hasNullNativePointer= */ false);

        verify(mBrowserCustomizations, never()).initializeAsync(mContextMock);

        when(mBrowserCustomizations.isBookmarksEditingDisabled()).thenReturn(true);
        mBrowserCustomizationsInitCallback.getValue().run();
        verify(mJniMock).disablePartnerBookmarksEditing();
    }

    @Test
    public void partnerBrowserCustomizations_BookmarkEditingDisabled_NotAlreadyInitialized() {
        createPartnerBookmarksReader(
                /* browserCustomizationsInitialized= */ false, /* hasNullNativePointer= */ false);

        verify(mBrowserCustomizations).initializeAsync(mContextMock);

        when(mBrowserCustomizations.isBookmarksEditingDisabled()).thenReturn(true);
        mBrowserCustomizationsInitCallback.getValue().run();
        verify(mJniMock).disablePartnerBookmarksEditing();
    }

    @Test
    public void partnerBrowserCustomizations_BookmarkEditingAllowed_AlreadyInitialized() {
        createPartnerBookmarksReader(
                /* browserCustomizationsInitialized= */ true, /* hasNullNativePointer= */ false);

        verify(mBrowserCustomizations, never()).initializeAsync(mContextMock);

        when(mBrowserCustomizations.isBookmarksEditingDisabled()).thenReturn(false);
        mBrowserCustomizationsInitCallback.getValue().run();
        verify(mJniMock, never()).disablePartnerBookmarksEditing();
    }

    @Test
    public void partnerBrowserCustomizations_BookmarkEditingAllowed_NotAlreadyInitialized() {
        createPartnerBookmarksReader(
                /* browserCustomizationsInitialized= */ false, /* hasNullNativePointer= */ false);

        verify(mBrowserCustomizations).initializeAsync(mContextMock);

        when(mBrowserCustomizations.isBookmarksEditingDisabled()).thenReturn(false);
        mBrowserCustomizationsInitCallback.getValue().run();
        verify(mJniMock, never()).disablePartnerBookmarksEditing();
    }

    @Test
    public void partnerBookmarksCreationComplete_NotCalledWithoutBrowserCustomizations() {
        PartnerBookmarksReader reader =
                createPartnerBookmarksReader(
                        /* browserCustomizationsInitialized= */ true,
                        /* hasNullNativePointer= */ false);
        reader.onBookmarksRead();

        verify(mJniMock, never()).partnerBookmarksCreationComplete(anyLong());
    }

    @Test
    public void partnerBookmarksCreationComplete_NotCalledWithoutBookmarksRead() {
        createPartnerBookmarksReader(
                /* browserCustomizationsInitialized= */ true, /* hasNullNativePointer= */ false);
        when(mBrowserCustomizations.isBookmarksEditingDisabled()).thenReturn(false);
        mBrowserCustomizationsInitCallback.getValue().run();

        verify(mJniMock, never()).partnerBookmarksCreationComplete(anyLong());
    }

    @Test
    public void partnerBookmarksCreationComplete_Called_WithCustomizationsFirstThenBookmarks() {
        PartnerBookmarksReader reader =
                createPartnerBookmarksReader(
                        /* browserCustomizationsInitialized= */ true,
                        /* hasNullNativePointer= */ false);
        when(mBrowserCustomizations.isBookmarksEditingDisabled()).thenReturn(false);
        mBrowserCustomizationsInitCallback.getValue().run();
        reader.onBookmarksRead();

        verify(mJniMock).partnerBookmarksCreationComplete(anyLong());
    }

    @Test
    public void partnerBookmarksCreationComplete_Called_WithBookmarksFirstThenCustomizations() {
        PartnerBookmarksReader reader =
                createPartnerBookmarksReader(
                        /* browserCustomizationsInitialized= */ true,
                        /* hasNullNativePointer= */ false);
        when(mBrowserCustomizations.isBookmarksEditingDisabled()).thenReturn(false);
        reader.onBookmarksRead();
        mBrowserCustomizationsInitCallback.getValue().run();

        verify(mJniMock).partnerBookmarksCreationComplete(anyLong());
    }

    @Test
    public void shutDown_Called_WithBookmarksFirstThenCustomizations() {
        PartnerBookmarksReader reader =
                createPartnerBookmarksReader(
                        /* browserCustomizationsInitialized= */ true,
                        /* hasNullNativePointer= */ false);
        when(mBrowserCustomizations.isBookmarksEditingDisabled()).thenReturn(false);
        reader.onBookmarksRead();
        mBrowserCustomizationsInitCallback.getValue().run();

        verify(mJniMock, times(1)).destroy(PartnerBookmarksReader.NULL_NATIVE_POINTER + 1);
    }

    @Test
    public void shutDown_Called_WithCustomizationsFirstThenBookmarks() {
        PartnerBookmarksReader reader =
                createPartnerBookmarksReader(
                        /* browserCustomizationsInitialized= */ true,
                        /* hasNullNativePointer= */ false);
        when(mBrowserCustomizations.isBookmarksEditingDisabled()).thenReturn(false);
        mBrowserCustomizationsInitCallback.getValue().run();
        reader.onBookmarksRead();

        verify(mJniMock, times(1)).destroy(PartnerBookmarksReader.NULL_NATIVE_POINTER + 1);
    }

    @Test
    public void shutDown_NotCalled_WithoutBookmarksRead() {
        createPartnerBookmarksReader(
                /* browserCustomizationsInitialized= */ true, /* hasNullNativePointer= */ false);
        when(mBrowserCustomizations.isBookmarksEditingDisabled()).thenReturn(false);
        mBrowserCustomizationsInitCallback.getValue().run();

        verify(mJniMock, never()).destroy(anyLong());
    }

    @Test
    public void shutDown_NotCalled_WithoutBrowserCustomizations() {
        PartnerBookmarksReader reader =
                createPartnerBookmarksReader(
                        /* browserCustomizationsInitialized= */ true,
                        /* hasNullNativePointer= */ false);
        reader.onBookmarksRead();

        verify(mJniMock, never()).destroy(anyLong());
    }

    @Test
    public void constructor_WithProfile_InitializesNativeReader() {
        long nativePtr = 42L;
        when(mJniMock.init(mProfileMock)).thenReturn(nativePtr);
        when(mBrowserCustomizations.isInitialized()).thenReturn(true);

        PartnerBookmarksReader reader =
                new PartnerBookmarksReader(
                        ContextUtils.getApplicationContext(), mProfileMock, mBrowserCustomizations);
        verify(mJniMock).init(mProfileMock);

        mBrowserCustomizationsInitCallback.getValue().run();
        reader.onBookmarksRead();

        verify(mJniMock).partnerBookmarksCreationComplete(nativePtr);
        verify(mJniMock).destroy(nativePtr);
    }

    @Test
    public void readBookmarks_NullNativePointer_DoesNotRunTaskOrPush() {
        PartnerBookmarksReader reader =
                new PartnerBookmarksReader(
                        ContextUtils.getApplicationContext(),
                        mBrowserCustomizations,
                        PartnerBookmarksReader.NULL_NATIVE_POINTER);
        List<PushedBookmark> pushed = stubAddPartnerBookmark();
        FakeBookmarkIterator iterator = new FakeBookmarkIterator(makeFolder(1, 0, "Root"));

        reader.readBookmarks(iterator);
        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(iterator.isClosed());
        assertTrue(pushed.isEmpty());
        verify(mJniMock, never()).partnerBookmarksCreationComplete(anyLong());
        verify(mJniMock, never()).destroy(anyLong());
    }

    @Test
    public void readBookmarks_NullIterator_ExitsEarlyAndShutsDownAfterCustomizations() {
        PartnerBookmarksReader reader = createReaderWithRealContext();
        List<PushedBookmark> pushed = stubAddPartnerBookmark();

        reader.readBookmarks(null);
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(pushed.isEmpty());
        verify(mJniMock, never()).partnerBookmarksCreationComplete(anyLong());
        verify(mJniMock, never()).destroy(anyLong());

        mBrowserCustomizationsInitCallback.getValue().run();

        verify(mJniMock)
                .partnerBookmarksCreationComplete(PartnerBookmarksReader.NULL_NATIVE_POINTER + 1);
        verify(mJniMock).destroy(PartnerBookmarksReader.NULL_NATIVE_POINTER + 1);
    }

    @Test
    public void readBookmarks_NestedHierarchy_PushesInOrderWithNativeParentIds() {
        PartnerBookmarksReader reader = createReaderWithRealContext();
        List<PushedBookmark> pushed = stubAddPartnerBookmark();

        byte[] favicon = new byte[] {1, 2, 3};
        byte[] touchicon = new byte[] {4, 5, 6};
        PartnerBookmark bookmarkA = makeUrlBookmark(3, 2, "https://a.example", "Bookmark A");
        bookmarkA.mFavicon = favicon;
        bookmarkA.mTouchicon = touchicon;

        FakeBookmarkIterator iterator =
                new FakeBookmarkIterator(
                        makeFolder(1, 0, "Top Folder"),
                        makeFolder(2, 1, "Sub Folder"),
                        bookmarkA,
                        makeUrlBookmark(4, 1, "https://b.example", "Bookmark B"));

        reader.readBookmarks(iterator);
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(iterator.isClosed());
        assertEquals(4, pushed.size());

        assertEquals("Top Folder", pushed.get(0).mTitle);
        assertNull(pushed.get(0).mUrl);
        assertTrue(pushed.get(0).mIsFolder);
        assertEquals(PartnerBookmarksReader.INVALID_BOOKMARK_ID, pushed.get(0).mParentId);

        assertEquals("Sub Folder", pushed.get(1).mTitle);
        assertTrue(pushed.get(1).mIsFolder);
        assertEquals(100L, pushed.get(1).mParentId);

        assertEquals("Bookmark A", pushed.get(2).mTitle);
        assertEquals("https://a.example", pushed.get(2).mUrl);
        assertFalse(pushed.get(2).mIsFolder);
        assertEquals(101L, pushed.get(2).mParentId);
        assertArrayEquals(favicon, pushed.get(2).mFavicon);
        assertArrayEquals(touchicon, pushed.get(2).mTouchicon);

        assertEquals("Bookmark B", pushed.get(3).mTitle);
        assertEquals("https://b.example", pushed.get(3).mUrl);
        assertFalse(pushed.get(3).mIsFolder);
        assertEquals(100L, pushed.get(3).mParentId);
    }

    @Test
    public void readBookmarks_DropsNullEntriesDuplicateIdsAndReservedRootId() {
        PartnerBookmarksReader reader = createReaderWithRealContext();
        List<PushedBookmark> pushed = stubAddPartnerBookmark();

        FakeBookmarkIterator iterator =
                new FakeBookmarkIterator(
                        null,
                        makeFolder(PartnerBookmarksReader.ROOT_FOLDER_ID, 0, "Colliding Root"),
                        makeFolder(1, 0, "First Root"),
                        makeFolder(1, 0, "Duplicate Root"),
                        makeUrlBookmark(2, 1, "https://first.example", "First Child"),
                        makeUrlBookmark(2, 1, "https://second.example", "Duplicate Child"));

        reader.readBookmarks(iterator);
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(iterator.isClosed());
        assertEquals(2, pushed.size());
        assertEquals("First Root", pushed.get(0).mTitle);
        assertEquals("First Child", pushed.get(1).mTitle);
        assertEquals("https://first.example", pushed.get(1).mUrl);
    }

    @Test
    public void readBookmarks_DeduplicatesNonFolderUrls_KeepsFoldersWithNullUrls() {
        PartnerBookmarksReader reader = createReaderWithRealContext();
        List<PushedBookmark> pushed = stubAddPartnerBookmark();

        FakeBookmarkIterator iterator =
                new FakeBookmarkIterator(
                        makeFolder(1, 0, "Root"),
                        makeFolder(2, 1, "Folder One"),
                        makeFolder(3, 1, "Folder Two"),
                        makeUrlBookmark(4, 1, "https://dup.example", "First Bookmark"),
                        makeUrlBookmark(5, 1, "https://dup.example", "Second Bookmark"));

        reader.readBookmarks(iterator);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(4, pushed.size());
        assertEquals("Root", pushed.get(0).mTitle);
        assertEquals("Folder One", pushed.get(1).mTitle);
        assertEquals("Folder Two", pushed.get(2).mTitle);
        assertEquals("First Bookmark", pushed.get(3).mTitle);
    }

    @Test
    public void readBookmarks_MissingParentId_ReparentsToRoot() {
        PartnerBookmarksReader reader = createReaderWithRealContext();
        List<PushedBookmark> pushed = stubAddPartnerBookmark();

        FakeBookmarkIterator iterator =
                new FakeBookmarkIterator(
                        makeFolder(10, 999, "Orphan Root"),
                        makeUrlBookmark(11, 10, "https://child.example", "Child"));

        reader.readBookmarks(iterator);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(2, pushed.size());
        assertEquals("Orphan Root", pushed.get(0).mTitle);
        assertEquals(PartnerBookmarksReader.INVALID_BOOKMARK_ID, pushed.get(0).mParentId);
        assertEquals("Child", pushed.get(1).mTitle);
        assertEquals(100L, pushed.get(1).mParentId);
    }

    @Test
    public void readBookmarks_SelfParentId_ReparentsToRoot() {
        PartnerBookmarksReader reader = createReaderWithRealContext();
        List<PushedBookmark> pushed = stubAddPartnerBookmark();

        FakeBookmarkIterator iterator =
                new FakeBookmarkIterator(
                        makeFolder(10, 10, "Self Root"),
                        makeUrlBookmark(11, 10, "https://child.example", "Child"));

        reader.readBookmarks(iterator);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(2, pushed.size());
        assertEquals("Self Root", pushed.get(0).mTitle);
        assertEquals(PartnerBookmarksReader.INVALID_BOOKMARK_ID, pushed.get(0).mParentId);
        assertEquals("Child", pushed.get(1).mTitle);
        assertEquals(100L, pushed.get(1).mParentId);
    }

    @Test
    public void readBookmarks_MultiNodeCycle_Dropped() {
        PartnerBookmarksReader reader = createReaderWithRealContext();
        List<PushedBookmark> pushed = stubAddPartnerBookmark();

        FakeBookmarkIterator iterator =
                new FakeBookmarkIterator(
                        makeFolder(10, 0, "Valid Root"),
                        makeFolder(1, 2, "Cycle A"),
                        makeFolder(2, 1, "Cycle B"));

        reader.readBookmarks(iterator);
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(iterator.isClosed());
        assertEquals(1, pushed.size());
        assertEquals("Valid Root", pushed.get(0).mTitle);
    }

    @Test
    public void readBookmarks_ZeroTopLevelEntries_Ignored() {
        PartnerBookmarksReader reader = createReaderWithRealContext();
        List<PushedBookmark> pushed = stubAddPartnerBookmark();
        FakeBookmarkIterator iterator = new FakeBookmarkIterator();

        reader.readBookmarks(iterator);
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(iterator.isClosed());
        assertTrue(pushed.isEmpty());
    }

    @Test
    public void readBookmarks_MultipleTopLevelEntries_Ignored() {
        PartnerBookmarksReader reader = createReaderWithRealContext();
        List<PushedBookmark> pushed = stubAddPartnerBookmark();
        FakeBookmarkIterator iterator =
                new FakeBookmarkIterator(makeFolder(1, 0, "Top One"), makeFolder(2, 0, "Top Two"));

        reader.readBookmarks(iterator);
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(iterator.isClosed());
        assertTrue(pushed.isEmpty());
    }

    @Test
    public void readBookmarks_InvalidNativeId_StopsSubtreeTraversalOnly() {
        PartnerBookmarksReader reader = createReaderWithRealContext();
        List<PushedBookmark> pushed =
                stubAddPartnerBookmarkWithOverride(
                        entry ->
                                "Bad Folder".equals(entry.mTitle)
                                        ? PartnerBookmarksReader.INVALID_BOOKMARK_ID
                                        : null);

        FakeBookmarkIterator iterator =
                new FakeBookmarkIterator(
                        makeFolder(1, 0, "Root"),
                        makeFolder(2, 1, "Bad Folder"),
                        makeUrlBookmark(3, 2, "https://skipped.example", "Skipped Child"),
                        makeUrlBookmark(4, 1, "https://sibling.example", "Sibling"));

        reader.readBookmarks(iterator);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(3, pushed.size());
        assertEquals("Root", pushed.get(0).mTitle);
        assertEquals(PartnerBookmarksReader.INVALID_BOOKMARK_ID, pushed.get(0).mParentId);
        assertEquals("Bad Folder", pushed.get(1).mTitle);
        assertEquals(100L, pushed.get(1).mParentId);
        assertEquals("Sibling", pushed.get(2).mTitle);
        assertEquals(100L, pushed.get(2).mParentId);
    }

    @Test
    public void readBookmarks_IllegalArgumentException_StopsSubtreeTraversalOnly() {
        PartnerBookmarksReader reader = createReaderWithRealContext();
        List<PushedBookmark> pushed =
                stubAddPartnerBookmarkWithOverride(
                        entry -> {
                            if ("Throwing Folder".equals(entry.mTitle)) {
                                throw new IllegalArgumentException("invalid node");
                            }
                            return null;
                        });

        FakeBookmarkIterator iterator =
                new FakeBookmarkIterator(
                        makeFolder(1, 0, "Root"),
                        makeFolder(2, 1, "Throwing Folder"),
                        makeUrlBookmark(3, 2, "https://skipped.example", "Skipped Child"),
                        makeUrlBookmark(4, 1, "https://sibling.example", "Sibling"));

        reader.readBookmarks(iterator);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(3, pushed.size());
        assertEquals("Root", pushed.get(0).mTitle);
        assertEquals("Throwing Folder", pushed.get(1).mTitle);
        assertEquals("Sibling", pushed.get(2).mTitle);
    }

    @Test
    public void faviconFetch_HoldsShutdownUntilAllFetched_NotifiesOnServerSuccess() {
        PartnerBookmarksReader reader = createReaderWithRealContext();
        addObserver(mFaviconObserverMock);

        List<PushedBookmark> pushed = stubAddPartnerBookmarkWithFaviconFetch();
        when(mJniMock.getNativeUrlString("https://a.example")).thenReturn("https://a.example/");

        FakeBookmarkIterator iterator =
                new FakeBookmarkIterator(
                        makeFolder(1, 0, "Root"),
                        makeUrlBookmark(2, 1, "https://a.example", "A"),
                        makeUrlBookmark(3, 1, "https://b.example", "B"));

        reader.readBookmarks(iterator);
        RobolectricUtil.runAllBackgroundAndUi();
        mBrowserCustomizationsInitCallback.getValue().run();

        assertEquals(3, pushed.size());
        verify(mJniMock)
                .partnerBookmarksCreationComplete(PartnerBookmarksReader.NULL_NATIVE_POINTER + 1);
        verify(mJniMock, never()).destroy(anyLong());
        verifyNoInteractions(mFaviconObserverMock);

        // First fetch succeeds from server: notifies onUpdateFavicon, still holds shutdown.
        pushed.get(1).mCallback.onFaviconFetched(FaviconFetchResult.SUCCESS_FROM_SERVER);
        verify(mFaviconObserverMock).onUpdateFavicon("https://a.example/");
        verify(mFaviconObserverMock, never()).onCompletedFaviconLoading();
        verify(mJniMock, never()).destroy(anyLong());

        // Second fetch succeeds from cache: completes favicon loading and shuts down once.
        pushed.get(2).mCallback.onFaviconFetched(FaviconFetchResult.SUCCESS_FROM_CACHE);
        verify(mFaviconObserverMock, times(1)).onUpdateFavicon(anyString());
        verify(mFaviconObserverMock, times(1)).onCompletedFaviconLoading();
        verify(mJniMock, times(1)).destroy(PartnerBookmarksReader.NULL_NATIVE_POINTER + 1);
    }

    @Test
    public void faviconFetch_NonServerResults_NotifyNothingAndShutDownIsIdempotent() {
        PartnerBookmarksReader reader = createReaderWithRealContext();
        addObserver(mFaviconObserverMock);

        List<PushedBookmark> pushed = stubAddPartnerBookmarkWithFaviconFetch();

        FakeBookmarkIterator iterator =
                new FakeBookmarkIterator(
                        makeFolder(1, 0, "Root"),
                        makeUrlBookmark(2, 1, "https://err.example", "Err"),
                        makeUrlBookmark(3, 1, "https://cache.example", "Cache"));

        reader.readBookmarks(iterator);
        RobolectricUtil.runAllBackgroundAndUi();
        mBrowserCustomizationsInitCallback.getValue().run();

        pushed.get(1).mCallback.onFaviconFetched(FaviconFetchResult.FAILURE_SERVER_ERROR);
        verify(mJniMock, never()).destroy(anyLong());

        pushed.get(2).mCallback.onFaviconFetched(FaviconFetchResult.FAILURE_CONNECTION_ERROR);
        verifyNoInteractions(mFaviconObserverMock);
        verify(mJniMock, times(1)).destroy(PartnerBookmarksReader.NULL_NATIVE_POINTER + 1);

        // Triggering shutdown again via onBookmarksRead() must be a no-op.
        reader.onBookmarksRead();
        verify(mJniMock, times(1)).destroy(anyLong());
    }

    @Test
    public void faviconFetch_RemovedObserver_IsNotCalled() {
        PartnerBookmarksReader reader = createReaderWithRealContext();
        addObserver(mFaviconObserverMock);
        addObserver(mRemovedFaviconObserverMock);
        PartnerBookmarksReader.removeFaviconUpdateObserver(mRemovedFaviconObserverMock);

        List<PushedBookmark> pushed = stubAddPartnerBookmarkWithFaviconFetch();
        when(mJniMock.getNativeUrlString("https://kept.example"))
                .thenReturn("https://kept.example/");

        FakeBookmarkIterator iterator =
                new FakeBookmarkIterator(
                        makeFolder(1, 0, "Root"),
                        makeUrlBookmark(2, 1, "https://kept.example", "Kept"));

        reader.readBookmarks(iterator);
        RobolectricUtil.runAllBackgroundAndUi();
        mBrowserCustomizationsInitCallback.getValue().run();

        pushed.get(1).mCallback.onFaviconFetched(FaviconFetchResult.SUCCESS_FROM_SERVER);

        verify(mFaviconObserverMock).onUpdateFavicon("https://kept.example/");
        verify(mFaviconObserverMock).onCompletedFaviconLoading();
        verifyNoInteractions(mRemovedFaviconObserverMock);
    }

    private PartnerBookmarksReader createReaderWithRealContext() {
        when(mBrowserCustomizations.isInitialized()).thenReturn(true);
        return new PartnerBookmarksReader(
                ContextUtils.getApplicationContext(),
                mBrowserCustomizations,
                PartnerBookmarksReader.NULL_NATIVE_POINTER + 1);
    }

    private void addObserver(PartnerBookmarksReader.FaviconUpdateObserver observer) {
        mAddedObservers.add(observer);
        PartnerBookmarksReader.addFaviconUpdateObserver(observer);
    }

    private static PartnerBookmark makeFolder(long id, long parentId, String title) {
        PartnerBookmark bookmark = new PartnerBookmark();
        bookmark.mId = id;
        bookmark.mParentId = parentId;
        bookmark.mIsFolder = true;
        bookmark.mTitle = title;
        return bookmark;
    }

    private static PartnerBookmark makeUrlBookmark(
            long id, long parentId, String url, String title) {
        PartnerBookmark bookmark = new PartnerBookmark();
        bookmark.mId = id;
        bookmark.mParentId = parentId;
        bookmark.mIsFolder = false;
        bookmark.mUrl = url;
        bookmark.mTitle = title;
        return bookmark;
    }

    private List<PushedBookmark> stubAddPartnerBookmark() {
        return stubAddPartnerBookmarkInternal(
                /* triggerFaviconFetchForNonFolders= */ false, /* resultOverride= */ null);
    }

    private List<PushedBookmark> stubAddPartnerBookmarkWithFaviconFetch() {
        return stubAddPartnerBookmarkInternal(
                /* triggerFaviconFetchForNonFolders= */ true, /* resultOverride= */ null);
    }

    private List<PushedBookmark> stubAddPartnerBookmarkWithOverride(
            Function<PushedBookmark, Long> resultOverride) {
        return stubAddPartnerBookmarkInternal(
                /* triggerFaviconFetchForNonFolders= */ false, resultOverride);
    }

    private List<PushedBookmark> stubAddPartnerBookmarkInternal(
            boolean triggerFaviconFetchForNonFolders,
            Function<PushedBookmark, Long> resultOverride) {
        List<PushedBookmark> pushed = new ArrayList<>();
        AtomicLong nextNativeId = new AtomicLong(100L);
        when(mJniMock.addPartnerBookmark(
                        anyLong(),
                        any(),
                        anyString(),
                        anyBoolean(),
                        anyLong(),
                        any(),
                        any(),
                        anyBoolean(),
                        anyInt(),
                        any()))
                .thenAnswer(
                        invocation -> {
                            PushedBookmark entry =
                                    new PushedBookmark(
                                            invocation.getArgument(1),
                                            invocation.getArgument(2),
                                            invocation.getArgument(3),
                                            invocation.getArgument(4),
                                            invocation.getArgument(5),
                                            invocation.getArgument(6),
                                            invocation.getArgument(9));
                            pushed.add(entry);
                            if (triggerFaviconFetchForNonFolders && !entry.mIsFolder) {
                                entry.mCallback.onFaviconFetch();
                            }
                            if (resultOverride != null) {
                                Long override = resultOverride.apply(entry);
                                if (override != null) {
                                    return override;
                                }
                            }
                            return nextNativeId.getAndIncrement();
                        });
        return pushed;
    }

    private static class PushedBookmark {
        final String mUrl;
        final String mTitle;
        final boolean mIsFolder;
        final long mParentId;
        final byte[] mFavicon;
        final byte[] mTouchicon;
        final PartnerBookmarksReader.FetchFaviconCallback mCallback;

        PushedBookmark(
                String url,
                String title,
                boolean isFolder,
                long parentId,
                byte[] favicon,
                byte[] touchicon,
                PartnerBookmarksReader.FetchFaviconCallback callback) {
            mUrl = url;
            mTitle = title;
            mIsFolder = isFolder;
            mParentId = parentId;
            mFavicon = favicon;
            mTouchicon = touchicon;
            mCallback = callback;
        }
    }

    private static class FakeBookmarkIterator implements PartnerBookmark.BookmarkIterator {
        private final List<PartnerBookmark> mItems;
        private int mIndex;
        private boolean mClosed;

        FakeBookmarkIterator(PartnerBookmark... items) {
            mItems = Arrays.asList(items);
        }

        @Override
        public boolean hasNext() {
            return mIndex < mItems.size();
        }

        @Override
        public PartnerBookmark next() {
            if (!hasNext()) {
                throw new NoSuchElementException();
            }
            return mItems.get(mIndex++);
        }

        @Override
        public void close() {
            mClosed = true;
        }

        boolean isClosed() {
            return mClosed;
        }
    }
}
