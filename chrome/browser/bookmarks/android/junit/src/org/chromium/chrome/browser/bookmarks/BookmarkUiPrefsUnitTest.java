// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.verifyNoMoreInteractions;

import android.content.Context;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.bookmarks.BookmarkUiPrefs.BookmarkRowDisplayPref;
import org.chromium.chrome.browser.bookmarks.BookmarkUiPrefs.BookmarkRowSortOrder;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.components.prefs.PrefService;

/** Unit tests for {@link BookmarkUiPrefs}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BookmarkUiPrefsUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private BookmarkUiPrefs.Observer mObserver;

    private PrefService mPrefService;
    private BookmarkUiPrefs mBookmarkUiPrefs;

    @Before
    public void setUp() {
        mPrefService = PrefService.createForTesting();
        mPrefService.setInteger(Pref.BOOKMARKS_ROW_DISPLAY, BookmarkRowDisplayPref.VISUAL);
        mPrefService.setInteger(Pref.BOOKMARKS_ROW_SORT_ORDER, BookmarkRowSortOrder.MANUAL);
        mBookmarkUiPrefs = new BookmarkUiPrefs(mPrefService);
    }

    @After
    public void tearDown() {
        mBookmarkUiPrefs.destroy();
    }

    @Test
    public void returnsStoredPref() {
        mBookmarkUiPrefs.setBookmarkRowDisplayPref(BookmarkRowDisplayPref.VISUAL);
        Assert.assertEquals(
                BookmarkRowDisplayPref.VISUAL, mBookmarkUiPrefs.getBookmarkRowDisplayPref());
        Assert.assertEquals(
                BookmarkRowDisplayPref.VISUAL, mPrefService.getInteger(Pref.BOOKMARKS_ROW_DISPLAY));

        mBookmarkUiPrefs.setBookmarkRowDisplayPref(BookmarkRowDisplayPref.COMPACT);
        Assert.assertEquals(
                BookmarkRowDisplayPref.COMPACT, mBookmarkUiPrefs.getBookmarkRowDisplayPref());
        Assert.assertEquals(
                BookmarkRowDisplayPref.COMPACT,
                mPrefService.getInteger(Pref.BOOKMARKS_ROW_DISPLAY));
    }

    @Test
    public void observesPrefsOnlyOnceObserverAdded() {
        mBookmarkUiPrefs.addObserver(mObserver);
        mPrefService.setInteger(Pref.BOOKMARKS_ROW_DISPLAY, BookmarkRowDisplayPref.COMPACT);
        verify(mObserver).onBookmarkRowDisplayPrefChanged(BookmarkRowDisplayPref.COMPACT);
        mPrefService.setInteger(Pref.BOOKMARKS_ROW_SORT_ORDER, BookmarkRowSortOrder.ALPHABETICAL);
        verify(mObserver).onBookmarkRowSortOrderChanged(BookmarkRowSortOrder.ALPHABETICAL);

        mBookmarkUiPrefs.destroy();
        mPrefService.setInteger(Pref.BOOKMARKS_ROW_DISPLAY, BookmarkRowDisplayPref.VISUAL);
        verifyNoMoreInteractions(mObserver);
    }

    @Test
    public void destroyWithoutObserver() {
        mBookmarkUiPrefs.destroy();
    }

    @Test
    public void setBookmarkRowDisplayPref() {
        mBookmarkUiPrefs.addObserver(mObserver);
        mBookmarkUiPrefs.setBookmarkRowDisplayPref(BookmarkRowDisplayPref.COMPACT);
        verify(mObserver).onBookmarkRowDisplayPrefChanged(BookmarkRowDisplayPref.COMPACT);

        reset(mObserver);
        mBookmarkUiPrefs.removeObserver(mObserver);
        mBookmarkUiPrefs.setBookmarkRowDisplayPref(BookmarkRowDisplayPref.VISUAL);
        verifyNoInteractions(mObserver);
    }

    @Test
    public void testSortOrder() {
        Assert.assertEquals(
                BookmarkRowSortOrder.MANUAL, mBookmarkUiPrefs.getBookmarkRowSortOrder());

        mBookmarkUiPrefs.addObserver(mObserver);
        mBookmarkUiPrefs.setBookmarkRowSortOrder(BookmarkRowSortOrder.ALPHABETICAL);
        verify(mObserver).onBookmarkRowSortOrderChanged(BookmarkRowSortOrder.ALPHABETICAL);
        Assert.assertEquals(
                BookmarkRowSortOrder.ALPHABETICAL, mBookmarkUiPrefs.getBookmarkRowSortOrder());

        reset(mObserver);
        mBookmarkUiPrefs.removeObserver(mObserver);
        mBookmarkUiPrefs.setBookmarkRowSortOrder(BookmarkRowSortOrder.CHRONOLOGICAL);
        verifyNoInteractions(mObserver);
        Assert.assertEquals(
                BookmarkRowSortOrder.CHRONOLOGICAL, mBookmarkUiPrefs.getBookmarkRowSortOrder());
    }

    @Test
    public void testRowDisplayPref_changesInBackground() {
        Assert.assertEquals(
                BookmarkRowDisplayPref.VISUAL, mBookmarkUiPrefs.getBookmarkRowDisplayPref());

        mBookmarkUiPrefs.addObserver(mObserver);
        mPrefService.setInteger(Pref.BOOKMARKS_ROW_DISPLAY, BookmarkRowDisplayPref.COMPACT);
        verify(mObserver).onBookmarkRowDisplayPrefChanged(BookmarkRowDisplayPref.COMPACT);
    }

    @Test
    public void testSortOrderPref_changesInBackground() {
        Assert.assertEquals(
                BookmarkRowSortOrder.MANUAL, mBookmarkUiPrefs.getBookmarkRowSortOrder());

        mBookmarkUiPrefs.addObserver(mObserver);
        mPrefService.setInteger(Pref.BOOKMARKS_ROW_SORT_ORDER, BookmarkRowSortOrder.CHRONOLOGICAL);
        verify(mObserver).onBookmarkRowSortOrderChanged(BookmarkRowSortOrder.CHRONOLOGICAL);
    }

    @Test
    public void testSortOrderAccessibilityAnnouncementText() {
        Context context = ContextUtils.getApplicationContext();
        Assert.assertEquals(
                "Sorting by oldest",
                mBookmarkUiPrefs.getSortOrderAccessibilityAnnouncementText(
                        context, BookmarkRowSortOrder.CHRONOLOGICAL));
        Assert.assertEquals(
                "Sorting by newest",
                mBookmarkUiPrefs.getSortOrderAccessibilityAnnouncementText(
                        context, BookmarkRowSortOrder.REVERSE_CHRONOLOGICAL));
        Assert.assertEquals(
                "Sorting from A to Z",
                mBookmarkUiPrefs.getSortOrderAccessibilityAnnouncementText(
                        context, BookmarkRowSortOrder.ALPHABETICAL));
        Assert.assertEquals(
                "Sorting from Z to A",
                mBookmarkUiPrefs.getSortOrderAccessibilityAnnouncementText(
                        context, BookmarkRowSortOrder.REVERSE_ALPHABETICAL));
        Assert.assertEquals(
                "Sorting by last opened",
                mBookmarkUiPrefs.getSortOrderAccessibilityAnnouncementText(
                        context, BookmarkRowSortOrder.RECENTLY_USED));
        Assert.assertEquals(
                "Sorting by manual order",
                mBookmarkUiPrefs.getSortOrderAccessibilityAnnouncementText(
                        context, BookmarkRowSortOrder.MANUAL));
    }

    @Test
    public void testViewOptionsAccessibilityAnnouncementText() {
        Context context = ContextUtils.getApplicationContext();
        Assert.assertEquals(
                "Showing visual view",
                mBookmarkUiPrefs.getViewOptionsAccessibilityAnnouncementText(
                        context, BookmarkRowDisplayPref.VISUAL));
        Assert.assertEquals(
                "Showing compact view",
                mBookmarkUiPrefs.getViewOptionsAccessibilityAnnouncementText(
                        context, BookmarkRowDisplayPref.COMPACT));
    }

    @Test
    public void testPrefsAreNotSharedBetweenPrefServices() {
        BookmarkUiPrefs otherUiPrefs = new BookmarkUiPrefs(PrefService.createForTesting());
        otherUiPrefs.setBookmarkRowSortOrder(BookmarkRowSortOrder.ALPHABETICAL);

        Assert.assertEquals(
                BookmarkRowSortOrder.ALPHABETICAL, otherUiPrefs.getBookmarkRowSortOrder());
        Assert.assertEquals(
                BookmarkRowSortOrder.MANUAL, mBookmarkUiPrefs.getBookmarkRowSortOrder());
    }
}
