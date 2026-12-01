// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.bookmarks;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.matcher.ViewMatchers.hasDescendant;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.Matchers.startsWith;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;

import android.view.View;

import androidx.test.espresso.contrib.RecyclerViewActions;
import androidx.test.filters.MediumTest;
import androidx.test.runner.lifecycle.Stage;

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

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.bookmarks.BookmarkFolderPickerMetrics.BookmarkFolderPickerOutcome;
import org.chromium.chrome.browser.bookmarks.BookmarkManagerOpener;
import org.chromium.chrome.browser.bookmarks.BookmarkManagerOpenerImpl;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.BookmarkModelObserver;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.ReusedCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.BookmarkTestUtil;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkItem;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.url.GURL;

import java.util.List;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.TimeoutException;

/** Tests functionality in {@link BookmarkFolderPickerActivity}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@DisableIf.Device(DeviceFormFactor.AUTOMOTIVE) // crbug.com/462590301
public class BookmarkFolderPickerActivityTest {
    @Rule
    public ReusedCtaTransitTestRule<WebPageStation> mActivityTestRule =
            ChromeTransitTestRules.blankPageStartReusedActivityRule();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Captor ArgumentCaptor<BookmarkItem> mBookmarkItemCaptor;
    @Mock BookmarkModelObserver mBookmarkModelObserver;

    private BookmarkModel mBookmarkModel;
    private BookmarkId mMobileFolderId;
    private BookmarkId mLocalOrSyncableReadingListFolder;

    private final BookmarkManagerOpener mBookmarkManagerOpener = new BookmarkManagerOpenerImpl();
    private WebPageStation mBlankPage;
    private BookmarkFolderPickerActivity mActivity;

    @Before
    public void setUp() {
        boolean shouldInitialize = mActivityTestRule.getActivity() == null;
        mBlankPage = mActivityTestRule.start();

        if (shouldInitialize) {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        mBookmarkModel =
                                BookmarkModel.getForProfile(
                                        ProfileManager.getLastUsedRegularProfile());
                        mBookmarkModel.loadEmptyPartnerBookmarkShimForTesting();
                    });

            BookmarkTestUtil.waitForBookmarkModelLoaded();
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        mMobileFolderId = mBookmarkModel.getMobileFolderId();
                        mLocalOrSyncableReadingListFolder =
                                mBookmarkModel.getLocalOrSyncableReadingListFolder();
                    });
        }
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mBookmarkModel.removeObserver(mBookmarkModelObserver);
                    mBookmarkModel.removeAllUserBookmarks();
                });
    }

    @Test
    @MediumTest
    @Feature({"Bookmark"})
    public void testMoveBookmark() throws ExecutionException, TimeoutException, Exception {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Bookmarks.FolderPicker.Outcome", BookmarkFolderPickerOutcome.MOVED)
                        .build();

        BookmarkId bookmark =
                addBookmark(mMobileFolderId, 0, "bookmark", new GURL("https://google.com"));
        BookmarkId folder = addFolder(mMobileFolderId, 1, "folder");

        startFolderPickerActivity(bookmark);

        ThreadUtils.runOnUiThreadBlocking(() -> mBookmarkModel.addObserver(mBookmarkModelObserver));

        onView(withText(startsWith("Mobile bookmarks"))).perform(click());
        onView(withText(startsWith("folder"))).perform(click());
        onView(withText("Move here")).perform(click());

        BookmarkItem oldParent = getBookmarkItem(mMobileFolderId);
        BookmarkItem newParent = getBookmarkItem(folder);
        verify(mBookmarkModelObserver).bookmarkFolderViewed(mMobileFolderId);
        verify(mBookmarkModelObserver, times(2)).bookmarkFolderViewed(folder);
        verifyBookmarkMoved(oldParent, 0, newParent, 0);
        verifyNoMoreInteractions(mBookmarkModelObserver);

        CriteriaHelper.pollUiThread(() -> mActivity.isFinishing());
        histogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    @Feature({"Bookmark"})
    public void testMoveBookmarkToReadingList()
            throws ExecutionException, TimeoutException, Exception {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Bookmarks.FolderPicker.Outcome", BookmarkFolderPickerOutcome.MOVED)
                        .build();

        String title = "bookmark";
        GURL url = new GURL("https://google.com");

        BookmarkId bookmark = addBookmark(mMobileFolderId, 0, title, url);
        startFolderPickerActivity(bookmark);

        ThreadUtils.runOnUiThreadBlocking(() -> mBookmarkModel.addObserver(mBookmarkModelObserver));

        onView(withId(R.id.folder_recycler_view))
                .perform(
                        RecyclerViewActions.scrollTo(
                                hasDescendant(withText(startsWith("Reading list")))));
        onView(withText(startsWith("Reading list"))).perform(click());
        onView(withText("Move here")).perform(click());

        BookmarkItem oldParent = getBookmarkItem(mMobileFolderId);
        BookmarkItem newParent = getBookmarkItem(mLocalOrSyncableReadingListFolder);
        verify(mBookmarkModelObserver).bookmarkFolderViewed(mLocalOrSyncableReadingListFolder);
        verifyBookmarkMoved(oldParent, 0, newParent, 0);
        verifyNoMoreInteractions(mBookmarkModelObserver);

        CriteriaHelper.pollUiThread(() -> mActivity.isFinishing());
        histogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    @Feature({"Bookmark"})
    @DisableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_DIALOG)
    public void testCancelButton()
            throws ExecutionException, TimeoutException, InterruptedException {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Bookmarks.FolderPicker.Outcome",
                                BookmarkFolderPickerOutcome.CLOSED)
                        .build();

        BookmarkId bookmark =
                addBookmark(mMobileFolderId, 0, "bookmark", new GURL("https://google.com"));
        startFolderPickerActivity(bookmark);

        onView(withText("Cancel")).perform(click());

        CriteriaHelper.pollUiThread(() -> mActivity.isFinishing());
        histogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    @Feature({"Bookmark"})
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_DIALOG)
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    public void testCloseButton_Desktop()
            throws ExecutionException, TimeoutException, InterruptedException {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Bookmarks.FolderPicker.Outcome",
                                BookmarkFolderPickerOutcome.CLOSED)
                        .build();

        BookmarkId bookmark =
                addBookmark(mMobileFolderId, 0, "bookmark", new GURL("https://google.com"));
        startFolderPickerActivity(bookmark);

        onView(withText(startsWith("Mobile bookmarks"))).perform(click());

        int minTouchTargetPx =
                mActivity.getResources().getDimensionPixelSize(R.dimen.min_touch_target_size);
        View backButton = mActivity.findViewById(R.id.back_button);
        View closeButton = mActivity.findViewById(R.id.close_button);
        assertNotNull(backButton);
        assertNotNull(closeButton);
        CriteriaHelper.pollUiThread(
                () ->
                        backButton.getVisibility() == View.VISIBLE
                                && backButton.getWidth() >= minTouchTargetPx
                                && backButton.getHeight() >= minTouchTargetPx
                                && closeButton.getWidth() >= minTouchTargetPx
                                && closeButton.getHeight() >= minTouchTargetPx,
                "Header buttons should meet minimum 48dp touch target size");

        onView(withId(R.id.close_button)).perform(click());

        CriteriaHelper.pollUiThread(() -> mActivity.isFinishing());
        histogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    @Feature({"Bookmark"})
    @DisableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_DIALOG)
    public void testBackPress() throws ExecutionException {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Bookmarks.FolderPicker.Outcome",
                                BookmarkFolderPickerOutcome.DISMISSED)
                        .build();

        BookmarkId bookmark =
                addBookmark(mMobileFolderId, 0, "bookmark", new GURL("https://google.com"));
        startFolderPickerActivity(bookmark);

        onView(withText(startsWith("Mobile bookmarks"))).perform(click());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivity.getOnBackPressedDispatcher().onBackPressed();
                    assertFalse(mActivity.isFinishing());
                });

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivity.getOnBackPressedDispatcher().onBackPressed();
                });

        CriteriaHelper.pollUiThread(() -> mActivity.isFinishing());
        histogramWatcher.assertExpected();
    }

    private BookmarkItem getBookmarkItem(BookmarkId bookmarkId) throws ExecutionException {
        return ThreadUtils.runOnUiThreadBlocking(() -> mBookmarkModel.getBookmarkById(bookmarkId));
    }

    private BookmarkId addFolder(BookmarkId parent, int index, String title)
            throws ExecutionException {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> mBookmarkModel.addFolder(parent, index, title));
    }

    private BookmarkId addBookmark(BookmarkId parent, int index, String title, GURL url)
            throws ExecutionException {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> mBookmarkModel.addBookmark(parent, index, title, url));
    }

    private void startFolderPickerActivity(BookmarkId... ids) {
        mActivity =
                ApplicationTestUtils.waitForActivityWithClass(
                        BookmarkFolderPickerActivity.class,
                        Stage.RESUMED,
                        () -> {
                            mBookmarkManagerOpener.startFolderPickerActivity(
                                    mActivityTestRule.getActivity(),
                                    mActivityTestRule.getProfile(false),
                                    ids);
                        });
    }

    private void verifyBookmarkMoved(
            BookmarkItem oldParent, int oldIndex, BookmarkItem newParent, int newIndex) {
        verify(mBookmarkModelObserver)
                .bookmarkNodeMoved(
                        mBookmarkItemCaptor.capture(), eq(0), mBookmarkItemCaptor.capture(), eq(0));

        List<BookmarkItem> capturedItems = mBookmarkItemCaptor.getAllValues();
        assertEquals(oldParent.getId(), capturedItems.get(0).getId());
        assertEquals(oldParent.getTitle(), capturedItems.get(0).getTitle());
        assertEquals(newParent.getId(), capturedItems.get(1).getId());
        assertEquals(newParent.getTitle(), capturedItems.get(1).getTitle());
    }
}
