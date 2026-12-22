// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import static org.chromium.ui.test.util.MockitoHelper.doCallback;

import android.app.Activity;
import android.graphics.drawable.Drawable;
import android.util.Pair;
import android.view.MenuItem;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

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
import org.mockito.quality.Strictness;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.bookmarks.BookmarkListEntry.ViewType;
import org.chromium.chrome.browser.bookmarks.BookmarkUiPrefs.BookmarkRowDisplayPref;
import org.chromium.chrome.browser.bookmarks.BookmarkUiPrefs.BookmarkRowSortOrder;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkItem;
import org.chromium.components.bookmarks.BookmarkType;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler.BackPressResult;
import org.chromium.components.commerce.core.CommerceFeatureUtils;
import org.chromium.components.commerce.core.CommerceFeatureUtilsJni;
import org.chromium.components.commerce.core.ShoppingService;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.Arrays;

/** Unit tests for {@link BookmarkFolderPickerMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures({
    ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_LAYOUT,
    ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_DIALOG
})
public class BookmarkFolderPickerMediatorUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.LENIENT);

    @Rule
    public final ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    // Initial structure:
    // Root
    //  Mobile
    //   UserFolder
    //    UserBookmark
    //   UserFolder
    private final BookmarkId mRootFolderId = new BookmarkId(/* id= */ 1, BookmarkType.NORMAL);
    private final BookmarkId mDesktopFolderId = new BookmarkId(/* id= */ 2, BookmarkType.NORMAL);
    private final BookmarkId mMobileFolderId = new BookmarkId(/* id= */ 3, BookmarkType.NORMAL);
    private final BookmarkId mOtherFolderId = new BookmarkId(/* id= */ 4, BookmarkType.NORMAL);
    private final BookmarkId mReadingListFolderId =
            new BookmarkId(/* id= */ 5, BookmarkType.READING_LIST);
    private final BookmarkId mUserFolderId = new BookmarkId(/* id= */ 6, BookmarkType.NORMAL);
    private final BookmarkId mUserBookmarkId = new BookmarkId(/* id= */ 7, BookmarkType.NORMAL);
    private final BookmarkId mUserFolderId2 = new BookmarkId(/* id= */ 8, BookmarkType.NORMAL);
    private final BookmarkId mUserBookmarkId1 = new BookmarkId(/* id= */ 9, BookmarkType.NORMAL);
    private final BookmarkId mReadingListItemId1 =
            new BookmarkId(/* id= */ 10, BookmarkType.READING_LIST);
    private final BookmarkId mReadingListItemId2 =
            new BookmarkId(/* id= */ 11, BookmarkType.READING_LIST);

    private final BookmarkItem mRootFolderItem =
            new BookmarkItem(
                    mRootFolderId, "Root", null, true, null, false, false, 0, false, 0, false);
    private final BookmarkItem mDesktopFolderItem =
            new BookmarkItem(
                    mDesktopFolderId,
                    "Bookmarks bar",
                    null,
                    true,
                    mRootFolderId,
                    true,
                    false,
                    0,
                    false,
                    0,
                    false);
    private final BookmarkItem mMobileFolderItem =
            new BookmarkItem(
                    mMobileFolderId,
                    "Mobile bookmarks",
                    null,
                    true,
                    mRootFolderId,
                    true,
                    false,
                    0,
                    false,
                    0,
                    false);
    private final BookmarkItem mOtherFolderItem =
            new BookmarkItem(
                    mOtherFolderId,
                    "Other bookmarks",
                    null,
                    true,
                    mRootFolderId,
                    true,
                    false,
                    0,
                    false,
                    0,
                    false);
    private final BookmarkItem mReadingListFolderItem =
            new BookmarkItem(
                    mReadingListFolderId,
                    "Reading List",
                    null,
                    true,
                    mRootFolderId,
                    false,
                    false,
                    0,
                    false,
                    0,
                    false);
    private final BookmarkItem mUserFolderItem =
            new BookmarkItem(
                    mUserFolderId,
                    "UserFolder",
                    null,
                    true,
                    mMobileFolderId,
                    false,
                    false,
                    0,
                    false,
                    0,
                    false);
    private final BookmarkItem mUserBookmarkItem =
            new BookmarkItem(
                    mUserBookmarkId,
                    "Bookmark",
                    JUnitTestGURLs.EXAMPLE_URL,
                    false,
                    mUserFolderId,
                    true,
                    false,
                    0,
                    false,
                    0,
                    false);
    private final BookmarkItem mUserFolderItem2 =
            new BookmarkItem(
                    mUserFolderId2,
                    "UserFolder2",
                    null,
                    true,
                    mMobileFolderId,
                    false,
                    false,
                    0,
                    false,
                    0,
                    false);
    private final BookmarkItem mUserBookmarkItem1 =
            new BookmarkItem(
                    mUserBookmarkId1,
                    "Bookmark1",
                    JUnitTestGURLs.EXAMPLE_URL,
                    false,
                    mUserFolderId,
                    true,
                    false,
                    0,
                    false,
                    0,
                    false);
    private final BookmarkItem mReadingListItem1 =
            new BookmarkItem(
                    mReadingListItemId1,
                    "Reading list item 1",
                    null,
                    true,
                    mReadingListFolderId,
                    false,
                    false,
                    0,
                    false,
                    0,
                    false);
    private final BookmarkItem mReadingListItem2 =
            new BookmarkItem(
                    mReadingListItemId2,
                    "Reading list item 2",
                    null,
                    true,
                    mReadingListFolderId,
                    false,
                    false,
                    0,
                    false,
                    0,
                    false);

    @Mock private BookmarkImageFetcher mBookmarkImageFetcher;
    @Mock private BookmarkModel mBookmarkModel;
    @Mock private Profile mProfile;
    @Mock private BookmarkModelObserver mBookmarkModelObserver;
    @Mock private Runnable mFinishRunnable;
    @Mock private BookmarkUiPrefs mBookmarkUiPrefs;
    @Mock private Tracker mTracker;
    @Mock private MenuItem mMenuItem;
    @Mock private BookmarkAddNewFolderCoordinator mAddNewFolderCoordinator;
    @Mock private CommerceFeatureUtils.Natives mCommerceFeatureUtilsJniMock;
    @Mock private ShoppingService mShoppingService;
    @Captor private ArgumentCaptor<BookmarkUiPrefs.Observer> mBookmarkUiPrefsObserverCaptor;
    @Captor private ArgumentCaptor<BookmarkModelObserver> mBookmarkModelObserverCaptor;
    private Runnable mFinishModelLoadCallback;

    private Activity mActivity;
    private BookmarkFolderPickerMediator mMediator;
    private final PropertyModel mModel = new PropertyModel(BookmarkFolderPickerProperties.ALL_KEYS);
    private final ModelList mModelList = new ModelList();

    @Before
    public void setUp() throws Exception {
        UserPrefs.setPrefServiceForTesting(mProfile, PrefService.createForTesting());
        mActivityScenarioRule.getScenario().onActivity((activity) -> mActivity = activity);

        CommerceFeatureUtilsJni.setInstanceForTesting(mCommerceFeatureUtilsJniMock);

        // Setup profile-related factories.
        TrackerFactory.setTrackerForTests(mTracker);

        // Setup BookmarkModel.
        doReturn(true).when(mBookmarkModel).isBookmarkModelLoaded();
        doReturn(true).when(mBookmarkModel).isEditBookmarksEnabled();
        doReturn(mProfile).when(mBookmarkModel).getProfile();
        doReturn(mProfile).when(mProfile).getOriginalProfile();
        doReturn(false).when(mBookmarkModel).areAccountBookmarkFoldersActive();
        doReturn(true).when(mBookmarkModel).isFolderVisible(any());
        doReturn(mRootFolderId).when(mBookmarkModel).getRootFolderId();
        doReturn(mRootFolderItem).when(mBookmarkModel).getBookmarkById(mRootFolderId);
        // Reading list folder
        doReturn(mReadingListFolderId).when(mBookmarkModel).getLocalOrSyncableReadingListFolder();
        doReturn(mReadingListFolderItem).when(mBookmarkModel).getBookmarkById(mReadingListFolderId);
        // Mobile bookmarks folder
        doReturn(mMobileFolderId).when(mBookmarkModel).getMobileFolderId();
        doReturn(mMobileFolderItem).when(mBookmarkModel).getBookmarkById(mMobileFolderId);
        doReturn(Arrays.asList(mUserFolderId, mUserFolderId2))
                .when(mBookmarkModel)
                .getChildIds(mMobileFolderId);
        doReturn(2).when(mBookmarkModel).getTotalBookmarkCount(mMobileFolderId);
        // Desktop folder.
        doReturn(mDesktopFolderId).when(mBookmarkModel).getDesktopFolderId();
        doReturn(mDesktopFolderItem).when(mBookmarkModel).getBookmarkById(mDesktopFolderId);
        doReturn(Arrays.asList()).when(mBookmarkModel).getChildIds(mDesktopFolderId);
        doReturn(0).when(mBookmarkModel).getTotalBookmarkCount(mDesktopFolderId);
        // Other folder.
        doReturn(mOtherFolderId).when(mBookmarkModel).getOtherFolderId();
        doReturn(mOtherFolderItem).when(mBookmarkModel).getBookmarkById(mOtherFolderId);
        doReturn(Arrays.asList()).when(mBookmarkModel).getChildIds(mOtherFolderId);
        doReturn(0).when(mBookmarkModel).getTotalBookmarkCount(mOtherFolderId);
        doReturn(
                        Arrays.asList(
                                mMobileFolderId,
                                mDesktopFolderId,
                                mOtherFolderId,
                                mReadingListFolderId))
                .when(mBookmarkModel)
                .getTopLevelFolderIds();
        doReturn(
                        Arrays.asList(
                                mMobileFolderId,
                                mDesktopFolderId,
                                mOtherFolderId,
                                mReadingListFolderId))
                .when(mBookmarkModel)
                .getTopLevelFolderIds(/* forceVisibleMask= */ anyInt());
        // User folders/bookmarks.
        doReturn(mUserFolderItem).when(mBookmarkModel).getBookmarkById(mUserFolderId);
        doReturn(Arrays.asList(mUserBookmarkId)).when(mBookmarkModel).getChildIds(mUserFolderId);
        doReturn(1).when(mBookmarkModel).getTotalBookmarkCount(mUserFolderId);
        doReturn(mUserFolderItem2).when(mBookmarkModel).getBookmarkById(mUserFolderId2);
        doReturn(Arrays.asList()).when(mBookmarkModel).getChildIds(mUserFolderId2);
        doReturn(0).when(mBookmarkModel).getTotalBookmarkCount(mUserFolderId2);
        doReturn(mUserBookmarkItem).when(mBookmarkModel).getBookmarkById(mUserBookmarkId);
        doReturn(mUserBookmarkItem1).when(mBookmarkModel).getBookmarkById(mUserBookmarkId1);
        doReturn(mReadingListItem1).when(mBookmarkModel).getBookmarkById(mReadingListItemId1);
        doReturn(mReadingListItem2).when(mBookmarkModel).getBookmarkById(mReadingListItemId2);
        doReturn(true).when(mBookmarkModel).doesBookmarkExist(any());
        doCallback((Runnable runnable) -> mFinishModelLoadCallback = runnable)
                .when(mBookmarkModel)
                .finishLoadingBookmarkModel(any());

        // Setup menu.
        doReturn(mMenuItem).when(mMenuItem).setIcon(any());
        doReturn(mMenuItem).when(mMenuItem).setShowAsActionFlags(anyInt());

        // Setup BookmarkImageFetcher.
        doCallback(
                        /* index= */ 1,
                        (Callback<Pair<Drawable, Drawable>> callback) ->
                                callback.onResult(new Pair<>(null, null)))
                .when(mBookmarkImageFetcher)
                .fetchFirstTwoImagesForFolder(any(), anyInt(), any());

        // Setup BookmarkUiPrefs
        doReturn(BookmarkRowDisplayPref.COMPACT).when(mBookmarkUiPrefs).getBookmarkRowDisplayPref();
        doReturn(BookmarkRowSortOrder.MANUAL).when(mBookmarkUiPrefs).getBookmarkRowSortOrder();

        remakeMediator(
                BookmarkUtils.isDesktopBookmarksDialogEnabled(),
                /* restoredFolderId= */ null,
                mBookmarkModel,
                mUserBookmarkId);
        mFinishModelLoadCallback.run();
    }

    @After
    public void tearDown() {
        DeviceInfo.resetIsDesktopForTesting();
    }

    private void remakeMediator(
            boolean isDesktopDialog,
            @Nullable BookmarkId restoredFolderId,
            BookmarkModel bookmarkModel,
            BookmarkId... bookmarkIds) {
        if (mMediator != null) {
            mMediator.destroy();
        }
        ImprovedBookmarkRowCoordinator rowCoordinator =
                new ImprovedBookmarkRowCoordinator(
                        mActivity,
                        mBookmarkImageFetcher,
                        bookmarkModel,
                        mBookmarkUiPrefs,
                        mShoppingService);
        mMediator =
                new BookmarkFolderPickerMediator(
                        mActivity,
                        bookmarkModel,
                        Arrays.asList(bookmarkIds),
                        mFinishRunnable,
                        mBookmarkUiPrefs,
                        mModel,
                        mModelList,
                        mAddNewFolderCoordinator,
                        rowCoordinator,
                        mShoppingService,
                        /* isFromBookmarkDialog= */ false,
                        isDesktopDialog,
                        restoredFolderId);
    }

    @Test
    public void testModelNotYetReady() {
        // Regression test for crbug.com/439882814
        remakeMediator(
                BookmarkUtils.isDesktopBookmarksDialogEnabled(),
                /* restoredFolderId= */ null,
                mBookmarkModel,
                mUserFolderId);
        // Do not call finishLoadingBookmarkModel().
        mMediator.updateToolbarButtons();
        assertFalse(mModel.get(BookmarkFolderPickerProperties.ADD_NEW_FOLDER_BUTTON_ENABLED));
        mModel.get(BookmarkFolderPickerProperties.NEW_FOLDER_CLICK_LISTENER).run();
        verify(mAddNewFolderCoordinator, never()).show(any());
    }

    @Test
    public void testMoveFolder() {
        remakeMediator(
                BookmarkUtils.isDesktopBookmarksDialogEnabled(),
                /* restoredFolderId= */ null,
                mBookmarkModel,
                mUserFolderId);
        mMediator.populateFoldersForParentId(mMobileFolderId);

        // Check that the UserFolder isn't a row since it should be filtered out because it's the
        // same as the bookmark being moved.
        for (ListItem item : mModelList) {
            assertNotEquals(mUserFolderId, item.model.get(BookmarkManagerProperties.BOOKMARK_ID));
        }
    }

    @Test
    public void testMove() {
        mMediator.populateFoldersForParentId(mMobileFolderId);
        assertEquals(2, mModelList.size());

        PropertyModel model = mModelList.get(0).model;
        assertNotNull(model.get(ImprovedBookmarkRowProperties.ROW_CLICK_LISTENER));
        assertNotNull(model.get(ImprovedBookmarkRowProperties.ROW_LONG_CLICK_LISTENER));

        assertEquals(
                mMobileFolderItem.getTitle(),
                mModel.get(BookmarkFolderPickerProperties.TOOLBAR_TITLE));
        // First simulate a long click to verify it does nothing.
        var _ = model.get(ImprovedBookmarkRowProperties.ROW_LONG_CLICK_LISTENER).getAsBoolean();
        assertEquals(
                mMobileFolderItem.getTitle(),
                mModel.get(BookmarkFolderPickerProperties.TOOLBAR_TITLE));

        model.get(ImprovedBookmarkRowProperties.ROW_CLICK_LISTENER).run();
        mModel.get(BookmarkFolderPickerProperties.MOVE_CLICK_LISTENER).run();
        verify(mFinishRunnable).run();
        verify(mBookmarkModel).moveBookmarks(Arrays.asList(mUserBookmarkId), mUserFolderId);
        assertEquals(mUserFolderId, BookmarkUtils.getLastUsedParent(mProfile));
    }

    @Test
    public void testCancel() {
        mModel.get(BookmarkFolderPickerProperties.CANCEL_CLICK_LISTENER).run();
        verify(mFinishRunnable).run();
    }

    @Test
    public void testInitialParent_skipsNonFolder() {
        assertEquals(2, mModelList.size());
        assertEquals("Mobile bookmarks", mModel.get(BookmarkFolderPickerProperties.TOOLBAR_TITLE));
        assertTrue(mModel.get(BookmarkFolderPickerProperties.MOVE_BUTTON_ENABLED));
        assertEquals(
                "UserFolder (1)", mModelList.get(0).model.get(ImprovedBookmarkRowProperties.TITLE));
        assertEquals(
                "UserFolder2 (0)",
                mModelList.get(1).model.get(ImprovedBookmarkRowProperties.TITLE));
    }

    @Test
    public void testParentWithDifferentFolders() {
        mMediator.populateFoldersForParentId(mMobileFolderId);
        assertEquals(2, mModelList.size());
        assertEquals(
                mMobileFolderItem.getTitle(),
                mModel.get(BookmarkFolderPickerProperties.TOOLBAR_TITLE));
        assertTrue(mModel.get(BookmarkFolderPickerProperties.MOVE_BUTTON_ENABLED));
    }

    @Test
    public void testRestoredFolder() {
        remakeMediator(
                BookmarkUtils.isDesktopBookmarksDialogEnabled(),
                /* restoredFolderId= */ mUserFolderId,
                mBookmarkModel,
                mUserBookmarkId);
        mFinishModelLoadCallback.run();

        assertEquals(mUserFolderId, mMediator.getCurrentFolderId());
        assertEquals("UserFolder", mModel.get(BookmarkFolderPickerProperties.TOOLBAR_TITLE));
    }

    @Test
    public void testRestoredFolder_missing_showsDefault() {
        BookmarkId missingId = new BookmarkId(/* id= */ 999, BookmarkType.NORMAL);
        doReturn(null).when(mBookmarkModel).getBookmarkById(missingId);
        remakeMediator(
                BookmarkUtils.isDesktopBookmarksDialogEnabled(),
                /* restoredFolderId= */ missingId,
                mBookmarkModel,
                mUserBookmarkId);
        mFinishModelLoadCallback.run();

        assertEquals(mMobileFolderId, mMediator.getCurrentFolderId());
    }

    @Test
    public void testRestoredFolder_notAFolder_showsDefault() {
        remakeMediator(
                BookmarkUtils.isDesktopBookmarksDialogEnabled(),
                /* restoredFolderId= */ mUserBookmarkId1,
                mBookmarkModel,
                mUserBookmarkId);
        mFinishModelLoadCallback.run();

        assertEquals(mMobileFolderId, mMediator.getCurrentFolderId());
    }

    @Test
    public void testOptionsItemSelected_BackPressed() {
        assertTrue(mMediator.optionsItemSelected(android.R.id.home));
        assertEquals("Move to…", mModel.get(BookmarkFolderPickerProperties.TOOLBAR_TITLE));
        BookmarkModelListTestUtil.verifyModelListHasBookmarkIds(
                mModelList,
                mMobileFolderId,
                mDesktopFolderId,
                mOtherFolderId,
                mReadingListFolderId);
        assertEquals(
                "Mobile bookmarks (2)",
                mModelList.get(0).model.get(ImprovedBookmarkRowProperties.TITLE));
        assertEquals(
                "Bookmarks bar (0)",
                mModelList.get(1).model.get(ImprovedBookmarkRowProperties.TITLE));
        assertEquals(
                "Other bookmarks (0)",
                mModelList.get(2).model.get(ImprovedBookmarkRowProperties.TITLE));
        assertEquals(
                "Reading List (0)",
                mModelList.get(3).model.get(ImprovedBookmarkRowProperties.TITLE));
        assertFalse(mMediator.optionsItemSelected(android.R.id.home));
    }

    @Test
    public void testOptionsItemSelected_AddNewFolder() {
        var userActionTester = new UserActionTester();
        mMediator.optionsItemSelected(R.id.create_new_folder_menu_id);
        verify(mAddNewFolderCoordinator).show(any());
        assertTrue(
                userActionTester
                        .getActions()
                        .contains("BookmarkFolderPicker.CreateNewFolderOpened"));
        userActionTester.tearDown();
    }

    @Test
    public void testOptionsItemSelected_Close() {
        mMediator.optionsItemSelected(R.id.close_menu_id);
        verify(mFinishRunnable).run();
    }

    @Test
    public void testNewFolderButtonClicked() {
        var userActionTester = new UserActionTester();
        mModel.get(BookmarkFolderPickerProperties.NEW_FOLDER_CLICK_LISTENER).run();
        verify(mAddNewFolderCoordinator).show(mMobileFolderId);
        assertTrue(
                userActionTester
                        .getActions()
                        .contains("BookmarkFolderPicker.CreateNewFolderOpened"));
        userActionTester.tearDown();
    }

    @Test
    public void testBackPressStateSupplier() {
        // Initially populated at mMobileFolderId (not root), so back press is handled.
        assertTrue(mMediator.getHandleBackPressChangedSupplier().get());

        // When navigating to root folder, back press is no longer handled by mediator.
        mMediator.populateFoldersForParentId(mRootFolderId);
        assertFalse(mMediator.getHandleBackPressChangedSupplier().get());

        // Navigating back into a subfolder re-enables back press handling.
        mMediator.populateFoldersForParentId(mMobileFolderId);
        assertTrue(mMediator.getHandleBackPressChangedSupplier().get());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_DIALOG)
    public void testCoordinatorBackPressStateSupplier() {
        ImprovedBookmarkRowCoordinator rowCoordinator =
                new ImprovedBookmarkRowCoordinator(
                        mActivity,
                        mBookmarkImageFetcher,
                        mBookmarkModel,
                        mBookmarkUiPrefs,
                        mShoppingService);
        BookmarkFolderPickerCoordinator coordinator =
                new BookmarkFolderPickerCoordinator(
                        mActivity,
                        mBookmarkModel,
                        Arrays.asList(mUserBookmarkId),
                        mFinishRunnable,
                        mAddNewFolderCoordinator,
                        mBookmarkUiPrefs,
                        rowCoordinator,
                        mShoppingService,
                        /* isFromBookmarkDialog= */ false,
                        /* isDesktopDialog= */ BookmarkUtils.isDesktopBookmarksDialogEnabled(),
                        /* restoredFolderId= */ null);
        mFinishModelLoadCallback.run();

        // Initially populated at mMobileFolderId (not root), so back press is handled.
        assertTrue(coordinator.getHandleBackPressChangedSupplier().get());

        // Pressing back navigates to mRootFolderId and disables the supplier so the activity
        // root callback can handle subsequent back presses.
        assertEquals(BackPressResult.SUCCESS, coordinator.handleBackPress());
        assertFalse(coordinator.getHandleBackPressChangedSupplier().get());
        assertEquals(BackPressResult.FAILURE, coordinator.handleBackPress());

        coordinator.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_LAYOUT)
    public void testDesktopBookmarksLayout_UsesCompactRows() {
        DeviceInfo.setIsDesktopForTesting(true);
        mMediator.populateFoldersForParentId(mMobileFolderId);
        assertEquals(2, mModelList.size());
        assertEquals(ViewType.IMPROVED_BOOKMARK_COMPACT, mModelList.get(0).type);
        assertEquals(ViewType.IMPROVED_BOOKMARK_COMPACT, mModelList.get(1).type);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_DIALOG)
    public void testDesktopBookmarksDialog_NavigationIconVisibility_NotFromBookmarkDialog() {
        DeviceInfo.setIsDesktopForTesting(true);
        remakeMediator(
                BookmarkUtils.isDesktopBookmarksDialogEnabled(),
                /* restoredFolderId= */ null,
                mBookmarkModel,
                mUserBookmarkId);

        // At root folder when not from a parent dialog, navigation icon should not be visible.
        mMediator.populateFoldersForParentId(mRootFolderId);
        assertFalse(mModel.get(BookmarkFolderPickerProperties.NAVIGATION_ICON_VISIBLE));

        // In a top-level folder (like Mobile or Bookmark Bar), navigation icon should be visible.
        mMediator.populateFoldersForParentId(mMobileFolderId);
        assertTrue(mModel.get(BookmarkFolderPickerProperties.NAVIGATION_ICON_VISIBLE));

        // In the original parent folder of the bookmark, navigation icon should also be visible.
        mMediator.populateFoldersForParentId(mUserFolderId);
        assertTrue(mModel.get(BookmarkFolderPickerProperties.NAVIGATION_ICON_VISIBLE));

        // Pressing back from the original parent folder navigates up to its parent.
        mMediator.onBackPressed();
        assertTrue(mModel.get(BookmarkFolderPickerProperties.NAVIGATION_ICON_VISIBLE));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_DIALOG)
    public void testDesktopBookmarksDialog_NavigationIconVisibility_FromBookmarkDialog() {
        DeviceInfo.setIsDesktopForTesting(true);
        if (mMediator != null) {
            mMediator.destroy();
        }
        ImprovedBookmarkRowCoordinator rowCoordinator =
                new ImprovedBookmarkRowCoordinator(
                        mActivity,
                        mBookmarkImageFetcher,
                        mBookmarkModel,
                        mBookmarkUiPrefs,
                        mShoppingService);
        mMediator =
                new BookmarkFolderPickerMediator(
                        mActivity,
                        mBookmarkModel,
                        Arrays.asList(mUserBookmarkId),
                        mFinishRunnable,
                        mBookmarkUiPrefs,
                        mModel,
                        mModelList,
                        mAddNewFolderCoordinator,
                        rowCoordinator,
                        mShoppingService,
                        /* isFromBookmarkDialog= */ true,
                        /* isDesktopDialog= */ BookmarkUtils.isDesktopBookmarksDialogEnabled(),
                        /* restoredFolderId= */ null);

        // At root folder when from another dialog, navigation icon should be visible to allow
        // returning, but back press is not handled by mediator so it falls back to the activity.
        mMediator.populateFoldersForParentId(mRootFolderId);
        assertTrue(mModel.get(BookmarkFolderPickerProperties.NAVIGATION_ICON_VISIBLE));
        assertFalse(mMediator.getHandleBackPressChangedSupplier().get());

        // In a subfolder, navigation icon should also be visible and back press handled.
        mMediator.populateFoldersForParentId(mMobileFolderId);
        assertTrue(mModel.get(BookmarkFolderPickerProperties.NAVIGATION_ICON_VISIBLE));
        assertTrue(mMediator.getHandleBackPressChangedSupplier().get());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_DIALOG)
    public void testNotDesktopDialog_flagEnabled_usesFullScreenTitle() {
        // E.g. a folded foldable: the activity passes isDesktopDialog=false despite the flag.
        remakeMediator(
                /* isDesktopDialog= */ false,
                /* restoredFolderId= */ null,
                mBookmarkModel,
                mUserBookmarkId);
        mMediator.populateFoldersForParentId(mRootFolderId);
        assertEquals(
                mActivity.getString(R.string.folder_picker_root),
                mModel.get(BookmarkFolderPickerProperties.TOOLBAR_TITLE));
    }

    @Test
    public void testOnBookmarkRowDisplayPrefChanged() {
        mMediator.populateFoldersForParentId(mMobileFolderId);
        assertEquals(2, mModelList.size());

        mModelList.clear();
        assertEquals(0, mModelList.size());

        verify(mBookmarkUiPrefs).addObserver(mBookmarkUiPrefsObserverCaptor.capture());
        mBookmarkUiPrefsObserverCaptor
                .getValue()
                .onBookmarkRowDisplayPrefChanged(BookmarkRowDisplayPref.VISUAL);
        assertEquals(2, mModelList.size());
    }

    @Test
    public void testMoveMultiple_sharedParent() {
        remakeMediator(
                BookmarkUtils.isDesktopBookmarksDialogEnabled(),
                /* restoredFolderId= */ null,
                mBookmarkModel,
                mUserBookmarkId,
                mUserBookmarkId1);
        mFinishModelLoadCallback.run();
        assertEquals("Mobile bookmarks", mModel.get(BookmarkFolderPickerProperties.TOOLBAR_TITLE));
        assertTrue(mModel.get(BookmarkFolderPickerProperties.MOVE_BUTTON_ENABLED));
    }

    @Test
    public void testMoveMultiple_noSharedParent() {
        remakeMediator(
                BookmarkUtils.isDesktopBookmarksDialogEnabled(),
                /* restoredFolderId= */ null,
                mBookmarkModel,
                mUserFolderId,
                mUserBookmarkId1);
        mFinishModelLoadCallback.run();
        assertEquals("Move to…", mModel.get(BookmarkFolderPickerProperties.TOOLBAR_TITLE));
        assertFalse(mModel.get(BookmarkFolderPickerProperties.MOVE_BUTTON_ENABLED));
    }

    @Test
    public void testMoveMultiple_readingList() {
        remakeMediator(
                BookmarkUtils.isDesktopBookmarksDialogEnabled(),
                /* restoredFolderId= */ null,
                mBookmarkModel,
                mReadingListItemId1,
                mReadingListItemId2);
        mFinishModelLoadCallback.run();
        assertEquals("Move to…", mModel.get(BookmarkFolderPickerProperties.TOOLBAR_TITLE));
        assertFalse(mModel.get(BookmarkFolderPickerProperties.MOVE_BUTTON_ENABLED));
    }

    @Test
    public void testMoveMultiple_coalescesRefreshIntoOnePost() {
        BookmarkModel bookmarkModel = FakeBookmarkModel.createModel();
        BookmarkId id1 =
                bookmarkModel.addBookmark(
                        bookmarkModel.getMobileFolderId(),
                        /* index= */ 0,
                        "title1",
                        new GURL("https://google.com"));
        BookmarkId id2 =
                bookmarkModel.addBookmark(
                        bookmarkModel.getMobileFolderId(),
                        /* index= */ 1,
                        "title2",
                        new GURL("https://google.com"));
        BookmarkId targetFolderId =
                bookmarkModel.addFolder(
                        bookmarkModel.getMobileFolderId(), /* index= */ 2, "targetFolder");
        remakeMediator(
                BookmarkUtils.isDesktopBookmarksDialogEnabled(),
                /* restoredFolderId= */ null,
                bookmarkModel,
                id1,
                id2);

        bookmarkModel.addObserver(mBookmarkModelObserver);
        mMediator.populateFoldersForParentId(targetFolderId);
        verify(mBookmarkModelObserver).bookmarkFolderViewed(targetFolderId);
        clearInvocations(mBookmarkModelObserver);

        mModel.get(BookmarkFolderPickerProperties.MOVE_CLICK_LISTENER).run();
        verify(mFinishRunnable).run();
        // Moving two bookmarks fires two model-changed notifications. bookmarkFolderViewed is the
        // observable side effect of populateFoldersForParentId, i.e. the proxy for "rebuilt";
        // nothing is rebuilt synchronously.
        verify(mBookmarkModelObserver, never()).bookmarkFolderViewed(targetFolderId);

        ShadowLooper.idleMainLooper();
        verify(mBookmarkModelObserver, times(1)).bookmarkFolderViewed(targetFolderId);
    }

    @Test
    public void testDestroy_cancelsPendingRefresh() {
        BookmarkModel bookmarkModel = FakeBookmarkModel.createModel();
        BookmarkId movedId =
                bookmarkModel.addBookmark(
                        bookmarkModel.getMobileFolderId(),
                        /* index= */ 0,
                        "title",
                        new GURL("https://google.com"));
        remakeMediator(
                BookmarkUtils.isDesktopBookmarksDialogEnabled(),
                /* restoredFolderId= */ null,
                bookmarkModel,
                movedId);
        bookmarkModel.addObserver(mBookmarkModelObserver);
        clearInvocations(mBookmarkModelObserver);

        bookmarkModel.addFolder(bookmarkModel.getMobileFolderId(), /* index= */ 0, "folder");
        mMediator.destroy();

        ShadowLooper.idleMainLooper();
        verify(mBookmarkModelObserver, never()).bookmarkFolderViewed(any());
        verify(mFinishRunnable, never()).run();
    }

    @Test
    public void testBookmarkRemoved_finishesAfterPostedRefresh() {
        BookmarkModel bookmarkModel = FakeBookmarkModel.createModel();
        BookmarkId movedId =
                bookmarkModel.addBookmark(
                        bookmarkModel.getMobileFolderId(),
                        /* index= */ 0,
                        "title",
                        new GURL("https://google.com"));
        remakeMediator(
                BookmarkUtils.isDesktopBookmarksDialogEnabled(),
                /* restoredFolderId= */ null,
                bookmarkModel,
                movedId);

        bookmarkModel.deleteBookmark(movedId);
        verify(mFinishRunnable, never()).run();

        ShadowLooper.idleMainLooper();
        verify(mFinishRunnable).run();
    }

    @Test
    public void testRootFolders() {
        BookmarkModel bookmarkModel = FakeBookmarkModel.createModel();
        BookmarkId id =
                bookmarkModel.addBookmark(
                        bookmarkModel.getMobileFolderId(),
                        0,
                        "title",
                        new GURL("https://google.com"));
        remakeMediator(
                BookmarkUtils.isDesktopBookmarksDialogEnabled(),
                /* restoredFolderId= */ null,
                bookmarkModel,
                id);

        mMediator.populateFoldersForParentId(bookmarkModel.getRootFolderId());
        assertEquals("Move to…", mModel.get(BookmarkFolderPickerProperties.TOOLBAR_TITLE));
        BookmarkModelListTestUtil.verifyModelListHasViewTypes(
                mModelList,
                ViewType.IMPROVED_BOOKMARK_COMPACT,
                ViewType.IMPROVED_BOOKMARK_COMPACT,
                ViewType.IMPROVED_BOOKMARK_COMPACT,
                ViewType.IMPROVED_BOOKMARK_COMPACT);
    }

    @Test
    public void testRootFolders_withAccount() {
        FakeBookmarkModel bookmarkModel = FakeBookmarkModel.createModel();
        bookmarkModel.setAreAccountBookmarkFoldersActive(true);
        BookmarkId id =
                bookmarkModel.addBookmark(
                        bookmarkModel.getMobileFolderId(),
                        0,
                        "title",
                        new GURL("https://google.com"));
        remakeMediator(
                BookmarkUtils.isDesktopBookmarksDialogEnabled(),
                /* restoredFolderId= */ null,
                bookmarkModel,
                id);

        mMediator.populateFoldersForParentId(bookmarkModel.getRootFolderId());
        assertEquals("Move to…", mModel.get(BookmarkFolderPickerProperties.TOOLBAR_TITLE));
        BookmarkModelListTestUtil.verifyModelListHasViewTypes(
                mModelList,
                ViewType.SECTION_HEADER,
                ViewType.IMPROVED_BOOKMARK_COMPACT,
                ViewType.IMPROVED_BOOKMARK_COMPACT,
                ViewType.IMPROVED_BOOKMARK_COMPACT,
                ViewType.IMPROVED_BOOKMARK_COMPACT,
                ViewType.SECTION_HEADER,
                ViewType.IMPROVED_BOOKMARK_COMPACT,
                ViewType.IMPROVED_BOOKMARK_COMPACT,
                ViewType.IMPROVED_BOOKMARK_COMPACT,
                ViewType.IMPROVED_BOOKMARK_COMPACT);
        BookmarkModelListTestUtil.verifyModelListHasBookmarkIds(
                mModelList,
                null,
                bookmarkModel.getAccountOtherFolderId(),
                bookmarkModel.getAccountDesktopFolderId(),
                bookmarkModel.getAccountMobileFolderId(),
                bookmarkModel.getAccountReadingListFolder(),
                null,
                bookmarkModel.getOtherFolderId(),
                bookmarkModel.getDesktopFolderId(),
                bookmarkModel.getMobileFolderId(),
                bookmarkModel.getLocalOrSyncableReadingListFolder());
    }

    @Test
    public void testRefresh_deletedCurrentParent_fallsBackToRoot() {
        mMediator.populateFoldersForParentId(mUserFolderId2);
        assertEquals(mUserFolderId2, mMediator.getCurrentFolderId());

        verify(mBookmarkModel).addObserver(mBookmarkModelObserverCaptor.capture());
        doReturn(true).when(mBookmarkModel).doAllBookmarksExist(any());
        doReturn(/* toBeReturned= */ null).when(mBookmarkModel).getBookmarkById(mUserFolderId2);
        mBookmarkModelObserverCaptor.getValue().bookmarkModelChanged();
        ShadowLooper.idleMainLooper();
        assertEquals(mRootFolderId, mMediator.getCurrentFolderId());
        assertFalse(mModel.get(BookmarkFolderPickerProperties.ADD_NEW_FOLDER_BUTTON_ENABLED));
        var userActionTester = new UserActionTester();
        try {
            mModel.get(BookmarkFolderPickerProperties.NEW_FOLDER_CLICK_LISTENER).run();
            verify(mAddNewFolderCoordinator, never()).show(any());
            assertFalse(
                    userActionTester
                            .getActions()
                            .contains("BookmarkFolderPicker.CreateNewFolderOpened"));
        } finally {
            userActionTester.tearDown();
        }
    }
}
