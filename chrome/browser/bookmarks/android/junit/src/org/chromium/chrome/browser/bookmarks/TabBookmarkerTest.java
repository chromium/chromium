// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.View;
import android.widget.PopupWindow;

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
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;

import org.chromium.base.Callback;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.commerce.PriceTrackingUtils;
import org.chromium.chrome.browser.commerce.PriceTrackingUtilsJni;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactory;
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
import org.chromium.components.bookmarks.BookmarkType;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.commerce.core.CommerceFeatureUtils;
import org.chromium.components.commerce.core.CommerceFeatureUtilsJni;
import org.chromium.components.commerce.core.ShoppingService;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.url.GURL;

import java.util.Collections;
import java.util.List;
import java.util.function.BiConsumer;

/** Unit tests for {@link TabBookmarker}. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_POPUP)
public class TabBookmarkerTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private BookmarkModel mBookmarkModel;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private BookmarkManagerOpener mBookmarkManagerOpener;
    @Mock private PriceDropNotificationManager mPriceDropNotificationManager;
    @Mock private BiConsumer<BookmarkId, Tab> mSaveBookmarkOfflineCallback;
    @Mock private Tab mTab;
    @Mock private Profile mProfile;
    @Mock private Profile mOriginalProfile;
    @Mock private Tracker mTracker;
    @Mock private ShoppingService mShoppingService;
    @Mock private IdentityServicesProvider mIdentityServicesProvider;
    @Mock private IdentityManager mIdentityManager;
    @Mock private FaviconHelperJni mFaviconHelperJni;
    @Mock private ImageServiceBridge.Natives mImageServiceBridgeJni;
    @Mock private CommerceFeatureUtils.Natives mCommerceFeatureUtilsJni;
    @Mock private PriceTrackingUtils.Natives mPriceTrackingUtilsJni;
    @Captor private ArgumentCaptor<Runnable> mModelLoadedCaptor;

    private Activity mActivity;
    private SettableNullableObservableSupplier<BookmarkModel> mBookmarkModelSupplier;
    private TabBookmarker mTabBookmarker;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mBookmarkModelSupplier = ObservableSuppliers.createNullable(mBookmarkModel);
        mTabBookmarker = createTabBookmarker(mBottomSheetController, mSnackbarManager);
    }

    private TabBookmarker createTabBookmarker(
            BottomSheetController bottomSheetController, SnackbarManager snackbarManager) {
        return new TabBookmarker(
                mActivity,
                mBookmarkModelSupplier,
                () -> bottomSheetController,
                () -> snackbarManager,
                mBookmarkManagerOpener,
                () -> mPriceDropNotificationManager,
                () -> false,
                mSaveBookmarkOfflineCallback);
    }

    private FakeBookmarkModel setUpFakeBookmarkModel(boolean withUserPrefs) {
        if (withUserPrefs) {
            UserPrefs.setPrefServiceForTesting(mOriginalProfile, PrefService.createForTesting());
            doReturn(mOriginalProfile).when(mProfile).getOriginalProfile();
        }
        FakeBookmarkModel fakeModel = spy(FakeBookmarkModel.createModel());
        BookmarkModel.setInstanceForTesting(fakeModel);
        mBookmarkModelSupplier.set(fakeModel);
        return fakeModel;
    }

    private void setUpSaveFlowDeps() {
        ShoppingServiceFactory.setShoppingServiceForTesting(mShoppingService);
        IdentityServicesProvider.setInstanceForTests(mIdentityServicesProvider);
        FaviconHelperJni.setInstanceForTesting(mFaviconHelperJni);
        ImageServiceBridgeJni.setInstanceForTesting(mImageServiceBridgeJni);
        CommerceFeatureUtilsJni.setInstanceForTesting(mCommerceFeatureUtilsJni);
        PriceTrackingUtilsJni.setInstanceForTesting(mPriceTrackingUtilsJni);
        doReturn(1L).when(mFaviconHelperJni).init();
        doReturn(mIdentityManager).when(mIdentityServicesProvider).getIdentityManager(any());
    }

    private View setUpDesktopPopupDeps() {
        ShoppingServiceFactory.setShoppingServiceForTesting(mShoppingService);
        FaviconHelperJni.setInstanceForTesting(mFaviconHelperJni);
        ImageServiceBridgeJni.setInstanceForTesting(mImageServiceBridgeJni);
        PriceTrackingUtilsJni.setInstanceForTesting(mPriceTrackingUtilsJni);
        doReturn(1L).when(mFaviconHelperJni).init();
        View anchorView = new View(mActivity);
        mActivity.setContentView(anchorView);
        return anchorView;
    }

    private BookmarkId addExistingBookmark(FakeBookmarkModel fakeModel, String title, GURL url) {
        return fakeModel.addBookmark(fakeModel.getDefaultBookmarkFolder(), 0, title, url);
    }

    private void assertPopupShowing() {
        PopupWindow popup =
                Shadows.shadowOf(RuntimeEnvironment.getApplication()).getLatestPopupWindow();
        assertNotNull(popup);
        assertTrue(popup.isShowing());
    }

    private void verifyPriceTrackingEnabled(BookmarkId bookmarkId) {
        verify(mPriceTrackingUtilsJni)
                .setPriceTrackingStateForBookmark(
                        eq(mProfile),
                        eq(bookmarkId.getId()),
                        /* enabled= */ eq(true),
                        /* callback= */ any(),
                        /* bookmarkCreatedForPriceTracking= */ eq(false));
    }

    private Tab createMockTab(String title, String url) {
        Tab tab = mock(Tab.class);
        doReturn(mProfile).when(tab).getProfile();
        doReturn(false).when(tab).isClosing();
        doReturn(true).when(tab).isInitialized();
        doReturn(title).when(tab).getTitle();
        doReturn(new GURL(url)).when(tab).getOriginalUrl();
        return tab;
    }

    @Test
    public void testPriceTracking_nullTabOrBookmarkModel_noOp() {
        mTabBookmarker.startOrModifyPriceTracking(/* currentTab= */ null, /* anchorView= */ null);
        mTabBookmarker.showPriceTrackingManagePopup(/* currentTab= */ null, new View(mActivity));
        mBookmarkModelSupplier.set(null);
        mTabBookmarker.startOrModifyPriceTracking(mTab, /* anchorView= */ null);
        mTabBookmarker.showPriceTrackingManagePopup(mTab, new View(mActivity));

        verifyNoInteractions(mBookmarkModel, mBottomSheetController, mBookmarkManagerOpener);
    }

    @Test
    public void testAddOrEditBookmarkAndReadingList_nullOrEmptyInput_noOp() {
        mTabBookmarker.addOrEditBookmark(/* tabToBookmark= */ (Tab) null, /* anchorView= */ null);
        mTabBookmarker.addToReadingList(/* tabToAdd= */ (Tab) null);
        mTabBookmarker.addOrEditBookmark(Collections.emptyList());

        verifyNoInteractions(mBookmarkModel);
    }

    @Test
    public void testAddOrEditBookmark_deferredModelLoadWithNullTabInList_noOp() {
        when(mBookmarkModel.isEditBookmarksEnabled()).thenReturn(true);

        mTabBookmarker.addOrEditBookmark(Collections.singletonList(null));

        verify(mBookmarkModel).finishLoadingBookmarkModel(mModelLoadedCaptor.capture());
        mModelLoadedCaptor.getValue().run();
        verify(mBookmarkModel, never()).getUserBookmarkIdForTab(any());
        verifyNoInteractions(mSaveBookmarkOfflineCallback);
    }

    @Test
    public void testAddOrEditBookmark_deferredModelLoadWithNullSuppliers_noOp() {
        when(mBookmarkModel.isEditBookmarksEnabled()).thenReturn(true);

        TabBookmarker nullSheetBookmarker =
                createTabBookmarker(/* bottomSheetController= */ null, mSnackbarManager);
        nullSheetBookmarker.addOrEditBookmark(mTab, /* anchorView= */ null);
        verify(mBookmarkModel).finishLoadingBookmarkModel(mModelLoadedCaptor.capture());
        mModelLoadedCaptor.getValue().run();

        TabBookmarker nullSnackbarBookmarker =
                createTabBookmarker(mBottomSheetController, /* snackbarManager= */ null);
        nullSnackbarBookmarker.addOrEditBookmark(mTab, /* anchorView= */ null);
        verify(mBookmarkModel, times(2)).finishLoadingBookmarkModel(mModelLoadedCaptor.capture());
        mModelLoadedCaptor.getValue().run();

        verify(mBookmarkModel, never()).getUserBookmarkIdForTab(any());
        verifyNoInteractions(mSaveBookmarkOfflineCallback);
    }

    @Test
    public void testAddOrEditBookmark_deferredModelLoadWithClosingOrUninitializedTab_noOp() {
        when(mBookmarkModel.isEditBookmarksEnabled()).thenReturn(true);

        Tab closingTab = mock(Tab.class);
        when(closingTab.isClosing()).thenReturn(true);
        mTabBookmarker.addOrEditBookmark(closingTab, /* anchorView= */ null);
        verify(mBookmarkModel).finishLoadingBookmarkModel(mModelLoadedCaptor.capture());
        mModelLoadedCaptor.getValue().run();

        Tab uninitializedTab = mock(Tab.class);
        when(uninitializedTab.isClosing()).thenReturn(false);
        when(uninitializedTab.isInitialized()).thenReturn(false);
        mTabBookmarker.addOrEditBookmark(uninitializedTab, /* anchorView= */ null);
        verify(mBookmarkModel, times(2)).finishLoadingBookmarkModel(mModelLoadedCaptor.capture());
        mModelLoadedCaptor.getValue().run();

        Tab validTab = mock(Tab.class);
        when(validTab.isClosing()).thenReturn(false);
        when(validTab.isInitialized()).thenReturn(true);
        mTabBookmarker.addOrEditBookmark(List.of(validTab, closingTab));
        verify(mBookmarkModel, times(3)).finishLoadingBookmarkModel(mModelLoadedCaptor.capture());
        mModelLoadedCaptor.getValue().run();

        verify(mBookmarkModel, never()).getUserBookmarkIdForTab(closingTab);
        verify(mBookmarkModel, never()).getUserBookmarkIdForTab(uninitializedTab);
        verifyNoInteractions(
                mBottomSheetController, mSnackbarManager, mSaveBookmarkOfflineCallback);
    }

    @Test
    public void testAddOrEditBookmark_newBookmark_savesAndTriggersOfflineCallback() {
        FakeBookmarkModel fakeModel = setUpFakeBookmarkModel(/* withUserPrefs= */ true);
        setUpSaveFlowDeps();
        Tab tab = createMockTab("Example", "https://example.com");
        BookmarkId defaultFolder = fakeModel.getDefaultBookmarkFolder();
        int initialCount = fakeModel.getChildCount(defaultFolder);

        mTabBookmarker.addOrEditBookmark(tab, /* anchorView= */ null);

        List<BookmarkId> children = fakeModel.getChildIds(defaultFolder);
        assertEquals(initialCount + 1, children.size());
        verify(mBottomSheetController).requestShowContent(any(), anyBoolean());
        verify(mSaveBookmarkOfflineCallback).accept(children.get(initialCount), tab);
    }

    @Test
    public void testAddOrEditBookmark_existingBookmark_opensEditAndSkipsOfflineCallback() {
        FakeBookmarkModel fakeModel = setUpFakeBookmarkModel(/* withUserPrefs= */ false);
        BookmarkId existingId =
                addExistingBookmark(fakeModel, "Example", new GURL("https://example.com"));
        Tab tab = mock(Tab.class);
        doReturn(mProfile).when(tab).getProfile();
        doReturn(false).when(tab).isClosing();
        doReturn(true).when(tab).isInitialized();
        doReturn(existingId).when(fakeModel).getUserBookmarkIdForTab(tab);

        mTabBookmarker.addOrEditBookmark(tab, /* anchorView= */ null);

        verify(mBookmarkManagerOpener).startEditActivity(mActivity, mProfile, existingId);
        verifyNoInteractions(mBottomSheetController, mSaveBookmarkOfflineCallback);
    }

    @Test
    public void testAddToReadingList_singleTab_createsReadingListItemAndSavesOffline() {
        FakeBookmarkModel fakeModel = setUpFakeBookmarkModel(/* withUserPrefs= */ true);
        setUpSaveFlowDeps();
        Tab tab = createMockTab("Article", "https://example.com/article");

        mTabBookmarker.addToReadingList(tab);

        List<BookmarkId> children = fakeModel.getChildIds(fakeModel.getDefaultReadingListFolder());
        assertEquals(1, children.size());
        assertEquals(BookmarkType.READING_LIST, children.get(0).getType());
        verify(mBottomSheetController).requestShowContent(any(), anyBoolean());
        verify(mSaveBookmarkOfflineCallback).accept(children.get(0), tab);
    }

    @Test
    public void testAddToReadingList_multipleTabs_createsItemsAndSavesOffline() {
        FakeBookmarkModel fakeModel = setUpFakeBookmarkModel(/* withUserPrefs= */ true);
        TrackerFactory.setTrackerForTests(mTracker);
        Tab tab1 = createMockTab("Article 1", "https://example.com/1");
        Tab tab2 = createMockTab("Article 2", "https://example.com/2");

        mTabBookmarker.addToReadingList(List.of(tab1, tab2));

        List<BookmarkId> children = fakeModel.getChildIds(fakeModel.getDefaultReadingListFolder());
        assertEquals(2, children.size());
        verify(mSnackbarManager).showSnackbar(any());
        verify(mTracker).notifyEvent(EventConstants.READ_LATER_ARTICLE_SAVED);
        verify(mSaveBookmarkOfflineCallback).accept(children.get(0), tab1);
        verify(mSaveBookmarkOfflineCallback).accept(children.get(1), tab2);
    }

    @Test
    public void testAddOrEditBookmark_multipleTabs_createsNewBookmarksAndSavesOffline() {
        FakeBookmarkModel fakeModel = setUpFakeBookmarkModel(/* withUserPrefs= */ true);
        GURL existingUrl = new GURL("https://existing.com");
        BookmarkId existingId = addExistingBookmark(fakeModel, "Existing", existingUrl);
        Tab existingTab = createMockTab("Existing", "https://existing.com");
        Tab newTab = createMockTab("New", "https://new.com");
        doReturn(existingId).when(fakeModel).getUserBookmarkIdForTab(existingTab);

        mTabBookmarker.addOrEditBookmark(List.of(existingTab, newTab));

        ArgumentCaptor<BookmarkId> existingTabSavedId = ArgumentCaptor.forClass(BookmarkId.class);
        ArgumentCaptor<BookmarkId> newTabSavedId = ArgumentCaptor.forClass(BookmarkId.class);
        verify(mSnackbarManager).showSnackbar(any());
        verify(mSaveBookmarkOfflineCallback).accept(existingTabSavedId.capture(), eq(existingTab));
        verify(mSaveBookmarkOfflineCallback).accept(newTabSavedId.capture(), eq(newTab));
        assertNotNull(existingTabSavedId.getValue());
        assertNotNull(newTabSavedId.getValue());
        assertNotEquals(existingId, existingTabSavedId.getValue());
        assertNotEquals(existingId, newTabSavedId.getValue());
        assertNotEquals(existingTabSavedId.getValue(), newTabSavedId.getValue());
    }

    @Test
    public void testStartOrModifyPriceTracking_notBookmarked_delegatesToAddOrEditBookmark() {
        FakeBookmarkModel fakeModel = setUpFakeBookmarkModel(/* withUserPrefs= */ true);
        setUpSaveFlowDeps();
        Tab tab = createMockTab("Product", "https://shop.example.com");
        BookmarkId defaultFolder = fakeModel.getDefaultBookmarkFolder();
        int initialCount = fakeModel.getChildCount(defaultFolder);

        mTabBookmarker.startOrModifyPriceTracking(tab, /* anchorView= */ null);

        List<BookmarkId> children = fakeModel.getChildIds(defaultFolder);
        assertEquals(initialCount + 1, children.size());
        BookmarkId createdId = children.get(initialCount);
        verify(fakeModel, atLeastOnce()).finishLoadingBookmarkModel(any());
        verify(mBottomSheetController).requestShowContent(any(), anyBoolean());
        verify(mSaveBookmarkOfflineCallback).accept(createdId, tab);
        verifyPriceTrackingEnabled(createdId);
    }

    @Test
    public void testStartOrModifyPriceTracking_existingBookmark_showsSaveFlowWithoutModelLoad() {
        FakeBookmarkModel fakeModel = FakeBookmarkModel.createModel();
        BookmarkId existingId =
                addExistingBookmark(fakeModel, "Product", new GURL("https://shop.example.com"));
        BookmarkModel.setInstanceForTesting(fakeModel);
        setUpSaveFlowDeps();
        doReturn(mProfile).when(mTab).getProfile();
        doReturn(mOriginalProfile).when(mProfile).getOriginalProfile();
        when(mBookmarkModel.getUserBookmarkIdForTab(mTab)).thenReturn(existingId);

        mTabBookmarker.startOrModifyPriceTracking(mTab, /* anchorView= */ null);

        verify(mBookmarkModel, never()).finishLoadingBookmarkModel(any());
        verify(mBottomSheetController).requestShowContent(any(), anyBoolean());
        verifyNoInteractions(mSaveBookmarkOfflineCallback);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_POPUP)
    public void testShowPriceTrackingManagePopup_notBookmarked_delegatesToAddOrEditBookmark() {
        FakeBookmarkModel fakeModel = setUpFakeBookmarkModel(/* withUserPrefs= */ true);
        View anchorView = setUpDesktopPopupDeps();
        Tab tab = createMockTab("Product", "https://shop.example.com");
        BookmarkId defaultFolder = fakeModel.getDefaultBookmarkFolder();
        int initialCount = fakeModel.getChildCount(defaultFolder);

        mTabBookmarker.showPriceTrackingManagePopup(tab, anchorView);

        List<BookmarkId> children = fakeModel.getChildIds(defaultFolder);
        assertEquals(initialCount + 1, children.size());
        BookmarkId createdId = children.get(initialCount);
        verify(fakeModel, atLeastOnce()).finishLoadingBookmarkModel(any());
        verify(mSaveBookmarkOfflineCallback).accept(createdId, tab);
        verifyPriceTrackingEnabled(createdId);
        assertPopupShowing();
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_POPUP)
    public void testShowPriceTrackingManagePopup_existingBookmark_showsManagePopup() {
        FakeBookmarkModel fakeModel = FakeBookmarkModel.createModel();
        BookmarkId existingId =
                addExistingBookmark(fakeModel, "Product", new GURL("https://shop.example.com"));
        BookmarkModel.setInstanceForTesting(fakeModel);
        View anchorView = setUpDesktopPopupDeps();
        doAnswer(
                        invocation -> {
                            invocation.<Callback<Boolean>>getArgument(2).onResult(true);
                            return null;
                        })
                .when(mPriceTrackingUtilsJni)
                .isBookmarkPriceTracked(any(), anyLong(), any());
        doReturn(mProfile).when(mTab).getProfile();
        when(mBookmarkModel.getUserBookmarkIdForTab(mTab)).thenReturn(existingId);

        mTabBookmarker.showPriceTrackingManagePopup(mTab, anchorView);

        verify(mBookmarkModel, never()).finishLoadingBookmarkModel(any());
        verify(mPriceTrackingUtilsJni, never())
                .setPriceTrackingStateForBookmark(
                        any(), anyLong(), anyBoolean(), any(), anyBoolean());
        assertPopupShowing();
    }

    @Test
    public void testShouldUseBookmarkPopup_disabledByDefault() {
        assertFalse(mTabBookmarker.shouldUseBookmarkPopup());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_POPUP)
    public void testShouldUseBookmarkPopup_enabledOnTablet() {
        assertTrue(mTabBookmarker.shouldUseBookmarkPopup());
    }
}
