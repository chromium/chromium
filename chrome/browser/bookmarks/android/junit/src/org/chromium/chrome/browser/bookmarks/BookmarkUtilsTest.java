// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.res.Resources;
import android.os.Build;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.PopupWindow;
import android.widget.TextView;

import androidx.annotation.IdRes;
import androidx.annotation.StringRes;
import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.bookmarks.BookmarkUiPrefs.BookmarkRowDisplayPref;
import org.chromium.chrome.browser.commerce.PriceTrackingUtils;
import org.chromium.chrome.browser.commerce.PriceTrackingUtilsJni;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactory;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactoryJni;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.page_image_service.ImageServiceBridge;
import org.chromium.chrome.browser.page_image_service.ImageServiceBridgeJni;
import org.chromium.chrome.browser.price_tracking.PriceDropNotificationManager;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.favicon.FaviconHelperJni;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkItem;
import org.chromium.components.bookmarks.BookmarkType;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.commerce.core.CommerceFeatureUtils;
import org.chromium.components.commerce.core.CommerceFeatureUtilsJni;
import org.chromium.components.commerce.core.ShoppingService;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.profile_metrics.BrowserProfileType;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.display.DisplayUtil;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.Collections;
import java.util.List;

/** Unit tests for {@link BookmarkUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures({
    ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_LAYOUT,
    ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_POPUP,
    ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_DIALOG
})
public class BookmarkUtilsTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private SnackbarManager mSnackbarManager;
    @Mock private Tracker mTracker;
    @Mock private FaviconHelperJni mFaviconHelperJni;
    @Mock private ImageServiceBridge.Natives mImageServiceBridgeJni;
    @Mock private Profile mProfile;
    @Mock private Profile mOriginalProfile;
    @Mock private Tab mTab;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private Callback<List<@Nullable BookmarkId>> mBookmarkIdListCallback;
    @Captor private ArgumentCaptor<List<@Nullable BookmarkId>> mBookmarkIdListCaptor;
    @Mock private CommerceFeatureUtils.Natives mCommerceFeatureUtilsJniMock;
    @Mock private ShoppingServiceFactory.Natives mShoppingServiceFactoryJniMock;
    @Mock private ShoppingService mShoppingService;
    @Mock private IdentityServicesProvider mIdentityServicesProvider;
    @Mock private IdentityManager mIdentityManager;
    @Mock private BookmarkManagerOpener mBookmarkManagerOpener;
    @Mock private PriceDropNotificationManager mPriceDropNotificationManager;
    @Mock private BookmarkModel mTabBookmarkModel;
    @Mock private BookmarkModel mMockBookmarkModel;
    @Mock private PriceTrackingUtils.Natives mPriceTrackingUtilsJni;

    private Activity mActivity;
    private FakeBookmarkModel mBookmarkModel;

    @Before
    public void setup() {
        UserPrefs.setPrefServiceForTesting(mOriginalProfile, PrefService.createForTesting());
        mBookmarkModel = FakeBookmarkModel.createModel();

        TrackerFactory.setTrackerForTests(mTracker);
        ShoppingServiceFactory.setShoppingServiceForTesting(mShoppingService);
        IdentityServicesProvider.setInstanceForTests(mIdentityServicesProvider);

        FaviconHelperJni.setInstanceForTesting(mFaviconHelperJni);
        ImageServiceBridgeJni.setInstanceForTesting(mImageServiceBridgeJni);
        CommerceFeatureUtilsJni.setInstanceForTesting(mCommerceFeatureUtilsJniMock);
        ShoppingServiceFactoryJni.setInstanceForTesting(mShoppingServiceFactoryJniMock);
        PriceTrackingUtilsJni.setInstanceForTesting(mPriceTrackingUtilsJni);
        doReturn(1L).when(mFaviconHelperJni).init();
        doReturn(mShoppingService).when(mShoppingServiceFactoryJniMock).getForProfile(any());
        doReturn(mIdentityManager).when(mIdentityServicesProvider).getIdentityManager(any());
        doReturn(TestAccounts.ACCOUNT1).when(mIdentityManager).getPrimaryAccountInfo();
        doReturn(mProfile).when(mTab).getProfile();
        doReturn(false).when(mProfile).isOffTheRecord();
        doReturn(mOriginalProfile).when(mProfile).getOriginalProfile();

        mActivityScenarioRule.getScenario().onActivity(this::onActivity);
    }

    private void onActivity(Activity activity) {
        mActivity = activity;
    }

    @Test
    public void testAddToReadingList() {
        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecords("Bookmarks.AddBookmarkType", BookmarkType.READING_LIST)
                        .expectIntRecords(
                                "Bookmarks.AddedPerProfileType", BrowserProfileType.REGULAR)
                        .build();

        BookmarkModel bookmarkModel = FakeBookmarkModel.createModel();
        BookmarkUtils.addToReadingList(
                mActivity,
                bookmarkModel,
                "Test title",
                new GURL("https://test.com"),
                mSnackbarManager,
                mProfile,
                mBottomSheetController,
                mBookmarkManagerOpener,
                mPriceDropNotificationManager);
        // Normally, a snackbar is shown.
        verify(mSnackbarManager).showSnackbar(any());
        verify(mTracker).notifyEvent(EventConstants.READ_LATER_ARTICLE_SAVED);

        histograms.assertExpected();
    }

    @Test
    public void testAddToReadingList_withAccountBookmarks() {
        mBookmarkModel.setAreAccountBookmarkFoldersActive(true);
        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecords("Bookmarks.AddBookmarkType", BookmarkType.READING_LIST)
                        .expectIntRecords(
                                "Bookmarks.AddedPerProfileType", BrowserProfileType.REGULAR)
                        .build();

        BookmarkUtils.addToReadingList(
                mActivity,
                mBookmarkModel,
                "Test title",
                new GURL("https://test.com"),
                mSnackbarManager,
                mProfile,
                mBottomSheetController,
                mBookmarkManagerOpener,
                mPriceDropNotificationManager);
        // When account bookmarks are enabled, reading list saves use the regular save flow.
        verify(mBottomSheetController).requestShowContent(any(), anyBoolean());
        verify(mTracker).notifyEvent(EventConstants.READ_LATER_ARTICLE_SAVED);

        histograms.assertExpected();
    }

    @Test
    public void testAddOrEditBookmark() {
        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecords("Bookmarks.AddBookmarkType", BookmarkType.NORMAL)
                        .expectIntRecords(
                                "Bookmarks.AddedPerProfileType", BrowserProfileType.REGULAR)
                        .build();

        doReturn("test title").when(mTab).getTitle();
        doReturn(new GURL("https://test.com")).when(mTab).getOriginalUrl();
        BookmarkUtils.addOrEditBookmark(
                Collections.singletonList(null),
                mBookmarkModel,
                Collections.singletonList(mTab),
                /* snackbarManager= */ null,
                mBottomSheetController,
                mActivity,
                BookmarkType.NORMAL,
                mBookmarkIdListCallback,
                /* fromExplicitTrackUi= */ false,
                mBookmarkManagerOpener,
                mPriceDropNotificationManager,
                /* isBookmarkBarVisible= */ false,
                /* anchorView= */ null);

        histograms.assertExpected();
    }

    @Test
    public void testAddOrEditMultipleBookmarks() {
        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Bookmarks.AddBookmarkType",
                                BookmarkType.NORMAL,
                                BookmarkType.NORMAL)
                        .expectIntRecords(
                                "Bookmarks.AddedPerProfileType",
                                BrowserProfileType.REGULAR,
                                BrowserProfileType.REGULAR)
                        .build();
        Tab tab1 = mock(Tab.class);
        doReturn(mProfile).when(tab1).getProfile();
        doReturn(true).when(tab1).isInitialized();
        doReturn(false).when(tab1).isClosing();
        doReturn("Title 1").when(tab1).getTitle();
        doReturn(new GURL("https://test1.com")).when(tab1).getOriginalUrl();
        Tab tab2 = mock(Tab.class);
        doReturn(mProfile).when(tab2).getProfile();
        doReturn(true).when(tab2).isInitialized();
        doReturn(false).when(tab2).isClosing();
        doReturn("Title 2").when(tab2).getTitle();
        doReturn(new GURL("https://test2.com")).when(tab2).getOriginalUrl();
        List<Tab> tabList = List.of(tab1, tab2);
        BookmarkUtils.addOrEditBookmark(
                Collections.singletonList(null),
                mBookmarkModel,
                tabList,
                mSnackbarManager,
                mBottomSheetController,
                mActivity,
                BookmarkType.NORMAL,
                mBookmarkIdListCallback,
                /* fromExplicitTrackUi= */ false,
                mBookmarkManagerOpener,
                mPriceDropNotificationManager,
                /* isBookmarkBarVisible= */ false,
                /* anchorView= */ null);
        histograms.assertExpected();
        // Verify index-aligned results list has size 2 and non-null elements
        verify(mBookmarkIdListCallback).onResult(mBookmarkIdListCaptor.capture());
        assertEquals(2, mBookmarkIdListCaptor.getValue().size());

        BookmarkId id1 = mBookmarkIdListCaptor.getValue().get(0);
        BookmarkId id2 = mBookmarkIdListCaptor.getValue().get(1);
        assertNotNull(id1);
        assertNotNull(id2);
        // Verify both pages are children of the newly created subfolder
        BookmarkId folderId = mBookmarkModel.getBookmarkById(id1).getParentId();
        assertEquals(folderId, mBookmarkModel.getBookmarkById(id2).getParentId());

        // Verify the folder is a child of the Mobile Bookmarks parent
        assertEquals(
                mBookmarkModel.getDefaultBookmarkFolder(),
                mBookmarkModel.getBookmarkById(folderId).getParentId());
        assertTrue(mBookmarkModel.getBookmarkById(folderId).isFolder());
        // Verify standard folder confirmation snackbar is shown once
        verify(mSnackbarManager).showSnackbar(any());
    }

    @Test
    public void testAddOrEditBookmark_readingList() {
        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecords("Bookmarks.AddBookmarkType", BookmarkType.READING_LIST)
                        .expectIntRecords(
                                "Bookmarks.AddedPerProfileType", BrowserProfileType.REGULAR)
                        .build();

        doReturn("test title").when(mTab).getTitle();
        doReturn(new GURL("https://test.com")).when(mTab).getOriginalUrl();
        BookmarkUtils.addOrEditBookmark(
                Collections.singletonList(null),
                mBookmarkModel,
                Collections.singletonList(mTab),
                /* snackbarManager= */ null,
                mBottomSheetController,
                mActivity,
                BookmarkType.READING_LIST,
                mBookmarkIdListCallback,
                /* fromExplicitTrackUi= */ false,
                mBookmarkManagerOpener,
                mPriceDropNotificationManager,
                /* isBookmarkBarVisible= */ false,
                /* anchorView= */ null);

        histograms.assertExpected();
    }

    @Test
    public void testAddOrEditBookmark_readingList_ignoresNormalLastUsedParent() {
        BookmarkId normalFolder = mBookmarkModel.getDesktopFolderId();
        BookmarkUtils.setLastUsedParent(mProfile, normalFolder);

        BookmarkId id = addOrEditSingleTabForReadingList();
        assertNotNull(id);
        assertEquals(BookmarkType.READING_LIST, id.getType());
        assertEquals(
                mBookmarkModel.getDefaultReadingListFolder(),
                mBookmarkModel.getBookmarkById(id).getParentId());
        assertTrue(mBookmarkModel.getChildIds(normalFolder).isEmpty());
        assertEquals(
                mBookmarkModel.getDefaultReadingListFolder(),
                BookmarkUtils.getLastUsedParent(mProfile));
    }

    @Test
    public void
            testAddOrEditBookmark_readingList_accountFoldersActive_ignoresLocalLastUsedParent() {
        mBookmarkModel.setAreAccountBookmarkFoldersActive(/* active= */ true);
        BookmarkId localReadingList = mBookmarkModel.getLocalOrSyncableReadingListFolder();
        BookmarkUtils.setLastUsedParent(mProfile, localReadingList);

        BookmarkId id = addOrEditSingleTabForReadingList();
        assertNotNull(id);
        assertEquals(
                mBookmarkModel.getAccountReadingListFolder(),
                mBookmarkModel.getBookmarkById(id).getParentId());
        assertTrue(mBookmarkModel.getChildIds(localReadingList).isEmpty());
    }

    @Test
    public void testAddBookmarkInternal_readingList_replacesNonReadingListParent() {
        BookmarkId normalFolder = mBookmarkModel.getDesktopFolderId();
        BookmarkId id =
                BookmarkUtils.addBookmarkInternal(
                        mActivity,
                        mProfile,
                        mBookmarkModel,
                        "Test title",
                        new GURL("https://test.com"),
                        normalFolder,
                        BookmarkType.READING_LIST,
                        /* isBookmarkBarVisible= */ false);
        assertNotNull(id);
        assertEquals(BookmarkType.READING_LIST, id.getType());
        assertEquals(
                mBookmarkModel.getDefaultReadingListFolder(),
                mBookmarkModel.getBookmarkById(id).getParentId());
        assertTrue(mBookmarkModel.getChildIds(normalFolder).isEmpty());
    }

    @Test
    public void testAddBookmarkInternal_normal_usesReadingListLastUsedParent() {
        BookmarkId readingListFolder = mBookmarkModel.getDefaultReadingListFolder();
        BookmarkUtils.setLastUsedParent(mProfile, readingListFolder);

        BookmarkId id =
                BookmarkUtils.addBookmarkInternal(
                        mActivity,
                        mProfile,
                        mBookmarkModel,
                        "Test title",
                        new GURL("https://test.com"),
                        /* parent= */ null,
                        BookmarkType.NORMAL,
                        /* isBookmarkBarVisible= */ false);
        assertNotNull(id);
        assertEquals(BookmarkType.READING_LIST, id.getType());
        assertEquals(readingListFolder, mBookmarkModel.getBookmarkById(id).getParentId());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_POPUP)
    public void testAddOrEditBookmark_desktopPopup() {
        BookmarkModel.setInstanceForTesting(mBookmarkModel);

        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);

        doReturn("test title").when(mTab).getTitle();
        doReturn(new GURL("https://test.com")).when(mTab).getOriginalUrl();

        BookmarkUtils.addOrEditBookmark(
                Collections.singletonList(null),
                mBookmarkModel,
                Collections.singletonList(mTab),
                /* snackbarManager= */ null,
                mBottomSheetController,
                mActivity,
                BookmarkType.NORMAL,
                mBookmarkIdListCallback,
                /* fromExplicitTrackUi= */ false,
                mBookmarkManagerOpener,
                mPriceDropNotificationManager,
                /* isBookmarkBarVisible= */ false,
                /* anchorView= */ null);

        verify(mBookmarkIdListCallback).onResult(mBookmarkIdListCaptor.capture());
        assertEquals(1, mBookmarkIdListCaptor.getValue().size());
        assertNotNull(mBookmarkIdListCaptor.getValue().get(0));

        verifyNoInteractions(mBottomSheetController);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_POPUP)
    public void testAddOrEditBookmark_desktopPopup_anchorsToVisibleMenuButton() {
        BookmarkModel.setInstanceForTesting(mBookmarkModel);
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);

        ViewGroup content = mActivity.findViewById(android.R.id.content);

        // Simulate a hidden toolbar with a menu_button_wrapper (e.g. ToolbarTablet in tab
        // switcher).
        FrameLayout hiddenToolbar = new FrameLayout(mActivity);
        hiddenToolbar.setVisibility(View.GONE);
        View hiddenMenuButton = new View(mActivity);
        hiddenMenuButton.setId(R.id.menu_button_wrapper);
        hiddenToolbar.addView(hiddenMenuButton);
        content.addView(hiddenToolbar);

        // Simulate a visible hub toolbar with a menu_button_wrapper (e.g. HubToolbarView in tab
        // switcher).
        FrameLayout hubToolbar = new FrameLayout(mActivity);
        hubToolbar.setVisibility(View.VISIBLE);
        View visibleMenuButton = new View(mActivity);
        visibleMenuButton.setId(R.id.menu_button_wrapper);
        hubToolbar.addView(visibleMenuButton);
        content.addView(hubToolbar);

        doReturn("test title").when(mTab).getTitle();
        doReturn(new GURL("https://test.com")).when(mTab).getOriginalUrl();

        BookmarkUtils.addOrEditBookmark(
                Collections.singletonList(null),
                mBookmarkModel,
                Collections.singletonList(mTab),
                /* snackbarManager= */ null,
                mBottomSheetController,
                mActivity,
                BookmarkType.NORMAL,
                mBookmarkIdListCallback,
                /* fromExplicitTrackUi= */ false,
                mBookmarkManagerOpener,
                mPriceDropNotificationManager,
                /* isBookmarkBarVisible= */ false,
                /* anchorView= */ null);

        verify(mBookmarkIdListCallback).onResult(mBookmarkIdListCaptor.capture());
        assertEquals(1, mBookmarkIdListCaptor.getValue().size());
        assertNotNull(mBookmarkIdListCaptor.getValue().get(0));
        verifyNoInteractions(mBottomSheetController);
        assertPopupAnchoredTo(visibleMenuButton, hiddenToolbar);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_POPUP)
    public void testShowSaveFlow_desktopPopup_usesProvidedVisibleAnchorView() {
        setUpDesktopPopup();
        View bookmarkButton = addViewToContent(R.id.bookmark_button);
        View anchorView = addViewToContent(View.NO_ID);

        addOrEditBookmarkWithAnchor(anchorView);

        assertPopupShownWithHeader(R.string.bookmark_added);
        verify(mPriceTrackingUtilsJni, never())
                .setPriceTrackingStateForBookmark(
                        /* profile= */ any(),
                        /* bookmarkId= */ anyLong(),
                        /* enabled= */ anyBoolean(),
                        /* callback= */ any(),
                        /* bookmarkCreatedForPriceTracking= */ anyBoolean());
        assertPopupAnchoredTo(anchorView, bookmarkButton);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_POPUP)
    public void testShowSaveFlow_desktopPopup_hiddenAnchorFallsBackToBookmarkButton() {
        setUpDesktopPopup();
        View bookmarkButton = addViewToContent(R.id.bookmark_button);
        View hiddenAnchor = addViewToContent(View.NO_ID);
        hiddenAnchor.setVisibility(View.GONE);

        addOrEditBookmarkWithAnchor(hiddenAnchor);

        assertPopupAnchoredTo(bookmarkButton, hiddenAnchor);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_POPUP)
    public void testStartOrModifyPriceTracking_existingBookmark_forwardsAnchorView() {
        setUpDesktopPopup();
        View bookmarkButton = addViewToContent(R.id.bookmark_button);
        View anchorView = addViewToContent(View.NO_ID);
        BookmarkId bookmarkId = addBookmarkForTab();

        createTabBookmarker(mTabBookmarkModel).startOrModifyPriceTracking(mTab, anchorView);

        assertPopupShownWithHeader(R.string.price_tracking_title);
        verify(mPriceTrackingUtilsJni)
                .setPriceTrackingStateForBookmark(
                        eq(mProfile),
                        eq(bookmarkId.getId()),
                        /* enabled= */ eq(true),
                        /* callback= */ any(),
                        /* bookmarkCreatedForPriceTracking= */ eq(false));
        assertPopupAnchoredTo(anchorView, bookmarkButton);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_POPUP)
    public void testShowPriceTrackingManagePopup_notBookmarked_opensEnablePopup() {
        setUpDesktopPopup();
        mBookmarkModel.setEditBookmarksEnabled(true);
        doReturn(true).when(mTab).isInitialized();
        View bookmarkButton = addViewToContent(R.id.bookmark_button);
        View anchorView = addViewToContent(View.NO_ID);

        BookmarkId defaultFolder = mBookmarkModel.getDefaultBookmarkFolder();
        int initialCount = mBookmarkModel.getChildCount(defaultFolder);

        createTabBookmarker(mBookmarkModel).showPriceTrackingManagePopup(mTab, anchorView);

        List<BookmarkId> children = mBookmarkModel.getChildIds(defaultFolder);
        assertEquals(initialCount + 1, children.size());
        BookmarkId createdId = children.get(initialCount);
        assertPopupShownWithHeader(R.string.price_tracking_title);
        verify(mPriceTrackingUtilsJni)
                .setPriceTrackingStateForBookmark(
                        eq(mProfile),
                        eq(createdId.getId()),
                        /* enabled= */ eq(true),
                        /* callback= */ any(),
                        /* bookmarkCreatedForPriceTracking= */ eq(false));
        assertPopupAnchoredTo(anchorView, bookmarkButton);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_POPUP)
    public void testShowPriceTrackingManagePopup_desktop_opensManagePopup() {
        setUpDesktopPopup();
        View bookmarkButton = addViewToContent(R.id.bookmark_button);
        View anchorView = addViewToContent(View.NO_ID);
        addBookmarkForTab();
        respondIsBookmarkPriceTracked(/* tracked= */ true);

        createTabBookmarker(mTabBookmarkModel).showPriceTrackingManagePopup(mTab, anchorView);

        assertPopupShownWithHeader(R.string.price_tracking_title);
        verify(mPriceTrackingUtilsJni, never())
                .setPriceTrackingStateForBookmark(
                        /* profile= */ any(),
                        /* bookmarkId= */ anyLong(),
                        /* enabled= */ anyBoolean(),
                        /* callback= */ any(),
                        /* bookmarkCreatedForPriceTracking= */ anyBoolean());
        assertPopupAnchoredTo(anchorView, bookmarkButton);
    }

    @Test
    @Config(qualifiers = "w1280dp-h800dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_POPUP)
    public void testShowSaveFlow_desktopPopup_alignsWithLocationBar() {
        setUpDesktopPopup();
        View locationBar = addLocationBar();
        View anchorView = addToolbarAnchor();
        ShadowLooper.idleMainLooper();

        addOrEditBookmarkWithAnchor(anchorView);

        int pillOffset =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.modern_toolbar_background_vertical_offset);
        assertEquals(
                getTopOnScreen(locationBar) + locationBar.getHeight() - pillOffset,
                getTopOnScreen(getShownPopup().getContentView()));
    }

    @Test
    @Config(qualifiers = "w1280dp-h800dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_POPUP)
    public void testShowSaveFlow_desktopPopup_hiddenLocationBarPositionsBelowAnchor() {
        setUpDesktopPopup();
        addLocationBar().setVisibility(View.GONE);
        View anchorView = addToolbarAnchor();
        ShadowLooper.idleMainLooper();

        addOrEditBookmarkWithAnchor(anchorView);

        assertEquals(
                getTopOnScreen(anchorView) + anchorView.getHeight(),
                getTopOnScreen(getShownPopup().getContentView().getRootView()));
    }

    @Test
    @Config(qualifiers = "w1280dp-h800dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_POPUP)
    public void testShowSaveFlow_desktopPopup_contentFallbackDoesNotAlignWithLocationBar() {
        setUpDesktopPopup();
        addLocationBar();
        ShadowLooper.idleMainLooper();

        addOrEditBookmarkWithAnchor(/* anchorView= */ null);
        ShadowLooper.idleMainLooper();

        // Default positioning against full-window android.R.id.content does not align to
        // location_bar (whereas removing the content guard shrinks the anchor to location_bar's
        // bottom and opens the popup there).
        assertNull(Shadows.shadowOf(RuntimeEnvironment.getApplication()).getLatestPopupWindow());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_POPUP)
    public void testAddOrEditBookmark_existingBookmark_desktopPopup() {
        BookmarkItem existingBookmark = mock(BookmarkItem.class);
        BookmarkId bookmarkId = new BookmarkId(123, BookmarkType.NORMAL);
        doReturn(bookmarkId).when(existingBookmark).getId();

        BookmarkUtils.addOrEditBookmark(
                Collections.singletonList(existingBookmark),
                mBookmarkModel,
                Collections.singletonList(mTab),
                /* snackbarManager= */ null,
                mBottomSheetController,
                mActivity,
                BookmarkType.NORMAL,
                mBookmarkIdListCallback,
                /* fromExplicitTrackUi= */ false,
                mBookmarkManagerOpener,
                mPriceDropNotificationManager,
                /* isBookmarkBarVisible= */ false,
                /* anchorView= */ null);

        verify(mBookmarkManagerOpener, never()).startEditActivity(any(), any(), any());
    }

    @Test
    @Config(qualifiers = "sw599dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_POPUP)
    public void testAddOrEditBookmark_desktopPopup_onPhone() {
        doReturn("test title").when(mTab).getTitle();
        doReturn(new GURL("https://test.com")).when(mTab).getOriginalUrl();

        BookmarkUtils.addOrEditBookmark(
                Collections.singletonList(null),
                mBookmarkModel,
                Collections.singletonList(mTab),
                /* snackbarManager= */ null,
                mBottomSheetController,
                mActivity,
                BookmarkType.NORMAL,
                mBookmarkIdListCallback,
                /* fromExplicitTrackUi= */ false,
                mBookmarkManagerOpener,
                mPriceDropNotificationManager,
                /* isBookmarkBarVisible= */ false,
                /* anchorView= */ null);

        // Phone-sized displays have no tab strip, so the bottom sheet save flow is used.
        verify(mBottomSheetController).requestShowContent(any(), anyBoolean());
    }

    @Test
    @Config(qualifiers = "sw599dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_POPUP)
    public void testAddOrEditBookmark_existingBookmark_desktopPopup_onPhone() {
        BookmarkItem existingBookmark = mock(BookmarkItem.class);
        BookmarkId bookmarkId = new BookmarkId(123, BookmarkType.NORMAL);
        doReturn(bookmarkId).when(existingBookmark).getId();

        BookmarkUtils.addOrEditBookmark(
                Collections.singletonList(existingBookmark),
                mBookmarkModel,
                Collections.singletonList(mTab),
                /* snackbarManager= */ null,
                mBottomSheetController,
                mActivity,
                BookmarkType.NORMAL,
                mBookmarkIdListCallback,
                /* fromExplicitTrackUi= */ false,
                mBookmarkManagerOpener,
                mPriceDropNotificationManager,
                /* isBookmarkBarVisible= */ false,
                /* anchorView= */ null);

        verify(mBookmarkManagerOpener).startEditActivity(mActivity, mProfile, bookmarkId);
        verifyNoInteractions(mBottomSheetController);
    }

    @Test
    public void testAddOrEditBookmark_existingBookmark_noDesktopPopup() {
        BookmarkItem existingBookmark = mock(BookmarkItem.class);
        BookmarkId bookmarkId = new BookmarkId(123, BookmarkType.NORMAL);
        doReturn(bookmarkId).when(existingBookmark).getId();

        BookmarkUtils.addOrEditBookmark(
                Collections.singletonList(existingBookmark),
                mBookmarkModel,
                Collections.singletonList(mTab),
                /* snackbarManager= */ null,
                mBottomSheetController,
                mActivity,
                BookmarkType.NORMAL,
                mBookmarkIdListCallback,
                /* fromExplicitTrackUi= */ false,
                mBookmarkManagerOpener,
                mPriceDropNotificationManager,
                /* isBookmarkBarVisible= */ false,
                /* anchorView= */ null);

        verify(mBookmarkManagerOpener).startEditActivity(mActivity, mProfile, bookmarkId);
    }

    @Test
    public void testAddOrEditMultipleBookmarks_readingList() {
        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                "Bookmarks.AddBookmarkType",
                                BookmarkType.READING_LIST,
                                BookmarkType.READING_LIST)
                        .expectIntRecords(
                                "Bookmarks.AddedPerProfileType",
                                BrowserProfileType.REGULAR,
                                BrowserProfileType.REGULAR)
                        .build();
        Tab tab1 = mock(Tab.class);
        doReturn(mProfile).when(tab1).getProfile();
        doReturn(true).when(tab1).isInitialized();
        doReturn(false).when(tab1).isClosing();
        doReturn("Title 1").when(tab1).getTitle();
        doReturn(new GURL("https://test1.com")).when(tab1).getOriginalUrl();
        Tab tab2 = mock(Tab.class);
        doReturn(mProfile).when(tab2).getProfile();
        doReturn(true).when(tab2).isInitialized();
        doReturn(false).when(tab2).isClosing();
        doReturn("Title 2").when(tab2).getTitle();
        doReturn(new GURL("https://test2.com")).when(tab2).getOriginalUrl();
        List<Tab> tabList = List.of(tab1, tab2);
        BookmarkUtils.addOrEditBookmark(
                Collections.singletonList(null),
                mBookmarkModel,
                tabList,
                mSnackbarManager,
                mBottomSheetController,
                mActivity,
                BookmarkType.READING_LIST,
                mBookmarkIdListCallback,
                /* fromExplicitTrackUi= */ false,
                mBookmarkManagerOpener,
                mPriceDropNotificationManager,
                /* isBookmarkBarVisible= */ false,
                /* anchorView= */ null);
        histograms.assertExpected();
        // Verify index-aligned results list has size 2 and non-null elements
        verify(mBookmarkIdListCallback).onResult(mBookmarkIdListCaptor.capture());
        assertEquals(2, mBookmarkIdListCaptor.getValue().size());

        BookmarkId id1 = mBookmarkIdListCaptor.getValue().get(0);
        BookmarkId id2 = mBookmarkIdListCaptor.getValue().get(1);
        assertNotNull(id1);
        assertNotNull(id2);
        // Verify they are children of default Reading List folder directly (no timestamped
        // subfolder)
        assertEquals(
                mBookmarkModel.getDefaultReadingListFolder(),
                mBookmarkModel.getBookmarkById(id1).getParentId());
        assertEquals(
                mBookmarkModel.getDefaultReadingListFolder(),
                mBookmarkModel.getBookmarkById(id2).getParentId());
        // Verify Reading List quantity snackbar is shown once and tracker event dispatches once
        verify(mSnackbarManager).showSnackbar(any());
        verify(mTracker).notifyEvent(EventConstants.READ_LATER_ARTICLE_SAVED);
    }

    @Test
    public void testAddBookmarkInternal() {
        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecords("Bookmarks.AddBookmarkType", BookmarkType.NORMAL)
                        .expectIntRecords(
                                "Bookmarks.AddedPerProfileType", BrowserProfileType.REGULAR)
                        .build();
        UserActionTester userActionTester = new UserActionTester();
        BookmarkModel mockBookmarkModel = mock(BookmarkModel.class);
        BookmarkId root = new BookmarkId(0, BookmarkType.NORMAL);
        BookmarkUtils.setLastUsedParent(mProfile, root);
        assertTrue(BookmarkUtils.getLastUsedParent(mProfile).equals(root));

        BookmarkId parent = new BookmarkId(1, BookmarkType.NORMAL);
        BookmarkItem parentBookmarkItem =
                new BookmarkItem(
                        parent, "parent", null, false, null, false, false, 0, false, 0, false);
        when(mockBookmarkModel.getBookmarkById(parent)).thenReturn(parentBookmarkItem);
        when(mockBookmarkModel.getDefaultBookmarkFolder()).thenReturn(parent);
        BookmarkId addedBookmark = new BookmarkId(2, BookmarkType.NORMAL);
        when(mockBookmarkModel.addBookmark(
                        any(BookmarkId.class), anyInt(), anyString(), any(GURL.class)))
                .thenReturn(addedBookmark);

        BookmarkId bookmark =
                BookmarkUtils.addBookmarkInternal(
                        null,
                        mProfile,
                        mockBookmarkModel,
                        "Test title",
                        new GURL("https://test.com"),
                        parent,
                        BookmarkType.NORMAL);
        verify(mockBookmarkModel).getBookmarkById(parent);
        verify(mockBookmarkModel).getDefaultBookmarkFolder();
        verify(mockBookmarkModel)
                .addBookmark(parent, 0, "Test title", new GURL("https://test.com"));
        assertTrue(bookmark.equals(addedBookmark));
        // Ensure that cached bookmark parent is not set to parent bookmark folder
        assertFalse(BookmarkUtils.getLastUsedParent(mProfile).equals(parent));
        histograms.assertExpected();
        assertFalse(userActionTester.getActions().contains("BookmarkAdded.Failure"));
        userActionTester.tearDown();
    }

    @Test
    public void testAddBookmarkInternal_failToAddBookmark() {
        // Do not expect to see any histograms for failed bookmark add
        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Bookmarks.AddBookmarkType")
                        .expectNoRecords("Bookmarks.AddedPerProfileType")
                        .expectIntRecords("BookmarkAdded.Failure")
                        .build();
        UserActionTester userActionTester = new UserActionTester();
        BookmarkModel mockBookmarkModel = mock(BookmarkModel.class);
        BookmarkId parent = new BookmarkId(0, BookmarkType.NORMAL);
        BookmarkItem parentBookmarkItem =
                new BookmarkItem(
                        parent, "parent", null, false, null, false, false, 0, false, 0, false);
        when(mockBookmarkModel.getBookmarkById(parent)).thenReturn(parentBookmarkItem);
        when(mockBookmarkModel.getDefaultBookmarkFolder()).thenReturn(parent);
        BookmarkUtils.setLastUsedParent(mProfile, parent);
        assertTrue(BookmarkUtils.getLastUsedParent(mProfile) != null);
        // Simulate failing to add bookmark by returning null in addBookmark
        when(mockBookmarkModel.addBookmark(
                        any(BookmarkId.class), anyInt(), anyString(), any(GURL.class)))
                .thenReturn(null);

        BookmarkId bookmark =
                BookmarkUtils.addBookmarkInternal(
                        null,
                        mProfile,
                        mockBookmarkModel,
                        "Test title",
                        new GURL("https://test.com"),
                        parent,
                        BookmarkType.NORMAL);
        verify(mockBookmarkModel).getBookmarkById(parent);
        verify(mockBookmarkModel).getDefaultBookmarkFolder();
        verify(mockBookmarkModel)
                .addBookmark(parent, 0, "Test title", new GURL("https://test.com"));
        assertTrue(bookmark == null);
        // Ensure that cached bookmark parent is reset to default after failing to add bookmark
        assertTrue(BookmarkUtils.getLastUsedParent(mProfile) == null);
        histograms.assertExpected();
        assertTrue(userActionTester.getActions().contains("BookmarkAdded.Failure"));
        userActionTester.tearDown();
    }

    @Test
    public void testAddBookmarkInternal_addWhenBookmarkBarVisible() {
        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecords("Bookmarks.AddBookmarkType", BookmarkType.NORMAL)
                        .expectIntRecords(
                                "Bookmarks.AddedPerProfileType", BrowserProfileType.REGULAR)
                        .build();
        UserActionTester userActionTester = new UserActionTester();
        BookmarkModel mockBookmarkModel = mock(BookmarkModel.class);
        assertNull(BookmarkUtils.getLastUsedParent(mProfile));

        // Create a default folder ("Mobile bookmarks").
        BookmarkId mobileBookmarkFolder = new BookmarkId(1, BookmarkType.NORMAL);
        when(mockBookmarkModel.getDefaultBookmarkFolder()).thenReturn(mobileBookmarkFolder);
        BookmarkItem mobileBookmarkFolderItem =
                new BookmarkItem(
                        mobileBookmarkFolder,
                        "parent",
                        null,
                        true,
                        null,
                        false,
                        false,
                        0,
                        false,
                        0,
                        false);
        when(mockBookmarkModel.getBookmarkById(mobileBookmarkFolder))
                .thenReturn(mobileBookmarkFolderItem);

        // Create a desktop folder ("Bookmark bar").
        BookmarkId bookmarkBarFolder = new BookmarkId(2, BookmarkType.NORMAL);
        when(mockBookmarkModel.getDesktopFolderId()).thenReturn(bookmarkBarFolder);
        BookmarkItem bookmarkBarFolderItem =
                new BookmarkItem(
                        bookmarkBarFolder,
                        "parent",
                        null,
                        true,
                        null,
                        false,
                        false,
                        0,
                        false,
                        0,
                        false);
        when(mockBookmarkModel.getBookmarkById(bookmarkBarFolder))
                .thenReturn(bookmarkBarFolderItem);

        // Mock adding a new bookmark.
        BookmarkId newBookmark = new BookmarkId(3, BookmarkType.NORMAL);
        when(mockBookmarkModel.addBookmark(
                        any(BookmarkId.class), anyInt(), anyString(), any(GURL.class)))
                .thenReturn(newBookmark);

        BookmarkId bookmark =
                BookmarkUtils.addBookmarkInternal(
                        null,
                        mProfile,
                        mockBookmarkModel,
                        "Test title",
                        new GURL("https://test.com"),
                        null,
                        BookmarkType.NORMAL,
                        true);

        // In this case we should not be adding to the defaultBookmarkFolder, and should instead be
        // adding to the desktopFolderId (bookmark bar). The last used parent should not update
        // when we save for this case.
        verify(mockBookmarkModel).getDesktopFolderId();
        verify(mockBookmarkModel).getBookmarkById(bookmarkBarFolder);
        verify(mockBookmarkModel)
                .addBookmark(bookmarkBarFolder, 0, "Test title", new GURL("https://test.com"));
        assertTrue(bookmark.equals(newBookmark));
        // Ensure that cached bookmark parent is not set to parent bookmark folder
        assertNull(BookmarkUtils.getLastUsedParent(mProfile));
        histograms.assertExpected();
        assertFalse(userActionTester.getActions().contains("BookmarkAdded.Failure"));
        userActionTester.tearDown();
    }

    @Test
    public void testCanAddFolderToParent() {
        assertFalse(
                BookmarkUtils.canAddFolderToParent(
                        mBookmarkModel, mBookmarkModel.getRootFolderId()));
        assertTrue(
                BookmarkUtils.canAddFolderToParent(
                        mBookmarkModel, mBookmarkModel.getDesktopFolderId()));
        assertTrue(
                BookmarkUtils.canAddFolderToParent(
                        mBookmarkModel, mBookmarkModel.getMobileFolderId()));
        assertFalse(
                BookmarkUtils.canAddFolderToParent(
                        mBookmarkModel, mBookmarkModel.getLocalOrSyncableReadingListFolder()));
        assertFalse(
                BookmarkUtils.canAddFolderToParent(
                        mBookmarkModel, mBookmarkModel.getAccountReadingListFolder()));
        assertFalse(
                BookmarkUtils.canAddFolderToParent(
                        mBookmarkModel, mBookmarkModel.getPartnerFolderId()));

        BookmarkId folder =
                mBookmarkModel.addFolder(mBookmarkModel.getMobileFolderId(), 0, "folder");
        assertTrue(BookmarkUtils.canAddFolderToParent(mBookmarkModel, folder));

        BookmarkId managedFolder =
                mBookmarkModel.addManagedFolder(mBookmarkModel.getMobileFolderId(), "managed");
        assertFalse(BookmarkUtils.canAddFolderToParent(mBookmarkModel, managedFolder));
    }

    @Test
    public void testCanAddToParent_enforcesFolderTypePolicyAndLoaded() {
        BookmarkId mobileId = mBookmarkModel.getMobileFolderId();
        BookmarkId normalUrl =
                mBookmarkModel.addBookmark(
                        mobileId, /* index= */ 0, "url", JUnitTestGURLs.EXAMPLE_URL);
        BookmarkId readingListUrl =
                mBookmarkModel.addToReadingList(
                        mBookmarkModel.getLocalOrSyncableReadingListFolder(),
                        "rl",
                        JUnitTestGURLs.EXAMPLE_URL);
        for (BookmarkId invalid : new BookmarkId[] {null, normalUrl, readingListUrl}) {
            assertFalse(BookmarkUtils.canAddBookmarkToParent(mBookmarkModel, invalid));
            assertFalse(BookmarkUtils.canAddFolderToParent(mBookmarkModel, invalid));
        }

        assertTrue(
                BookmarkUtils.canAddBookmarkToParent(
                        mBookmarkModel, mBookmarkModel.getLocalOrSyncableReadingListFolder()));
        assertTrue(
                BookmarkUtils.canAddFolderToParent(
                        mBookmarkModel, mBookmarkModel.getOtherFolderId()));

        mBookmarkModel.setEditBookmarksEnabled(/* enabled= */ false);
        assertFalse(BookmarkUtils.canAddFolderToParent(mBookmarkModel, mobileId));

        // Stub a non-null, non-managed folder on mMockBookmarkModel so PARTNER-type and unloaded
        // checks cannot pass vacuously via null parentItem or disabled edit policy.
        BookmarkId partnerSubfolder = new BookmarkId(/* id= */ 99, BookmarkType.PARTNER);
        BookmarkItem mobileFolderItem = mBookmarkModel.getBookmarkById(mobileId);
        doReturn(true).when(mMockBookmarkModel).isEditBookmarksEnabled();
        doReturn(true).when(mMockBookmarkModel).isBookmarkModelLoaded();
        doReturn(mobileFolderItem).when(mMockBookmarkModel).getBookmarkById(partnerSubfolder);
        assertFalse(BookmarkUtils.canAddBookmarkToParent(mMockBookmarkModel, partnerSubfolder));
        assertFalse(BookmarkUtils.canAddFolderToParent(mMockBookmarkModel, partnerSubfolder));

        doReturn(false).when(mMockBookmarkModel).isBookmarkModelLoaded();
        doReturn(mobileFolderItem).when(mMockBookmarkModel).getBookmarkById(mobileId);
        assertFalse(BookmarkUtils.canAddFolderToParent(mMockBookmarkModel, mobileId));
        verify(mMockBookmarkModel, never()).getBookmarkById(mobileId);
    }

    @Test
    public void testAddTabsToBookmarksFolder_nullFolderReturnsEmpty() {
        doReturn(mBookmarkModel.getMobileFolderId())
                .when(mMockBookmarkModel)
                .getDefaultBookmarkFolder();
        doReturn(/* toBeReturned= */ null)
                .when(mMockBookmarkModel)
                .addFolder(/* parent= */ any(), /* index= */ eq(0), /* title= */ any());

        List<@Nullable BookmarkId> result =
                BookmarkUtils.addTabsToBookmarksFolder(
                        mActivity,
                        mMockBookmarkModel,
                        Collections.singletonList(mTab),
                        mSnackbarManager,
                        mBookmarkManagerOpener);
        assertTrue(result.isEmpty());
        verify(mSnackbarManager, never()).showSnackbar(any());
    }

    @Test
    public void isReadingListSupported() {
        assertFalse(BookmarkUtils.isReadingListSupported(null));
        assertFalse(BookmarkUtils.isReadingListSupported(GURL.emptyGURL()));
        assertFalse(BookmarkUtils.isReadingListSupported(JUnitTestGURLs.NTP_URL));
        assertTrue(BookmarkUtils.isReadingListSupported(JUnitTestGURLs.EXAMPLE_URL));
        assertTrue(BookmarkUtils.isReadingListSupported(JUnitTestGURLs.HTTP_URL));

        // empty url
        GURL testUrl = GURL.emptyGURL();
        assertFalse(BookmarkUtils.isReadingListSupported(testUrl));

        // invalid url
        assertFalse(BookmarkUtils.isReadingListSupported(JUnitTestGURLs.INVALID_URL));
    }

    @Test
    public void testGetDefaultReadingListFolder() {
        BookmarkId localFallback = new BookmarkId(/* id= */ 0, BookmarkType.READING_LIST);
        assertEquals(localFallback, BookmarkUtils.getDefaultReadingListFolder(null));

        when(mMockBookmarkModel.isBookmarkModelLoaded()).thenReturn(false);
        assertEquals(localFallback, BookmarkUtils.getDefaultReadingListFolder(mMockBookmarkModel));
        verify(mMockBookmarkModel, never()).getDefaultReadingListFolder();

        when(mMockBookmarkModel.isBookmarkModelLoaded()).thenReturn(true);
        when(mMockBookmarkModel.getDefaultReadingListFolder()).thenReturn(null);
        assertEquals(localFallback, BookmarkUtils.getDefaultReadingListFolder(mMockBookmarkModel));
        verify(mMockBookmarkModel).getDefaultReadingListFolder();

        assertEquals(
                mBookmarkModel.getDefaultReadingListFolder(),
                BookmarkUtils.getDefaultReadingListFolder(mBookmarkModel));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_DIALOG)
    public void testIsDesktopBookmarksDialogEnabled_featureEnabled() {
        assertTrue(BookmarkUtils.isDesktopBookmarksDialogEnabled());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_DIALOG)
    public void testIsDesktopBookmarksDialogEnabled_featureDisabled() {
        assertFalse(BookmarkUtils.isDesktopBookmarksDialogEnabled());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R, qualifiers = "sw800dp-large")
    public void testMakeTranslucentIfFloating_tabletWidth() {
        TranslucentRecordingActivity activity =
                Robolectric.buildActivity(TranslucentRecordingActivity.class).create().get();

        BookmarkUtils.makeTranslucentIfFloating(activity);

        assertTrue(activity.mTranslucent);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R, qualifiers = "sw800dp-normal")
    public void testMakeTranslucentIfFloating_splitScreenMultiWindow() {
        // Split-screen multi-window pins smallestScreenWidthDp >= 600dp with normal screenLayout.
        TranslucentRecordingActivity activity =
                Robolectric.buildActivity(TranslucentRecordingActivity.class).create().get();

        assertTrue(DeviceFormFactor.isNonMultiDisplayContextOnTablet(activity));
        BookmarkUtils.makeTranslucentIfFloating(activity);

        assertFalse(activity.mTranslucent);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R, qualifiers = "sw360dp")
    public void testMakeTranslucentIfFloating_phoneWidth() {
        TranslucentRecordingActivity activity =
                Robolectric.buildActivity(TranslucentRecordingActivity.class).create().get();

        BookmarkUtils.makeTranslucentIfFloating(activity);

        assertFalse(activity.mTranslucent);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.Q, qualifiers = "sw800dp-large")
    public void testMakeTranslucentIfFloating_preR() {
        TranslucentRecordingActivity activity =
                Robolectric.buildActivity(TranslucentRecordingActivity.class).create().get();

        BookmarkUtils.makeTranslucentIfFloating(activity);

        assertFalse(activity.mTranslucent);
    }

    /** Real setTranslucent() is a no-op under Robolectric; record it to test the decision. */
    private static class TranslucentRecordingActivity extends Activity {
        boolean mTranslucent;

        @Override
        public boolean setTranslucent(boolean translucent) {
            mTranslucent = translucent;
            return true;
        }
    }

    @Test
    @Config(qualifiers = "sw800dp-large")
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_DIALOG)
    public void testShouldShowDesktopBookmarkDialog_tabletWidth() {
        assertTrue(BookmarkUtils.isBookmarkDialog(mActivity));
        assertTrue(BookmarkUtils.shouldShowDesktopBookmarkDialog(mActivity));
    }

    @Test
    @Config(qualifiers = "sw800dp-normal")
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_DIALOG)
    public void testShouldShowDesktopBookmarkDialog_splitScreenMultiWindow() {
        // Split-screen multi-window pins smallestScreenWidthDp >= 600dp with normal screenLayout.
        assertTrue(DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity));
        assertFalse(BookmarkUtils.isBookmarkDialog(mActivity));
        assertFalse(BookmarkUtils.shouldShowDesktopBookmarkDialog(mActivity));
    }

    @Test
    @Config(qualifiers = "sw360dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_DIALOG)
    public void testShouldShowDesktopBookmarkDialog_phoneWidth() {
        // E.g. a folded foldable: the flag alone must not produce the desktop dialog.
        assertFalse(BookmarkUtils.shouldShowDesktopBookmarkDialog(mActivity));
    }

    @Test
    @Config(qualifiers = "sw800dp")
    public void testIsCurrentDisplayTabletWidth_usesLiveDisplayWidth() {
        // Resources say tablet, but the live display is phone-width (e.g. folded).
        DisplayUtil.setCurrentSmallestScreenWidthForTesting(360);
        assertTrue(DeviceFormFactor.isNonMultiDisplayContextOnTablet(mActivity));
        assertFalse(BookmarkUtils.isCurrentDisplayTabletWidth(mActivity));

        DisplayUtil.setCurrentSmallestScreenWidthForTesting(800);
        assertTrue(BookmarkUtils.isCurrentDisplayTabletWidth(mActivity));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_LAYOUT)
    public void testIsDesktopBookmarksLayoutEnabled_featureEnabled() {
        assertTrue(BookmarkUtils.isDesktopBookmarksLayoutEnabled());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_LAYOUT)
    public void testIsDesktopBookmarksLayoutEnabled_featureDisabled() {
        assertFalse(BookmarkUtils.isDesktopBookmarksLayoutEnabled());
    }

    @Test
    public void testGetTopLevelFolderDisplayOrderIndex() {
        mBookmarkModel.setAreAccountBookmarkFoldersActive(true);

        // Desktop / Bookmarks bar -> 0
        assertEquals(
                0,
                BookmarkUtils.getTopLevelFolderDisplayOrderIndex(
                        mBookmarkModel, mBookmarkModel.getDesktopFolderId()));
        assertEquals(
                0,
                BookmarkUtils.getTopLevelFolderDisplayOrderIndex(
                        mBookmarkModel, mBookmarkModel.getAccountDesktopFolderId()));

        // Other bookmarks -> 1
        assertEquals(
                1,
                BookmarkUtils.getTopLevelFolderDisplayOrderIndex(
                        mBookmarkModel, mBookmarkModel.getOtherFolderId()));
        assertEquals(
                1,
                BookmarkUtils.getTopLevelFolderDisplayOrderIndex(
                        mBookmarkModel, mBookmarkModel.getAccountOtherFolderId()));

        // Reading list -> 2
        assertEquals(
                2,
                BookmarkUtils.getTopLevelFolderDisplayOrderIndex(
                        mBookmarkModel, mBookmarkModel.getLocalOrSyncableReadingListFolder()));
        assertEquals(
                2,
                BookmarkUtils.getTopLevelFolderDisplayOrderIndex(
                        mBookmarkModel, mBookmarkModel.getAccountReadingListFolder()));

        // Mobile bookmarks -> 3
        assertEquals(
                3,
                BookmarkUtils.getTopLevelFolderDisplayOrderIndex(
                        mBookmarkModel, mBookmarkModel.getMobileFolderId()));
        assertEquals(
                3,
                BookmarkUtils.getTopLevelFolderDisplayOrderIndex(
                        mBookmarkModel, mBookmarkModel.getAccountMobileFolderId()));

        // Non-top-level folder -> 4
        BookmarkId userFolder =
                mBookmarkModel.addFolder(mBookmarkModel.getMobileFolderId(), 0, "User Folder");
        assertEquals(
                4, BookmarkUtils.getTopLevelFolderDisplayOrderIndex(mBookmarkModel, userFolder));
    }

    @Test
    public void testJavascriptAndOpenableInNewTabHelpers() {
        assertFalse(BookmarkUtils.isJavascriptBookmark(/* item= */ null));
        assertFalse(BookmarkUtils.canOpenBookmarkInNewTab(/* item= */ null));

        BookmarkId folderId =
                mBookmarkModel.addFolder(
                        mBookmarkModel.getMobileFolderId(), /* index= */ 0, "Folder");
        BookmarkItem folderItem = mBookmarkModel.getBookmarkById(folderId);
        assertFalse(BookmarkUtils.isJavascriptBookmark(folderItem));
        assertFalse(BookmarkUtils.canOpenBookmarkInNewTab(folderItem));

        BookmarkId emptyUrlId =
                mBookmarkModel.addBookmark(folderId, /* index= */ 0, "Empty", GURL.emptyGURL());
        BookmarkId invalidUrlId =
                mBookmarkModel.addBookmark(
                        folderId, /* index= */ 1, "Invalid", JUnitTestGURLs.INVALID_URL);
        BookmarkId jsId =
                mBookmarkModel.addBookmark(
                        folderId, /* index= */ 2, "JS", new GURL("JavaScript:alert(1)"));
        BookmarkId httpsId =
                mBookmarkModel.addBookmark(
                        folderId, /* index= */ 3, "HTTPS", JUnitTestGURLs.EXAMPLE_URL);

        assertFalse(BookmarkUtils.isJavascriptBookmark(mBookmarkModel.getBookmarkById(emptyUrlId)));
        assertFalse(
                BookmarkUtils.canOpenBookmarkInNewTab(mBookmarkModel.getBookmarkById(emptyUrlId)));
        assertFalse(
                BookmarkUtils.isJavascriptBookmark(mBookmarkModel.getBookmarkById(invalidUrlId)));
        assertFalse(
                BookmarkUtils.canOpenBookmarkInNewTab(
                        mBookmarkModel.getBookmarkById(invalidUrlId)));

        assertTrue(BookmarkUtils.isJavascriptBookmark(mBookmarkModel.getBookmarkById(jsId)));
        assertFalse(BookmarkUtils.canOpenBookmarkInNewTab(mBookmarkModel.getBookmarkById(jsId)));

        assertFalse(BookmarkUtils.isJavascriptBookmark(mBookmarkModel.getBookmarkById(httpsId)));
        assertTrue(BookmarkUtils.canOpenBookmarkInNewTab(mBookmarkModel.getBookmarkById(httpsId)));

        assertEquals(
                1,
                BookmarkUtils.getChildOpenableInNewTabBookmarkCountForFolder(
                        mBookmarkModel, folderId));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_LAYOUT)
    public void testGetImageIconSize_desktopLayoutEnabled() {
        Resources res = mActivity.getResources();
        assertEquals(
                res.getDimensionPixelSize(R.dimen.improved_bookmark_start_image_size_visual),
                BookmarkViewUtils.getImageIconSize(res, BookmarkRowDisplayPref.VISUAL));
        assertEquals(
                res.getDimensionPixelSize(R.dimen.improved_bookmark_start_image_size_desktop),
                BookmarkViewUtils.getImageIconSize(res, BookmarkRowDisplayPref.COMPACT));
        assertEquals(
                res.getDimensionPixelSize(R.dimen.improved_bookmark_row_outer_corner_radius),
                BookmarkViewUtils.getImageIconCornerRadius(res, BookmarkRowDisplayPref.VISUAL));
        assertEquals(
                res.getDimensionPixelSize(
                        R.dimen.improved_bookmark_start_image_corner_radius_desktop),
                BookmarkViewUtils.getImageIconCornerRadius(res, BookmarkRowDisplayPref.COMPACT));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_LAYOUT)
    public void testGetImageIconSize_desktopLayoutDisabled() {
        Resources res = mActivity.getResources();
        assertEquals(
                res.getDimensionPixelSize(R.dimen.improved_bookmark_start_image_size_visual),
                BookmarkViewUtils.getImageIconSize(res, BookmarkRowDisplayPref.VISUAL));
        assertEquals(
                res.getDimensionPixelSize(R.dimen.improved_bookmark_start_image_size_compact),
                BookmarkViewUtils.getImageIconSize(res, BookmarkRowDisplayPref.COMPACT));
        assertEquals(
                res.getDimensionPixelSize(R.dimen.improved_bookmark_row_outer_corner_radius),
                BookmarkViewUtils.getImageIconCornerRadius(res, BookmarkRowDisplayPref.VISUAL));
        assertEquals(
                res.getDimensionPixelSize(R.dimen.improved_bookmark_icon_radius),
                BookmarkViewUtils.getImageIconCornerRadius(res, BookmarkRowDisplayPref.COMPACT));
    }

    /**
     * Verifies the active popup is anchored to {@code expectedAnchor}: the popup dismisses itself
     * when its anchor is detached, but not when {@code otherView} is.
     */
    private void assertPopupAnchoredTo(View expectedAnchor, View otherView) {
        PopupWindow popup =
                Shadows.shadowOf(RuntimeEnvironment.getApplication()).getLatestPopupWindow();
        assertNotNull(popup);
        assertTrue(popup.isShowing());
        ((ViewGroup) otherView.getParent()).removeView(otherView);
        assertTrue(popup.isShowing());
        ((ViewGroup) expectedAnchor.getParent()).removeView(expectedAnchor);
        assertFalse(popup.isShowing());
    }

    private void setUpDesktopPopup() {
        BookmarkModel.setInstanceForTesting(mBookmarkModel);
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        doReturn("test title").when(mTab).getTitle();
        doReturn(new GURL("https://test.com")).when(mTab).getOriginalUrl();
    }

    private View addViewToContent(@IdRes int id) {
        View view = new View(mActivity);
        view.setId(id);
        ViewGroup content = mActivity.findViewById(android.R.id.content);
        content.addView(view);
        return view;
    }

    private View addLocationBar() {
        return addViewToContent(
                R.id.location_bar,
                /* left= */ 100,
                /* top= */ 10,
                /* width= */ 800,
                /* height= */ 48);
    }

    private View addToolbarAnchor() {
        return addViewToContent(
                View.NO_ID, /* left= */ 1000, /* top= */ 4, /* width= */ 48, /* height= */ 60);
    }

    private View addViewToContent(@IdRes int id, int left, int top, int width, int height) {
        View view = new View(mActivity);
        view.setId(id);
        FrameLayout.LayoutParams params =
                new FrameLayout.LayoutParams(width, height, Gravity.TOP | Gravity.LEFT);
        params.leftMargin = left;
        params.topMargin = top;
        ViewGroup content = mActivity.findViewById(android.R.id.content);
        content.addView(view, params);
        return view;
    }

    private PopupWindow getShownPopup() {
        ShadowLooper.idleMainLooper();
        PopupWindow popup =
                Shadows.shadowOf(RuntimeEnvironment.getApplication()).getLatestPopupWindow();
        assertNotNull(popup);
        assertTrue(popup.isShowing());
        return popup;
    }

    private static int getTopOnScreen(View view) {
        int[] location = new int[2];
        view.getLocationOnScreen(location);
        return location[1];
    }

    private void addOrEditBookmarkWithAnchor(@Nullable View anchorView) {
        BookmarkUtils.addOrEditBookmark(
                Collections.singletonList(null),
                mBookmarkModel,
                Collections.singletonList(mTab),
                /* snackbarManager= */ null,
                mBottomSheetController,
                mActivity,
                BookmarkType.NORMAL,
                mBookmarkIdListCallback,
                /* fromExplicitTrackUi= */ false,
                mBookmarkManagerOpener,
                mPriceDropNotificationManager,
                /* isBookmarkBarVisible= */ false,
                anchorView);
    }

    private BookmarkId addBookmarkForTab() {
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        mBookmarkModel.getDefaultBookmarkFolder(),
                        /* index= */ 0,
                        "test title",
                        new GURL("https://test.com"));
        doReturn(bookmarkId).when(mTabBookmarkModel).getUserBookmarkIdForTab(mTab);
        return bookmarkId;
    }

    private TabBookmarker createTabBookmarker(BookmarkModel bookmarkModel) {
        return new TabBookmarker(
                mActivity,
                ObservableSuppliers.createNonNull(bookmarkModel),
                /* bottomSheetControllerSupplier= */ () -> mBottomSheetController,
                /* snackbarManagerSupplier= */ () -> mSnackbarManager,
                mBookmarkManagerOpener,
                /* priceDropNotificationManagerSupplier= */ () -> mPriceDropNotificationManager,
                /* bookmarkBarVisibilitySupplier= */ () -> false,
                /* saveBookmarkOfflineCallback= */ (_, _) -> {});
    }

    private void respondIsBookmarkPriceTracked(boolean tracked) {
        doAnswer(
                        invocation -> {
                            Callback<Boolean> callback = invocation.getArgument(2);
                            callback.onResult(tracked);
                            return null;
                        })
                .when(mPriceTrackingUtilsJni)
                .isBookmarkPriceTracked(any(), anyLong(), any());
    }

    private void assertPopupShownWithHeader(@StringRes int headerResId) {
        PopupWindow popup =
                Shadows.shadowOf(RuntimeEnvironment.getApplication()).getLatestPopupWindow();
        assertNotNull(popup);
        assertTrue(popup.isShowing());
        TextView header = popup.getContentView().findViewById(R.id.popup_title);
        assertEquals(mActivity.getString(headerResId), header.getText());
    }

    private @Nullable BookmarkId addOrEditSingleTabForReadingList() {
        doReturn("test title").when(mTab).getTitle();
        doReturn(new GURL("https://test.com")).when(mTab).getOriginalUrl();
        BookmarkUtils.addOrEditBookmark(
                /* existingBookmarkItems= */ null,
                mBookmarkModel,
                Collections.singletonList(mTab),
                /* snackbarManager= */ null,
                mBottomSheetController,
                mActivity,
                BookmarkType.READING_LIST,
                mBookmarkIdListCallback,
                /* fromExplicitTrackUi= */ false,
                mBookmarkManagerOpener,
                mPriceDropNotificationManager,
                /* isBookmarkBarVisible= */ false,
                /* anchorView= */ null);
        verify(mBookmarkIdListCallback).onResult(mBookmarkIdListCaptor.capture());
        assertEquals(1, mBookmarkIdListCaptor.getValue().size());
        return mBookmarkIdListCaptor.getValue().get(0);
    }
}
