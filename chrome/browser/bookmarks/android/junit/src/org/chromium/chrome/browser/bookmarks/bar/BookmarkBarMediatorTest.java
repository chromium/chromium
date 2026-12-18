// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks.bar;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.mockingDetails;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.res.Resources;
import android.graphics.Point;
import android.view.KeyEvent;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.View;
import android.view.View.OnTouchListener;
import android.view.ViewConfiguration;
import android.widget.FrameLayout;

import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;
import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.Spy;
import org.mockito.invocation.Invocation;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.bookmarks.BookmarkManagerOpener;
import org.chromium.chrome.browser.bookmarks.BookmarkModel;
import org.chromium.chrome.browser.bookmarks.BookmarkOpener;
import org.chromium.chrome.browser.bookmarks.FakeBookmarkModel;
import org.chromium.chrome.browser.bookmarks.R;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarContextMenuMetrics.BookmarkBarContextMenuGesture;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarItemsProvider.ObservationId;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils.BookmarkBarClickModifier;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils.BookmarkBarClickType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.page_image_service.ImageServiceBridgeJni;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.ui.favicon.FaviconHelperJni;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkItem;
import org.chromium.components.bookmarks.BookmarkType;
import org.chromium.components.browser_ui.widget.TestRecyclerViewAdapter;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.listmenu.ListItemType;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.listmenu.ListMenuSubmenuItemProperties;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;
import org.chromium.ui.util.ClickWithMetaStateCallback;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.List;
import java.util.Objects;
import java.util.concurrent.TimeUnit;
import java.util.function.Supplier;

@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CUT_COPY_PASTE)
@DisableFeatures({
    ChromeFeatureList.ANDROID_BOOKMARK_BAR_UI_CONTROLLER,
    ChromeFeatureList.BOOKMARKS_BAR_NTP,
    ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_LAYOUT,
    ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_DIALOG
})
public class BookmarkBarMediatorTest {
    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private PropertyModel mPropertyModel;
    @Mock private ModelList mItemsModel;
    @Mock private PropertyModel mAllBookmarksButtonModel;
    @Mock private Profile mProfile;
    @Mock private BookmarkOpener mBookmarkOpener;
    @Mock private BookmarkManagerOpener mBookmarkManagerOpener;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private BookmarkBarItemsLayoutManager mLayoutManager;
    @Mock private BookmarkBarPopupCoordinator mPopupCoordinator;
    @Mock private Tab mTab;
    @Mock private UserPrefsJni mUserPrefsJni;
    @Spy private PrefService mPrefService = PrefService.createForTesting();
    @Mock private ImageServiceBridgeJni mImageServiceBridgeJni;
    @Mock private FaviconHelperJni mFaviconHelperJni;
    @Mock private ActivityWindowAndroid mWindowAndroid;
    @Captor private ArgumentCaptor<ClickWithMetaStateCallback> mClickCallbackCaptor;
    @Captor private ArgumentCaptor<Runnable> mRunnableCaptor;
    @Captor private ArgumentCaptor<Snackbar> mSnackbarCaptor;
    @Captor private ArgumentCaptor<ListItem> mListItemCaptor;
    @Captor private ArgumentCaptor<ModelList> mMenuModelCaptor;
    @Captor private ArgumentCaptor<Callback<Boolean>> mCanPasteCallbackCaptor;

    private final SettableNonNullObservableSupplier<Boolean> mItemsOverflowSupplier =
            ObservableSuppliers.createNonNull(false);
    private Activity mActivity;
    private BookmarkBar mBookmarkBarView;
    private RecyclerView mItemsRecyclerView;
    private BookmarkBarMediator mMediator;
    private FakeBookmarkModel mBookmarkModel;
    private SettableNonNullObservableSupplier<Profile> mProfileSupplier;

    @Before
    public void setUp() {
        FaviconHelperJni.setInstanceForTesting(mFaviconHelperJni);
        doReturn(1L).when(mFaviconHelperJni).init();
        ImageServiceBridgeJni.setInstanceForTesting(mImageServiceBridgeJni);
        mProfileSupplier = ObservableSuppliers.createNonNull(mProfile);
        mActivityScenarioRule.getScenario().onActivity((activity) -> mActivity = activity);
        mBookmarkBarView =
                (BookmarkBar) LayoutInflater.from(mActivity).inflate(R.layout.bookmark_bar, null);
        mItemsRecyclerView = mBookmarkBarView.findViewById(R.id.bookmark_bar_items_container);
        mItemsRecyclerView.setLayoutManager(
                new LinearLayoutManager(
                        mActivity, LinearLayoutManager.HORIZONTAL, /* reverseLayout= */ false));
        mItemsRecyclerView.setAdapter(TestRecyclerViewAdapter.withFixedSizeItems(1, 100, 100));
        mActivity.setContentView(mBookmarkBarView);
        RobolectricUtil.runAllBackgroundAndUi();

        mBookmarkModel = FakeBookmarkModel.createModel();
        mBookmarkModel.setEditBookmarksEnabled(/* enabled= */ true);
        BookmarkModel.setInstanceForTesting(mBookmarkModel);
        when(mLayoutManager.getItemsOverflowSupplier()).thenReturn(mItemsOverflowSupplier);

        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        when(mUserPrefsJni.get(mProfile)).thenReturn(mPrefService);
        UserPrefsJni.setInstanceForTesting(mUserPrefsJni);
        IncognitoUtils.setEnabledForTesting(/* enabled= */ true);

        mMediator =
                new BookmarkBarMediator(
                        mActivity,
                        mWindowAndroid,
                        /* chromeAndroidTaskSupplier= */ new OneshotSupplierImpl<>(),
                        mAllBookmarksButtonModel,
                        mItemsModel,
                        mLayoutManager,
                        mPropertyModel,
                        mProfileSupplier,
                        /* currentTabSupplier= */ () -> mTab,
                        mBookmarkOpener,
                        ObservableSuppliers.createNonNull(mBookmarkManagerOpener),
                        () -> mSnackbarManager,
                        () -> mModalDialogManager,
                        mItemsRecyclerView,
                        mBookmarkBarView,
                        mPopupCoordinator,
                        ObservableSuppliers.createNonNull(false));
    }

    @After
    public void tearDown() throws Exception {
        UserPrefsJni.setInstanceForTesting(null);
        mMediator.destroy();
        assertNull(mMediator.getFolderIconBitmapForTesting());
    }

    // Tests the behavior of mFolderIconBitmap.
    @Test
    public void testFolderIconBitmap() throws Exception {
        // Create a new folder inside the bookmarks bar.
        BookmarkId desktopFolderId = mBookmarkModel.getDesktopFolderId();
        BookmarkId rootFolderId = mBookmarkModel.addFolder(desktopFolderId, 0, "Root Folder");

        // Add a child folder to the root folder to ensure the caching logic is triggered.
        mBookmarkModel.addFolder(rootFolderId, 0, "Child Folder");

        assertNull("Cache should be empty initially.", mMediator.getFolderIconBitmapForTesting());

        // Trigger #createListItemForBookmarkFolder, which populates the mFolderIconBitmap cache.
        mMediator.buildMenuModelListForFolder(mBookmarkModel, rootFolderId);

        assertNotNull("Cache should be populated.", mMediator.getFolderIconBitmapForTesting());

        // Destroy behavior is tested in #tearDown.
    }

    @Test
    public void testBuildMenuModelListForFolder_createsCorrectStructure() {
        // Setup a nested folder structure: F1 -> (L1, F2 -> L2)
        BookmarkId f1 = mBookmarkModel.addFolder(mBookmarkModel.getDesktopFolderId(), 0, "F1");
        mBookmarkModel.addBookmark(f1, 0, "L1", JUnitTestGURLs.URL_1);
        BookmarkId f2 = mBookmarkModel.addFolder(f1, 1, "F2");
        mBookmarkModel.addBookmark(f2, 0, "L2", JUnitTestGURLs.URL_2);

        // Build the model list for the top-level folder F1.
        ModelList modelList = mMediator.buildMenuModelListForFolder(mBookmarkModel, f1);

        // Verify the structure of the top-level menu.
        assertEquals("Top-level menu should have two items (L1, F2).", 2, modelList.size());

        // Verify the first item (L1).
        ListItem l1ListItem = modelList.get(0);
        assertEquals(ListItemType.MENU_ITEM, l1ListItem.type);
        assertEquals("L1", l1ListItem.model.get(ListMenuItemProperties.TITLE));
        assertEquals(
                Resources.ID_NULL,
                l1ListItem.model.get(ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID));

        // Verify the second item (F2), which should be a submenu.
        ListItem f2ListItem = modelList.get(1);
        assertEquals(ListItemType.MENU_ITEM_WITH_SUBMENU, f2ListItem.type);
        assertEquals("F2", f2ListItem.model.get(ListMenuItemProperties.TITLE));
        assertEquals(
                R.color.default_icon_color_tint_list,
                f2ListItem.model.get(ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID));

        // Verify the structure of the submenu.
        List<ListItem> submenuItems =
                f2ListItem.model.get(ListMenuSubmenuItemProperties.SUBMENU_PROVIDER).get();
        assertNotNull("Submenu items list should not be null.", submenuItems);
        assertEquals("Submenu should have one item (L2).", 1, submenuItems.size());

        // Verify the item in the submenu (L2).
        ListItem l2ListItem = submenuItems.get(0);
        assertEquals(ListItemType.MENU_ITEM, l2ListItem.type);
        assertEquals("L2", l2ListItem.model.get(ListMenuItemProperties.TITLE));
    }

    @Test
    public void testBuildMenuModelListForFolder_buildsSubmenusLazily() {
        // F1 -> (L1, F2 -> (L2, F3 -> (L3, L4)))
        BookmarkId f1 =
                mBookmarkModel.addFolder(mBookmarkModel.getDesktopFolderId(), /* index= */ 0, "F1");
        mBookmarkModel.addBookmark(f1, /* index= */ 0, "L1", JUnitTestGURLs.URL_1);
        BookmarkId f2 = mBookmarkModel.addFolder(f1, /* index= */ 1, "F2");
        mBookmarkModel.addBookmark(f2, /* index= */ 0, "L2", JUnitTestGURLs.URL_2);
        BookmarkId f3 = mBookmarkModel.addFolder(f2, /* index= */ 1, "F3");
        mBookmarkModel.addBookmark(f3, /* index= */ 0, "L3", JUnitTestGURLs.URL_3);
        mBookmarkModel.addBookmark(f3, /* index= */ 1, "L4", JUnitTestGURLs.URL_1);
        // Let the posted profile observer create the image fetcher.
        RobolectricUtil.runAllBackgroundAndUi();
        clearInvocations(mFaviconHelperJni);

        // Opening F1 only fetches favicons for its direct leaf child.
        ModelList modelList = mMediator.buildMenuModelListForFolder(mBookmarkModel, f1);
        assertEquals(1, countFaviconFetches());

        // Opening F2's submenu fetches favicons for L2 only.
        clearInvocations(mFaviconHelperJni);
        Supplier<List<ListItem>> f2Submenu =
                modelList.get(1).model.get(ListMenuSubmenuItemProperties.SUBMENU_PROVIDER);
        List<ListItem> f2Items = f2Submenu.get();
        assertEquals(2, f2Items.size());
        assertEquals(1, countFaviconFetches());

        // Reopening returns the same items without fetching again.
        clearInvocations(mFaviconHelperJni);
        assertSame(f2Items, f2Submenu.get());
        assertEquals(0, countFaviconFetches());

        // F3 is built only when its own submenu opens.
        List<ListItem> f3Items =
                f2Items.get(1).model.get(ListMenuSubmenuItemProperties.SUBMENU_PROVIDER).get();
        assertEquals(2, f3Items.size());
        assertEquals(2, countFaviconFetches());
    }

    @Test
    public void testBuildMenuModelListForFolder_deletedSubfolderShowsEmptySubmenu() {
        BookmarkId f1 =
                mBookmarkModel.addFolder(mBookmarkModel.getDesktopFolderId(), /* index= */ 0, "F1");
        BookmarkId f2 = mBookmarkModel.addFolder(f1, /* index= */ 0, "F2");
        mBookmarkModel.addBookmark(f2, /* index= */ 0, "L1", JUnitTestGURLs.URL_1);
        FakeBookmarkModel model = spy(mBookmarkModel);
        ModelList modelList = mMediator.buildMenuModelListForFolder(model, f1);

        // F2 is deleted (e.g. by sync) while F1's popup is still open. Native GetChildIds
        // dereferences the node without a null check, so it must not be called for F2.
        mBookmarkModel.deleteBookmark(f2);
        List<ListItem> f2Items =
                modelList.get(0).model.get(ListMenuSubmenuItemProperties.SUBMENU_PROVIDER).get();

        verify(model, never()).getChildIds(f2);
        assertEquals(1, f2Items.size());
        assertEquals(
                mActivity.getString(R.string.bookmarks_bar_empty_message),
                f2Items.get(0).model.get(ListMenuItemProperties.TITLE));
    }

    @Test
    public void testBuildMenuModelListForFolder_skipsSubmenuAfterDestroyOrProfileSwap() {
        BookmarkId f1 =
                mBookmarkModel.addFolder(mBookmarkModel.getDesktopFolderId(), /* index= */ 0, "F1");
        BookmarkId f2 = mBookmarkModel.addFolder(f1, /* index= */ 0, "F2");
        mBookmarkModel.addFolder(f2, /* index= */ 0, "F3");
        FakeBookmarkModel model = spy(mBookmarkModel);
        Supplier<List<ListItem>> submenuBeforeSwap =
                mMediator
                        .buildMenuModelListForFolder(model, f1)
                        .get(0)
                        .model
                        .get(ListMenuSubmenuItemProperties.SUBMENU_PROVIDER);

        // Swapping profiles invalidates the captured submenu provider.
        mProfileSupplier.set(mock(Profile.class));
        assertTrue(submenuBeforeSwap.get().isEmpty());
        verify(model, never()).getChildIds(f2);

        // Destroying the mediator also suppresses late submenu opens and avoids reallocating
        // mFolderIconBitmap for nested child folders.
        Supplier<List<ListItem>> submenuBeforeDestroy =
                mMediator
                        .buildMenuModelListForFolder(model, f1)
                        .get(0)
                        .model
                        .get(ListMenuSubmenuItemProperties.SUBMENU_PROVIDER);
        mMediator.destroy();
        assertTrue(submenuBeforeDestroy.get().isEmpty());
        verify(model, never()).getChildIds(f2);
        assertNull(mMediator.getFolderIconBitmapForTesting());
    }

    @Test
    public void testBuildMenuModelListForFolder_Incognito() {
        when(mProfile.isOffTheRecord()).thenReturn(true);
        BookmarkId f1 =
                mBookmarkModel.addFolder(mBookmarkModel.getDesktopFolderId(), /* index= */ 0, "F1");
        mBookmarkModel.addBookmark(f1, /* index= */ 0, "L1", JUnitTestGURLs.URL_1);

        ModelList modelList = mMediator.buildMenuModelListForFolder(mBookmarkModel, f1);
        assertEquals(1, modelList.size());
        assertEquals(
                R.style.TextAppearance_DensityAdaptive_TextLarge_Primary_Baseline_Light,
                modelList.get(0).model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void testBuildMenuModelListFromIds_showsOnlyHiddenItems() {
        // Create 5 bookmarks in the desktop folder.
        BookmarkId desktopFolder = mBookmarkModel.getDesktopFolderId();
        mBookmarkModel.addBookmark(desktopFolder, 0, "Visible 1", JUnitTestGURLs.URL_1);
        mBookmarkModel.addBookmark(desktopFolder, 1, "Visible 2", JUnitTestGURLs.URL_2);
        mBookmarkModel.addBookmark(desktopFolder, 2, "Hidden 1", JUnitTestGURLs.URL_3);
        mBookmarkModel.addBookmark(desktopFolder, 3, "Hidden 2", JUnitTestGURLs.URL_1);
        mBookmarkModel.addBookmark(desktopFolder, 4, "Hidden 3", JUnitTestGURLs.URL_2);

        // Get the full list of all 5 bookmark IDs.
        List<BookmarkId> allItemIds = mBookmarkModel.getChildIds(desktopFolder);

        when(mLayoutManager.getFirstHiddenItemPosition()).thenReturn(2);

        // The first 2 items are visible, so the hidden items start at index 2.
        int firstHiddenIndex = mLayoutManager.getFirstHiddenItemPosition();
        List<BookmarkId> hiddenItemIds = allItemIds.subList(firstHiddenIndex, allItemIds.size());

        // Call #buildMenuModelListFromIds with the list of hidden item IDs.
        ModelList hiddenItemsModel =
                mMediator.buildMenuModelListFromIds(mBookmarkModel, hiddenItemIds);

        assertEquals("The model should only contain the hidden items.", 3, hiddenItemsModel.size());
        assertEquals(
                "The first item in the model should be the first hidden bookmark.",
                "Hidden 1",
                hiddenItemsModel.get(0).model.get(ListMenuItemProperties.TITLE));
        assertEquals(
                "The last item in the model should be the last hidden bookmark.",
                "Hidden 3",
                hiddenItemsModel.get(2).model.get(ListMenuItemProperties.TITLE));
    }

    @Test
    public void testOnThemeChanged_UpdatesAllBookmarksButton() {
        // Stub the iterator on the mock mItemsModel to prevent a NullPointerException.
        // This test doesn't care about the model list, only the "All Bookmarks" button.
        when(mItemsModel.iterator()).thenReturn(new ArrayList<ListItem>().iterator());

        // Call onThemeChanged for Incognito.
        mMediator.onThemeChanged(/* isIncognito= */ true, BrandedColorScheme.INCOGNITO);

        // Verify the "All Bookmarks" button model was updated for incognito.
        verify(mAllBookmarksButtonModel)
                .set(
                        BookmarkBarButtonProperties.ICON_TINT_LIST_ID,
                        R.color.default_icon_color_light_tint_list);
        verify(mAllBookmarksButtonModel)
                .set(
                        BookmarkBarButtonProperties.TEXT_APPEARANCE_ID,
                        R.style.TextAppearance_TextMediumThick_Secondary_Baseline_Light);
        verify(mAllBookmarksButtonModel)
                .set(
                        BookmarkBarButtonProperties.BACKGROUND_DRAWABLE_ID,
                        R.drawable.bookmark_bar_ripple_baseline);
    }

    @Test
    public void testOnThemeChanged_ThemeChangedFirstAndThenAnItemIsAdded() {
        // Since we are adding an item after #onThemeChanged is called, the for-loop inside
        // #onThemeChanged will be skipped.
        when(mItemsModel.iterator()).thenReturn(new ArrayList<ListItem>().iterator());

        // 1. Call onThemeChanged for Incognito. This saves the light theme to the Mediator's state
        // variables.
        mMediator.onThemeChanged(/* isIncognito= */ true, BrandedColorScheme.INCOGNITO);

        // 2. Create a new folder inside the bookmarks bar.
        BookmarkId folderId =
                mBookmarkModel.addFolder(mBookmarkModel.getDesktopFolderId(), 0, "Folder");

        // 3. Trigger #createListItemFor, which should now use the light theme saved in 1.
        PropertyModel itemModel = addBookmarkBarItem(folderId);

        assertEquals(
                "New item should have the light text style",
                R.style.TextAppearance_TextMediumThick_Secondary_Baseline_Light,
                itemModel.get(BookmarkBarButtonProperties.TEXT_APPEARANCE_ID));

        assertEquals(
                "New folder item should have the light icon tint",
                R.color.default_icon_color_light_tint_list,
                itemModel.get(BookmarkBarButtonProperties.ICON_TINT_LIST_ID));

        assertEquals(
                "New item should have the baseline background",
                R.drawable.bookmark_bar_ripple_baseline,
                itemModel.get(BookmarkBarButtonProperties.BACKGROUND_DRAWABLE_ID));
    }

    @Test
    public void testOnBookmarkItemClick_MiddleClick() {
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        mBookmarkModel.getDesktopFolderId(), 0, "Bookmark", JUnitTestGURLs.URL_1);
        ClickWithMetaStateCallback clickCallback = captureClickCallbackForBarItem(bookmarkId);

        var clickWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        BookmarkBarUtils.BOOKMARK_BAR_CLICK, BookmarkBarClickType.BOOKMARK_BAR_URL);
        var modifierWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        BookmarkBarUtils.BOOKMARK_BAR_CLICK_MODIFIER,
                        BookmarkBarClickModifier.MIDDLE_CLICK);

        // Simulate middle click
        clickCallback.onClickWithMeta(0, MotionEvent.BUTTON_TERTIARY);

        clickWatcher.assertExpected();
        modifierWatcher.assertExpected();

        verify(mBookmarkOpener)
                .openBookmarksInNewTabs(
                        eq(List.of(bookmarkId)),
                        eq(false),
                        eq(TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND));
    }

    @Test
    public void testOnBookmarkItemClick_CtrlShiftClick() {
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        mBookmarkModel.getDesktopFolderId(),
                        /* index= */ 0,
                        "Bookmark",
                        JUnitTestGURLs.URL_1);

        captureClickCallbackForBarItem(bookmarkId)
                .onClickWithMeta(
                        KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON, /* buttonState= */ 0);

        verify(mBookmarkOpener)
                .openBookmarksInNewTabs(
                        eq(List.of(bookmarkId)),
                        eq(/* incognito= */ false),
                        eq(TabLaunchType.FROM_CHROME_UI));
    }

    @Test
    public void testOnBookmarkItemClick_MiddleShiftClick() {
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        mBookmarkModel.getDesktopFolderId(),
                        /* index= */ 0,
                        "Bookmark",
                        JUnitTestGURLs.URL_1);

        captureClickCallbackForBarItem(bookmarkId)
                .onClickWithMeta(KeyEvent.META_SHIFT_ON, MotionEvent.BUTTON_TERTIARY);

        verify(mBookmarkOpener)
                .openBookmarksInNewTabs(
                        eq(List.of(bookmarkId)),
                        eq(/* incognito= */ false),
                        eq(TabLaunchType.FROM_CHROME_UI));
    }

    @Test
    public void testOnBookmarkItemClick_Click() {
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        mBookmarkModel.getDesktopFolderId(), 0, "Bookmark", JUnitTestGURLs.URL_1);
        ClickWithMetaStateCallback clickCallback = captureClickCallbackForBarItem(bookmarkId);

        var clickWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        BookmarkBarUtils.BOOKMARK_BAR_CLICK, BookmarkBarClickType.BOOKMARK_BAR_URL);
        var modifierWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        BookmarkBarUtils.BOOKMARK_BAR_CLICK_MODIFIER,
                        BookmarkBarClickModifier.NO_MODIFIER);

        clickCallback.onClickWithMeta(0, 0);

        clickWatcher.assertExpected();
        modifierWatcher.assertExpected();

        verify(mBookmarkOpener).openBookmarkInCurrentTab(eq(bookmarkId), eq(false));
    }

    @Test
    public void testOnBookmarkItemClick_Folder_Click() {
        BookmarkId folderId =
                mBookmarkModel.addFolder(mBookmarkModel.getDesktopFolderId(), 0, "Folder");
        ClickWithMetaStateCallback clickCallback = captureClickCallbackForBarItem(folderId);

        View itemView = mItemsRecyclerView.findViewHolderForAdapterPosition(0).itemView;

        var clickWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        BookmarkBarUtils.BOOKMARK_BAR_CLICK,
                        BookmarkBarClickType.BOOKMARK_BAR_FOLDER);
        var modifierWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        BookmarkBarUtils.BOOKMARK_BAR_CLICK_MODIFIER,
                        BookmarkBarClickModifier.NO_MODIFIER);

        clickCallback.onClickWithMeta(0, 0);

        clickWatcher.assertExpected();
        modifierWatcher.assertExpected();

        verify(mPopupCoordinator)
                .showFolderItemsPopup(eq(itemView), any(ModelList.class), eq(false));
    }

    @Test
    public void testOnBookmarkItemClick_Folder_MiddleClick() {
        BookmarkId folderId =
                mBookmarkModel.addFolder(mBookmarkModel.getDesktopFolderId(), 0, "Folder");
        mBookmarkModel.addBookmark(folderId, 0, "Bookmark", JUnitTestGURLs.URL_1);
        ClickWithMetaStateCallback clickCallback = captureClickCallbackForBarItem(folderId);

        var clickWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        BookmarkBarUtils.BOOKMARK_BAR_CLICK,
                        BookmarkBarClickType.BOOKMARK_BAR_FOLDER);
        var modifierWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        BookmarkBarUtils.BOOKMARK_BAR_CLICK_MODIFIER,
                        BookmarkBarClickModifier.MIDDLE_CLICK);

        // Simulate middle click on folder item
        clickCallback.onClickWithMeta(0, MotionEvent.BUTTON_TERTIARY);

        clickWatcher.assertExpected();
        modifierWatcher.assertExpected();

        verify(mBookmarkOpener)
                .openFolderBookmarksInNewTabs(
                        eq(folderId), eq(false), eq(TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND));
    }

    @Test
    public void testOnBookmarkItemClick_Folder_MiddleShiftClick() {
        BookmarkId folderId =
                mBookmarkModel.addFolder(
                        mBookmarkModel.getDesktopFolderId(), /* index= */ 0, "Folder");
        mBookmarkModel.addBookmark(folderId, /* index= */ 0, "Bookmark", JUnitTestGURLs.URL_1);

        captureClickCallbackForBarItem(folderId)
                .onClickWithMeta(KeyEvent.META_SHIFT_ON, MotionEvent.BUTTON_TERTIARY);

        verify(mBookmarkOpener)
                .openFolderBookmarksInNewTabs(
                        eq(folderId), eq(/* incognito= */ false), eq(TabLaunchType.FROM_CHROME_UI));
    }

    @Test
    public void testOnBookmarkItemClick_Folder_NullAnchorView_NoMetrics() {
        BookmarkId folderId =
                mBookmarkModel.addFolder(mBookmarkModel.getDesktopFolderId(), 0, "Folder");
        ClickWithMetaStateCallback clickCallback = captureClickCallbackForBarItem(folderId);

        var clickWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(BookmarkBarUtils.BOOKMARK_BAR_CLICK)
                        .expectNoRecords(BookmarkBarUtils.BOOKMARK_BAR_CLICK_MODIFIER)
                        .build();

        // Clear adapter so findViewHolderForAdapterPosition returns null.
        mItemsRecyclerView.setAdapter(null);

        clickCallback.onClickWithMeta(0, 0);

        clickWatcher.assertExpected();
        verify(mPopupCoordinator, never()).showFolderItemsPopup(any(), any(), anyBoolean());
    }

    @Test
    public void testPopupMenuItemTouchListener_MiddleClickConsumed() {
        BookmarkId desktopFolderId = mBookmarkModel.getDesktopFolderId();
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        desktopFolderId, 0, "Popup Bookmark", JUnitTestGURLs.URL_1);

        ModelList modelList =
                mMediator.buildMenuModelListForFolder(mBookmarkModel, desktopFolderId);
        ListItem listItem = modelList.get(0);
        OnTouchListener touchListener = listItem.model.get(ListMenuItemProperties.TOUCH_LISTENER);

        View placeholderView = new View(mActivity);

        // Simulate ACTION_DOWN
        MotionEvent downEvent = mock(MotionEvent.class);
        when(downEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_DOWN);
        when(downEvent.getButtonState()).thenReturn(MotionEvent.BUTTON_TERTIARY);
        assertTrue(touchListener.onTouch(placeholderView, downEvent));

        // Simulate ACTION_BUTTON_RELEASE with BUTTON_TERTIARY
        MotionEvent releaseEvent = mock(MotionEvent.class);
        when(releaseEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_BUTTON_RELEASE);
        when(releaseEvent.getActionButton()).thenReturn(MotionEvent.BUTTON_TERTIARY);
        assertTrue(touchListener.onTouch(placeholderView, releaseEvent));

        verifyNoInteractions(mBookmarkOpener);
    }

    @Test
    public void testPopupMenuItemGenericMotion_MiddleClick() {
        BookmarkId desktopFolderId = mBookmarkModel.getDesktopFolderId();
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        desktopFolderId, 0, "Popup Bookmark", JUnitTestGURLs.URL_1);

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        BookmarkBarUtils.BOOKMARK_BAR_CLICK_MODIFIER,
                        BookmarkBarClickModifier.MIDDLE_CLICK);

        assertTrue(middleReleaseOnFirstPopupItem(desktopFolderId, /* metaState= */ 0));

        histogramWatcher.assertExpected();

        verify(mBookmarkOpener)
                .openBookmarksInNewTabs(
                        eq(List.of(bookmarkId)),
                        eq(false),
                        eq(TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND));
    }

    @Test
    public void testPopupMenuItemGenericMotion_MiddleShiftClick() {
        BookmarkId desktopFolderId = mBookmarkModel.getDesktopFolderId();
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        desktopFolderId, /* index= */ 0, "Popup Bookmark", JUnitTestGURLs.URL_1);

        assertTrue(middleReleaseOnFirstPopupItem(desktopFolderId, KeyEvent.META_SHIFT_ON));

        verify(mBookmarkOpener)
                .openBookmarksInNewTabs(
                        eq(List.of(bookmarkId)),
                        eq(/* incognito= */ false),
                        eq(TabLaunchType.FROM_CHROME_UI));
        verify(mPopupCoordinator).dismiss();
    }

    @Test
    public void testPopupMenuItemClickListener_CtrlClick_Url() {
        BookmarkId desktopFolderId = mBookmarkModel.getDesktopFolderId();
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        desktopFolderId, 0, "Popup Bookmark", JUnitTestGURLs.URL_1);

        ModelList modelList =
                mMediator.buildMenuModelListForFolder(mBookmarkModel, desktopFolderId);
        ListItem listItem = modelList.get(0);

        // Simulate Ctrl Key active in Touch events to fake state
        MotionEvent downEvent = mock(MotionEvent.class);
        when(downEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_DOWN);
        when(downEvent.getMetaState()).thenReturn(KeyEvent.META_CTRL_ON);
        listItem.model
                .get(ListMenuItemProperties.TOUCH_LISTENER)
                .onTouch(new View(mActivity), downEvent);

        View.OnClickListener listener = listItem.model.get(ListMenuItemProperties.CLICK_LISTENER);
        listener.onClick(new View(mActivity));

        verify(mBookmarkOpener)
                .openBookmarksInNewTabs(
                        eq(List.of(bookmarkId)),
                        eq(false),
                        eq(TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND));
    }

    @Test
    public void testPopupMenuItemClickListener_CtrlClick_Folder() {
        BookmarkId desktopFolderId = mBookmarkModel.getDesktopFolderId();
        BookmarkId folderId = mBookmarkModel.addFolder(desktopFolderId, 0, "Test Folder");
        mBookmarkModel.addBookmark(folderId, 0, "B1", JUnitTestGURLs.URL_1);
        mBookmarkModel.addBookmark(folderId, 0, "B2", JUnitTestGURLs.URL_2);

        ModelList modelList =
                mMediator.buildMenuModelListForFolder(mBookmarkModel, desktopFolderId);
        ListItem listItem = modelList.get(0); // Should be the Test Folder

        // Simulate Ctrl Key active
        MotionEvent downEvent = mock(MotionEvent.class);
        when(downEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_DOWN);
        when(downEvent.getMetaState()).thenReturn(KeyEvent.META_CTRL_ON);
        listItem.model
                .get(ListMenuItemProperties.TOUCH_LISTENER)
                .onTouch(new View(mActivity), downEvent);

        View.OnClickListener listener = listItem.model.get(ListMenuItemProperties.CLICK_LISTENER);
        listener.onClick(new View(mActivity));

        // Expect it to bulk-open the children URLs
        verify(mBookmarkOpener)
                .openFolderBookmarksInNewTabs(
                        eq(folderId), eq(false), eq(TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND));
    }

    @Test
    public void testPopupMenuItemClickListener_ShiftClick_Url() {
        BookmarkId desktopFolderId = mBookmarkModel.getDesktopFolderId();
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        desktopFolderId, 0, "Popup Bookmark", JUnitTestGURLs.URL_1);

        ModelList modelList =
                mMediator.buildMenuModelListForFolder(mBookmarkModel, desktopFolderId);
        ListItem listItem = modelList.get(0);

        // Simulate Shift Key active in Touch events to fake state
        MotionEvent downEvent = mock(MotionEvent.class);
        when(downEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_DOWN);
        when(downEvent.getMetaState()).thenReturn(KeyEvent.META_SHIFT_ON);
        listItem.model
                .get(ListMenuItemProperties.TOUCH_LISTENER)
                .onTouch(new View(mActivity), downEvent);

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        BookmarkBarUtils.BOOKMARK_BAR_CLICK_MODIFIER,
                        BookmarkBarClickModifier.SHIFT);

        View.OnClickListener listener = listItem.model.get(ListMenuItemProperties.CLICK_LISTENER);
        listener.onClick(new View(mActivity));

        histogramWatcher.assertExpected();

        verify(mBookmarkOpener).openBookmarksInNewWindow(eq(List.of(bookmarkId)), eq(false));
        verify(mPopupCoordinator).dismiss();
    }

    @Test
    public void testPopupMenuItemClickListener_ShiftClick_Folder() {
        BookmarkId desktopFolderId = mBookmarkModel.getDesktopFolderId();
        BookmarkId folderId = mBookmarkModel.addFolder(desktopFolderId, 0, "Test Folder");
        mBookmarkModel.addBookmark(folderId, 0, "B1", JUnitTestGURLs.URL_1);

        ModelList modelList =
                mMediator.buildMenuModelListForFolder(mBookmarkModel, desktopFolderId);
        ListItem listItem = modelList.get(0); // Should be the Test Folder

        // Simulate Shift Key active
        MotionEvent downEvent = mock(MotionEvent.class);
        when(downEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_DOWN);
        when(downEvent.getMetaState()).thenReturn(KeyEvent.META_SHIFT_ON);
        listItem.model
                .get(ListMenuItemProperties.TOUCH_LISTENER)
                .onTouch(new View(mActivity), downEvent);

        var histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        BookmarkBarUtils.BOOKMARK_BAR_CLICK_MODIFIER,
                        BookmarkBarClickModifier.SHIFT);

        View.OnClickListener listener = listItem.model.get(ListMenuItemProperties.CLICK_LISTENER);
        listener.onClick(new View(mActivity));

        histogramWatcher.assertExpected();

        // For folders, Shift click should just do regular click (no new window, no new tabs, no
        // dismiss)
        verify(mBookmarkOpener, never()).openBookmarksInNewWindow(any(), anyBoolean());
        verify(mBookmarkOpener, never()).openFolderBookmarksInNewTabs(any(), anyBoolean(), any());
        verify(mPopupCoordinator, never()).dismiss();
    }

    @Test
    public void testPopupMenuItemTouchListener_PrimaryClickNotConsumed() {
        BookmarkId desktopFolderId = mBookmarkModel.getDesktopFolderId();
        mBookmarkModel.addBookmark(desktopFolderId, 0, "Popup Bookmark", JUnitTestGURLs.URL_1);

        ModelList modelList =
                mMediator.buildMenuModelListForFolder(mBookmarkModel, desktopFolderId);
        ListItem listItem = modelList.get(0);
        OnTouchListener touchListener = listItem.model.get(ListMenuItemProperties.TOUCH_LISTENER);

        View placeholderView = new View(mActivity);

        // Simulate ACTION_DOWN with primary button (or touch).
        MotionEvent downEvent = mock(MotionEvent.class);
        when(downEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_DOWN);
        when(downEvent.getButtonState()).thenReturn(MotionEvent.BUTTON_PRIMARY);

        assertFalse(
                "ACTION_DOWN for primary click should not be consumed so tooltips can work",
                touchListener.onTouch(placeholderView, downEvent));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testEmptySpaceRightClick_ContextMenuEnabled() {
        BookmarkBar.EmptySpaceContextMenuCallback callback =
                mBookmarkBarView.getEmptySpaceContextMenuCallbackForTesting();
        assertNotNull(callback);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                "Bookmarks.BookmarkBar.ContextMenu.EmptySpace.RightClick.Opened",
                                true)
                        .build();

        callback.onContextMenuTriggered(100f, 200f, BookmarkBarContextMenuGesture.RIGHT_CLICK);

        verify(mPopupCoordinator)
                .showContextMenuPopup(
                        any(), eq(mBookmarkBarView), eq(new Point(100, 200)), eq(false));
        histogramWatcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testEmptySpaceRightClick_ContextMenuDisabled() {
        BookmarkBar.EmptySpaceContextMenuCallback callback =
                mBookmarkBarView.getEmptySpaceContextMenuCallbackForTesting();
        assertNotNull(callback);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                "Bookmarks.BookmarkBar.ContextMenu.EmptySpace.RightClick.Opened")
                        .build();

        callback.onContextMenuTriggered(100f, 200f, BookmarkBarContextMenuGesture.RIGHT_CLICK);

        verify(mPopupCoordinator, never()).showContextMenuPopup(any(), any(), any(), anyBoolean());
        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testEmptySpaceLongClick_ContextMenuEnabled() {
        BookmarkBar.EmptySpaceContextMenuCallback callback =
                mBookmarkBarView.getEmptySpaceContextMenuCallbackForTesting();
        assertNotNull(callback);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                "Bookmarks.BookmarkBar.ContextMenu.EmptySpace.LongPress.Opened",
                                true)
                        .build();

        callback.onContextMenuTriggered(100f, 200f, BookmarkBarContextMenuGesture.LONG_PRESS);

        verify(mPopupCoordinator)
                .showContextMenuPopup(
                        any(), eq(mBookmarkBarView), eq(new Point(100, 200)), eq(false));
        histogramWatcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testEmptySpaceLongClick_ContextMenuDisabled() {
        BookmarkBar.EmptySpaceContextMenuCallback callback =
                mBookmarkBarView.getEmptySpaceContextMenuCallbackForTesting();
        assertNotNull(callback);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                "Bookmarks.BookmarkBar.ContextMenu.EmptySpace.LongPress.Opened")
                        .build();

        callback.onContextMenuTriggered(100f, 200f, BookmarkBarContextMenuGesture.LONG_PRESS);

        verify(mPopupCoordinator, never()).showContextMenuPopup(any(), any(), any(), anyBoolean());
        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testBookmarkItemRightClick_ContextMenuEnabled() {
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        mBookmarkModel.getDesktopFolderId(), 0, "Bookmark", JUnitTestGURLs.URL_1);
        ClickWithMetaStateCallback clickCallback = captureClickCallbackForBarItem(bookmarkId);

        View itemView = mItemsRecyclerView.findViewHolderForAdapterPosition(0).itemView;

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                "Bookmarks.BookmarkBar.ContextMenu.BookmarkBarItem"
                                        + ".RightClick.Opened",
                                true)
                        .build();

        clickCallback.onClickWithMeta(0, MotionEvent.BUTTON_SECONDARY);

        verify(mPopupCoordinator).showContextMenuPopup(any(), eq(itemView), any(), eq(false));
        histogramWatcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testBookmarkItemRightClick_ContextMenuDisabled() {
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        mBookmarkModel.getDesktopFolderId(), 0, "Bookmark", JUnitTestGURLs.URL_1);
        ClickWithMetaStateCallback clickCallback = captureClickCallbackForBarItem(bookmarkId);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                "Bookmarks.BookmarkBar.ContextMenu.BookmarkBarItem"
                                        + ".RightClick.Opened")
                        .build();

        clickCallback.onClickWithMeta(0, MotionEvent.BUTTON_SECONDARY);

        verify(mPopupCoordinator, never()).showContextMenuPopup(any(), any(), any(), anyBoolean());
        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testBookmarkItemLongClick_ContextMenuEnabled() {
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        mBookmarkModel.getDesktopFolderId(), 0, "Bookmark", JUnitTestGURLs.URL_1);
        PropertyModel itemModel = addBookmarkBarItem(bookmarkId);

        View.OnLongClickListener longClickListener =
                itemModel.get(BookmarkBarButtonProperties.LONG_CLICK_LISTENER);
        assertNotNull(longClickListener);

        View itemView = mItemsRecyclerView.findViewHolderForAdapterPosition(0).itemView;

        Callback<Point> pointCallback = itemModel.get(BookmarkBarButtonProperties.POINT_CALLBACK);
        assertNotNull(pointCallback);
        pointCallback.onResult(new Point(10, 20));

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                "Bookmarks.BookmarkBar.ContextMenu.BookmarkBarItem"
                                        + ".LongPress.Opened",
                                true)
                        .build();

        assertTrue(longClickListener.onLongClick(itemView));

        verify(mPopupCoordinator)
                .showContextMenuPopup(any(), eq(itemView), eq(new Point(10, 20)), eq(false));
        histogramWatcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testBookmarkItemLongClick_ContextMenuDisabled() {
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        mBookmarkModel.getDesktopFolderId(), 0, "Bookmark", JUnitTestGURLs.URL_1);
        PropertyModel itemModel = addBookmarkBarItem(bookmarkId);

        View.OnLongClickListener longClickListener =
                itemModel.get(BookmarkBarButtonProperties.LONG_CLICK_LISTENER);
        assertNotNull(longClickListener);

        View itemView = mItemsRecyclerView.findViewHolderForAdapterPosition(0).itemView;

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                "Bookmarks.BookmarkBar.ContextMenu.BookmarkBarItem"
                                        + ".LongPress.Opened")
                        .build();

        assertFalse(longClickListener.onLongClick(itemView));

        verify(mPopupCoordinator, never()).showContextMenuPopup(any(), any(), any(), anyBoolean());
        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testPopupMenuItemRightClickListener_ContextMenuEnabled() {
        BookmarkId desktopFolderId = mBookmarkModel.getDesktopFolderId();
        mBookmarkModel.addBookmark(desktopFolderId, 0, "Popup Bookmark", JUnitTestGURLs.URL_1);

        ModelList modelList =
                mMediator.buildMenuModelListForFolder(mBookmarkModel, desktopFolderId);
        ListItem listItem = modelList.get(0);
        View placeholderView = createAttachedView();

        MotionEvent downEvent = mock(MotionEvent.class);
        when(downEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_DOWN);
        when(downEvent.getButtonState()).thenReturn(MotionEvent.BUTTON_SECONDARY);
        when(downEvent.getX()).thenReturn(50f);
        when(downEvent.getY()).thenReturn(60f);

        OnTouchListener touchListener = listItem.model.get(ListMenuItemProperties.TOUCH_LISTENER);
        assertNotNull(touchListener);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                "Bookmarks.BookmarkBar.ContextMenu.PopupItem.RightClick.Opened",
                                true)
                        .build();

        assertTrue(touchListener.onTouch(placeholderView, downEvent));

        verify(mPopupCoordinator)
                .showContextMenuPopup(any(), eq(placeholderView), eq(new Point(50, 60)), eq(false));
        histogramWatcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testPopupMenuItemRightClickListener_ContextMenuDisabled() {
        BookmarkId desktopFolderId = mBookmarkModel.getDesktopFolderId();
        mBookmarkModel.addBookmark(desktopFolderId, 0, "Popup Bookmark", JUnitTestGURLs.URL_1);

        ModelList modelList =
                mMediator.buildMenuModelListForFolder(mBookmarkModel, desktopFolderId);
        ListItem listItem = modelList.get(0);
        View placeholderView = createAttachedView();

        MotionEvent downEvent = mock(MotionEvent.class);
        when(downEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_DOWN);
        when(downEvent.getButtonState()).thenReturn(MotionEvent.BUTTON_SECONDARY);
        when(downEvent.getX()).thenReturn(50f);
        when(downEvent.getY()).thenReturn(60f);

        OnTouchListener touchListener = listItem.model.get(ListMenuItemProperties.TOUCH_LISTENER);
        assertNotNull(touchListener);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                "Bookmarks.BookmarkBar.ContextMenu.PopupItem.RightClick.Opened")
                        .build();

        assertFalse(touchListener.onTouch(placeholderView, downEvent));

        verify(mPopupCoordinator, never()).showContextMenuPopup(any(), any(), any(), anyBoolean());
        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testPopupMenuItemLongClickListener_ContextMenuEnabled() {
        BookmarkId desktopFolderId = mBookmarkModel.getDesktopFolderId();
        mBookmarkModel.addBookmark(desktopFolderId, 0, "Popup Bookmark", JUnitTestGURLs.URL_1);

        ModelList modelList =
                mMediator.buildMenuModelListForFolder(mBookmarkModel, desktopFolderId);
        ListItem listItem = modelList.get(0);
        View placeholderView = createAttachedView();

        MotionEvent downEvent = mock(MotionEvent.class);
        when(downEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_DOWN);
        when(downEvent.getX()).thenReturn(50f);
        when(downEvent.getY()).thenReturn(60f);

        OnTouchListener touchListener = listItem.model.get(ListMenuItemProperties.TOUCH_LISTENER);
        assertNotNull(touchListener);
        touchListener.onTouch(placeholderView, downEvent);

        View.OnLongClickListener longClickListener =
                listItem.model.get(ListMenuItemProperties.LONG_CLICK_LISTENER);
        assertNotNull(longClickListener);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord(
                                "Bookmarks.BookmarkBar.ContextMenu.PopupItem.LongPress.Opened",
                                true)
                        .build();

        assertTrue(longClickListener.onLongClick(placeholderView));

        verify(mPopupCoordinator)
                .showContextMenuPopup(any(), eq(placeholderView), eq(new Point(50, 60)), eq(false));
        histogramWatcher.assertExpected();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testPopupMenuItemLongClickListener_ContextMenuDisabled() {
        BookmarkId desktopFolderId = mBookmarkModel.getDesktopFolderId();
        mBookmarkModel.addBookmark(desktopFolderId, 0, "Popup Bookmark", JUnitTestGURLs.URL_1);

        ModelList modelList =
                mMediator.buildMenuModelListForFolder(mBookmarkModel, desktopFolderId);
        ListItem listItem = modelList.get(0);
        View placeholderView = createAttachedView();

        View.OnLongClickListener longClickListener =
                listItem.model.get(ListMenuItemProperties.LONG_CLICK_LISTENER);
        assertNotNull(longClickListener);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                "Bookmarks.BookmarkBar.ContextMenu.PopupItem.LongPress.Opened")
                        .build();

        assertFalse(longClickListener.onLongClick(placeholderView));

        verify(mPopupCoordinator, never()).showContextMenuPopup(any(), any(), any(), anyBoolean());
        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_OpenInNewTab() {
        BookmarkId id = new BookmarkId(1, BookmarkType.NORMAL);

        mMediator.openInNewTab(id);

        verify(mBookmarkOpener)
                .openBookmarksInNewTabs(
                        eq(List.of(id)), eq(false), eq(TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_OpenInNewWindow() {
        BookmarkId id = new BookmarkId(1, BookmarkType.NORMAL);

        mMediator.openInNewWindow(id);

        verify(mBookmarkOpener).openBookmarksInNewWindow(eq(List.of(id)), eq(false));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_OpenInNewWindow_Incognito() {
        doReturn(/* toBeReturned= */ true).when(mProfile).isOffTheRecord();
        BookmarkId id = new BookmarkId(/* id= */ 1, BookmarkType.NORMAL);
        List<BookmarkId> ids = List.of(id, new BookmarkId(/* id= */ 2, BookmarkType.NORMAL));

        mMediator.openInNewWindow(id);
        verify(mBookmarkOpener)
                .openBookmarksInNewWindow(eq(List.of(id)), /* incognito= */ eq(true));

        mMediator.openBookmarksInNewWindow(ids);
        verify(mBookmarkOpener).openBookmarksInNewWindow(eq(ids), /* incognito= */ eq(true));

        mMediator.openFolderInNewWindow(id);
        verify(mBookmarkOpener).openFolderBookmarksInNewWindow(eq(id), /* incognito= */ eq(true));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_OpenInIncognitoWindow() {
        BookmarkId id = new BookmarkId(1, BookmarkType.NORMAL);

        mMediator.openInIncognitoWindow(id);

        verify(mBookmarkOpener).openBookmarksInNewWindow(eq(List.of(id)), eq(true));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_OpenBookmarksInNewTabs() {
        BookmarkId id1 = new BookmarkId(1, BookmarkType.NORMAL);
        BookmarkId id2 = new BookmarkId(2, BookmarkType.NORMAL);
        List<BookmarkId> ids = List.of(id1, id2);

        mMediator.openBookmarksInNewTabs(ids);

        verify(mBookmarkOpener)
                .openBookmarksInNewTabs(
                        eq(ids), eq(false), eq(TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_OpenBookmarksInNewWindow() {
        BookmarkId id1 = new BookmarkId(1, BookmarkType.NORMAL);
        BookmarkId id2 = new BookmarkId(2, BookmarkType.NORMAL);
        List<BookmarkId> ids = List.of(id1, id2);

        mMediator.openBookmarksInNewWindow(ids);

        verify(mBookmarkOpener).openBookmarksInNewWindow(eq(ids), eq(false));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_OpenBookmarksInIncognitoWindow() {
        BookmarkId id1 = new BookmarkId(1, BookmarkType.NORMAL);
        BookmarkId id2 = new BookmarkId(2, BookmarkType.NORMAL);
        List<BookmarkId> ids = List.of(id1, id2);

        mMediator.openBookmarksInIncognitoWindow(ids);

        verify(mBookmarkOpener).openBookmarksInNewWindow(eq(ids), eq(true));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_OpenBookmarksInNewTabGroup() {
        BookmarkId id1 = new BookmarkId(1, BookmarkType.NORMAL);
        BookmarkId id2 = new BookmarkId(2, BookmarkType.NORMAL);
        List<BookmarkId> ids = List.of(id1, id2);
        String title = "Test Group Title";

        mMediator.openBookmarksInNewTabGroup(ids, title);

        verify(mBookmarkOpener).openBookmarksInNewTabGroup(eq(ids), eq(false), eq(title));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_OpenFolderInNewTabs() {
        BookmarkId folderId = new BookmarkId(1, BookmarkType.NORMAL);

        mMediator.openFolderInNewTabs(folderId);

        verify(mBookmarkOpener)
                .openFolderBookmarksInNewTabs(
                        eq(folderId), eq(false), eq(TabLaunchType.FROM_BOOKMARK_BAR_BACKGROUND));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_OpenFolderInNewWindow() {
        BookmarkId folderId = new BookmarkId(1, BookmarkType.NORMAL);

        mMediator.openFolderInNewWindow(folderId);

        verify(mBookmarkOpener).openFolderBookmarksInNewWindow(eq(folderId), eq(false));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_OpenFolderInIncognitoWindow() {
        BookmarkId folderId = new BookmarkId(1, BookmarkType.NORMAL);

        mMediator.openFolderInIncognitoWindow(folderId);

        verify(mBookmarkOpener).openFolderBookmarksInNewWindow(eq(folderId), eq(true));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_OpenFolderInNewTabGroup() {
        BookmarkId folderId = new BookmarkId(1, BookmarkType.NORMAL);
        String title = "Test Group Title";

        mMediator.openFolderInNewTabGroup(folderId, title);

        verify(mBookmarkOpener)
                .openFolderBookmarksInNewTabGroup(eq(folderId), eq(false), eq(title));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_EditBookmark() {
        BookmarkId id = new BookmarkId(1, BookmarkType.NORMAL);

        mMediator.editBookmark(id);

        verify(mBookmarkManagerOpener).startEditActivity(eq(mActivity), eq(mProfile), eq(id));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_MoveBookmark() {
        BookmarkId id = new BookmarkId(1, BookmarkType.NORMAL);

        mMediator.moveBookmark(id);

        verify(mBookmarkManagerOpener)
                .startFolderPickerActivity(eq(mActivity), eq(mProfile), eq(id));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_DeleteBookmark() {
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        mBookmarkModel.getDesktopFolderId(),
                        0,
                        "Bookmark to Delete",
                        JUnitTestGURLs.URL_1);

        RobolectricUtil.runAllBackgroundAndUi();
        mMediator.deleteBookmark(bookmarkId);

        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        Snackbar snackbar = mSnackbarCaptor.getValue();
        assertNotNull(snackbar);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_CopyAndPasteAfterBookmark() {
        BookmarkId parentId = mBookmarkModel.getDesktopFolderId();
        BookmarkId firstId =
                mBookmarkModel.addBookmark(parentId, /* index= */ 0, "First", JUnitTestGURLs.URL_1);
        BookmarkId secondId =
                mBookmarkModel.addBookmark(
                        parentId, /* index= */ 1, "Second", JUnitTestGURLs.URL_2);

        mMediator.copyBookmark(firstId);
        mMediator.pasteBookmark(parentId, firstId);

        List<BookmarkId> children = mBookmarkModel.getChildIds(parentId);
        assertEquals(3, children.size());
        assertEquals(firstId, children.get(0));
        assertEquals(secondId, children.get(2));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_PasteEnabledStateReflectsClipboard() {
        BookmarkId barId = mBookmarkModel.getDesktopFolderId();
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(barId, /* index= */ 0, "Bookmark", JUnitTestGURLs.URL_1);
        BookmarkBar.EmptySpaceContextMenuCallback callback =
                mBookmarkBarView.getEmptySpaceContextMenuCallbackForTesting();

        callback.onContextMenuTriggered(100f, 200f, BookmarkBarContextMenuGesture.RIGHT_CLICK);
        verify(mPopupCoordinator)
                .showContextMenuPopup(mMenuModelCaptor.capture(), any(), any(), eq(false));
        assertFalse(findPasteItemEnabled(mMenuModelCaptor.getValue()));

        mMediator.copyBookmark(bookmarkId);
        callback.onContextMenuTriggered(100f, 200f, BookmarkBarContextMenuGesture.RIGHT_CLICK);
        verify(mPopupCoordinator, times(2))
                .showContextMenuPopup(mMenuModelCaptor.capture(), any(), any(), eq(false));
        assertTrue(findPasteItemEnabled(mMenuModelCaptor.getValue()));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_PasteAppendFallbackAndGuards() {
        BookmarkModel spyModel = spy(mBookmarkModel);
        BookmarkModel.setInstanceForTesting(spyModel);
        BookmarkId barId = spyModel.getDesktopFolderId();
        BookmarkId firstId =
                spyModel.addBookmark(barId, /* index= */ 0, "First", JUnitTestGURLs.URL_1);
        BookmarkId anchorId =
                spyModel.addBookmark(barId, /* index= */ 1, "Anchor", JUnitTestGURLs.URL_2);
        BookmarkId folderId = spyModel.addFolder(barId, /* index= */ 2, "Temp");
        BookmarkId existingChildId =
                spyModel.addBookmark(folderId, /* index= */ 0, "Existing", JUnitTestGURLs.URL_3);

        // Null insertAfterId and deleted anchor both append after existing children; cut removes.
        mMediator.cutBookmark(firstId);
        assertNull(spyModel.getBookmarkById(firstId));
        mMediator.pasteBookmark(folderId, /* insertAfterId= */ null);
        List<BookmarkId> folderChildren = spyModel.getChildIds(folderId);
        assertEquals(2, folderChildren.size());
        assertEquals(existingChildId, folderChildren.get(0));

        spyModel.deleteBookmark(anchorId);
        mMediator.pasteBookmark(barId, anchorId);
        List<BookmarkId> barChildren = spyModel.getChildIds(barId);
        assertEquals(2, barChildren.size());
        assertEquals(folderId, barChildren.get(0));

        // Deleted parent folder short-circuits before querying children or pasting.
        spyModel.deleteBookmark(folderId);
        clearInvocations(spyModel);
        mMediator.pasteBookmark(folderId, existingChildId);
        verify(spyModel, never()).getChildIds(folderId);
        verify(spyModel, never()).pasteFromClipboard(eq(folderId), anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_IncognitoCopyAndCutForwardIsOffTheRecord() {
        BookmarkModel spyModel = spy(mBookmarkModel);
        BookmarkModel.setInstanceForTesting(spyModel);
        when(mProfile.isOffTheRecord()).thenReturn(true);
        BookmarkId bookmarkId =
                spyModel.addBookmark(
                        spyModel.getDesktopFolderId(), 0, "Secret", JUnitTestGURLs.URL_1);

        mMediator.copyBookmark(bookmarkId);
        verify(spyModel).copyToClipboard(bookmarkId, /* isOffTheRecord= */ true);
        mMediator.cutBookmark(bookmarkId);
        verify(spyModel).cutToClipboard(bookmarkId, /* isOffTheRecord= */ true);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_AsyncCanPasteCancelledOnDismissDoesNotShowOrRecord() {
        BookmarkModel spyModel = spy(mBookmarkModel);
        BookmarkModel.setInstanceForTesting(spyModel);
        doNothing().when(spyModel).canPasteFromClipboard(any(), mCanPasteCallbackCaptor.capture());

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                "Bookmarks.BookmarkBar.ContextMenu.EmptySpace.RightClick.Opened")
                        .build();

        mBookmarkBarView
                .getEmptySpaceContextMenuCallbackForTesting()
                .onContextMenuTriggered(100f, 200f, BookmarkBarContextMenuGesture.RIGHT_CLICK);
        mMediator.dismissPopupMenu();
        mCanPasteCallbackCaptor.getValue().onResult(true);

        verify(mPopupCoordinator, never()).showContextMenuPopup(any(), any(), any(), anyBoolean());
        histogramWatcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_AsyncCanPasteCancelledOnHideAndDestroy() {
        BookmarkModel spyModel = spy(mBookmarkModel);
        BookmarkModel.setInstanceForTesting(spyModel);
        doNothing().when(spyModel).canPasteFromClipboard(any(), mCanPasteCallbackCaptor.capture());

        BookmarkBar.EmptySpaceContextMenuCallback callback =
                mBookmarkBarView.getEmptySpaceContextMenuCallbackForTesting();
        callback.onContextMenuTriggered(100f, 200f, BookmarkBarContextMenuGesture.RIGHT_CLICK);
        mMediator.setVisibility(false);
        mCanPasteCallbackCaptor.getValue().onResult(true);

        mMediator.setVisibility(true);
        callback.onContextMenuTriggered(100f, 200f, BookmarkBarContextMenuGesture.RIGHT_CLICK);
        mMediator.destroy();
        mCanPasteCallbackCaptor.getValue().onResult(true);

        verify(mPopupCoordinator, never()).showContextMenuPopup(any(), any(), any(), anyBoolean());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_CanPasteParentIdAndNullDesktopFolder() {
        BookmarkModel spyModel = spy(mBookmarkModel);
        BookmarkModel.setInstanceForTesting(spyModel);
        BookmarkId barId = spyModel.getDesktopFolderId();
        BookmarkId urlId = spyModel.addBookmark(barId, /* index= */ 0, "URL", JUnitTestGURLs.URL_1);
        BookmarkId folderId = spyModel.addFolder(barId, /* index= */ 1, "Folder");
        mMediator.copyBookmark(urlId);

        ModelList items = mMediator.buildMenuModelListForFolder(spyModel, barId);
        View anchor = createAttachedView();
        items.get(0).model.get(ListMenuItemProperties.LONG_CLICK_LISTENER).onLongClick(anchor);
        verify(spyModel).canPasteFromClipboard(eq(barId), any());
        verify(mPopupCoordinator)
                .showContextMenuPopup(mMenuModelCaptor.capture(), eq(anchor), any(), eq(false));
        assertTrue(findPasteItemEnabled(mMenuModelCaptor.getValue()));

        clearInvocations(spyModel, mPopupCoordinator);
        items.get(1).model.get(ListMenuItemProperties.LONG_CLICK_LISTENER).onLongClick(anchor);
        verify(spyModel).canPasteFromClipboard(eq(folderId), any());

        clearInvocations(spyModel, mPopupCoordinator);
        mBookmarkModel.setAreAccountBookmarkFoldersActive(true);
        BookmarkId accountBarId = spyModel.getAccountDesktopFolderId();
        mBookmarkBarView
                .getEmptySpaceContextMenuCallbackForTesting()
                .onContextMenuTriggered(100f, 200f, BookmarkBarContextMenuGesture.RIGHT_CLICK);
        verify(spyModel).canPasteFromClipboard(eq(accountBarId), any());

        clearInvocations(spyModel, mPopupCoordinator);
        doReturn(null).when(spyModel).getAccountDesktopFolderId();
        doReturn(null).when(spyModel).getDesktopFolderId();
        mBookmarkBarView
                .getEmptySpaceContextMenuCallbackForTesting()
                .onContextMenuTriggered(100f, 200f, BookmarkBarContextMenuGesture.RIGHT_CLICK);
        verify(spyModel, never()).canPasteFromClipboard(any(), any());
        verify(mPopupCoordinator, never()).showContextMenuPopup(any(), any(), any(), anyBoolean());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_DetachedAnchorUpfrontDoesNotProbeOrShow() {
        BookmarkModel spyModel = spy(mBookmarkModel);
        BookmarkModel.setInstanceForTesting(spyModel);
        BookmarkId desktopFolderId = spyModel.getDesktopFolderId();
        spyModel.addBookmark(desktopFolderId, 0, "Popup Bookmark", JUnitTestGURLs.URL_1);
        ListItem listItem = mMediator.buildMenuModelListForFolder(spyModel, desktopFolderId).get(0);

        assertTrue(
                listItem.model
                        .get(ListMenuItemProperties.LONG_CLICK_LISTENER)
                        .onLongClick(new View(mActivity)));
        verify(spyModel, never()).canPasteFromClipboard(any(), any());
        verify(mPopupCoordinator, never()).showContextMenuPopup(any(), any(), any(), anyBoolean());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    @DisableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CUT_COPY_PASTE)
    public void testContextMenu_CutCopyPasteDisabledSkipsClipboardProbe() {
        BookmarkModel spyModel = spy(mBookmarkModel);
        BookmarkModel.setInstanceForTesting(spyModel);

        mBookmarkBarView
                .getEmptySpaceContextMenuCallbackForTesting()
                .onContextMenuTriggered(
                        /* x= */ 100f, /* y= */ 200f, BookmarkBarContextMenuGesture.RIGHT_CLICK);

        verify(spyModel, never()).canPasteFromClipboard(any(), any());
        verify(mPopupCoordinator)
                .showContextMenuPopup(
                        mMenuModelCaptor.capture(), any(), any(), eq(/* isIncognito= */ false));
        String pasteTitle = mActivity.getString(android.R.string.paste);
        for (ListItem item : mMenuModelCaptor.getValue()) {
            assertFalse(
                    item.model.containsKey(ListMenuItemProperties.TITLE)
                            && Objects.equals(
                                    pasteTitle, item.model.get(ListMenuItemProperties.TITLE)));
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_AddPage() {
        BookmarkId parentId = mBookmarkModel.getDesktopFolderId();
        doReturn("Test Title").when(mTab).getTitle();
        doReturn(JUnitTestGURLs.URL_1).when(mTab).getUrl();

        mMediator.addPage(parentId);

        List<BookmarkId> children = mBookmarkModel.getChildIds(parentId);
        assertEquals(1, children.size());
        BookmarkId newBookmarkId = children.get(0);
        BookmarkItem item = mBookmarkModel.getBookmarkById(newBookmarkId);
        assertNotNull(item);
        assertEquals("Test Title", item.getTitle());
        assertEquals(JUnitTestGURLs.URL_1, item.getUrl());

        verify(mBookmarkManagerOpener)
                .startEditActivity(eq(mActivity), eq(mProfile), eq(newBookmarkId));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_AddFolder() {
        BookmarkId parentId = mBookmarkModel.getDesktopFolderId();

        mMediator.addFolder(parentId);

        verify(mModalDialogManager)
                .showDialog(any(PropertyModel.class), eq(ModalDialogManager.ModalDialogType.APP));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_OpenBookmarksManager() {
        BookmarkId folderId = mBookmarkModel.getDesktopFolderId();

        mMediator.openBookmarksManager(folderId);

        verify(mBookmarkManagerOpener)
                .showBookmarkManager(eq(mActivity), eq(mTab), eq(mProfile), eq(folderId));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testContextMenu_ToggleBookmarksBar() {
        mPrefService.setBoolean(Pref.BOOKMARK_BAR_DEVICE_SHOW_BOOKMARK_BAR, true);

        mMediator.toggleBookmarksBar();

        assertFalse(mPrefService.getBoolean(Pref.BOOKMARK_BAR_DEVICE_SHOW_BOOKMARK_BAR));
    }

    @Test
    public void testOnAllBookmarksButtonClick() {
        verify(mAllBookmarksButtonModel)
                .set(
                        eq(BookmarkBarButtonProperties.CLICK_CALLBACK),
                        mClickCallbackCaptor.capture());

        ClickWithMetaStateCallback clickCallback = mClickCallbackCaptor.getValue();
        assertNotNull(clickCallback);

        clickCallback.onClickWithMeta(0, 0);

        verify(mBookmarkManagerOpener)
                .showBookmarkManager(
                        eq(mActivity),
                        eq(mTab),
                        eq(mProfile),
                        eq(mBookmarkModel.getDefaultFolderViewLocation()));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_LAYOUT)
    public void testOnAllBookmarksButtonClick_desktopLayoutEnabled() {
        verify(mAllBookmarksButtonModel)
                .set(
                        eq(BookmarkBarButtonProperties.CLICK_CALLBACK),
                        mClickCallbackCaptor.capture());

        ClickWithMetaStateCallback clickCallback = mClickCallbackCaptor.getValue();
        assertNotNull(clickCallback);

        clickCallback.onClickWithMeta(0, 0);

        verify(mBookmarkManagerOpener)
                .showBookmarkManager(
                        eq(mActivity),
                        eq(mTab),
                        eq(mProfile),
                        eq(mBookmarkModel.getDesktopFolderId()));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testOnAllBookmarksButtonClick_RightClickOrLongPress_NoContextMenu() {
        verify(mAllBookmarksButtonModel)
                .set(
                        eq(BookmarkBarButtonProperties.CLICK_CALLBACK),
                        mClickCallbackCaptor.capture());

        ClickWithMetaStateCallback clickCallback = mClickCallbackCaptor.getValue();
        assertNotNull(clickCallback);

        // Simulate right click or long press (BUTTON_SECONDARY).
        clickCallback.onClickWithMeta(0, MotionEvent.BUTTON_SECONDARY);

        // No response should happen for right click on the All bookmarks button.
        verify(mPopupCoordinator, never()).showContextMenuPopup(any(), any(), any(), anyBoolean());
        verify(mBookmarkManagerOpener, never()).showBookmarkManager(any(), any(), any(), any());
    }

    @Test
    public void testOnOverflowButtonClick() {
        verify(mPropertyModel)
                .set(
                        eq(BookmarkBarProperties.OVERFLOW_BUTTON_CLICK_CALLBACK),
                        mRunnableCaptor.capture());

        Runnable callback = mRunnableCaptor.getValue();
        assertNotNull(callback);

        FrameLayout overflowButtonView = mBookmarkBarView.getOverflowButton();

        callback.run();

        verify(mPopupCoordinator)
                .showFolderItemsPopup(eq(overflowButtonView), any(ModelList.class), eq(false));
    }

    @Test
    public void testOnProfileChange_ClearsState() {
        RobolectricUtil.runAllBackgroundAndUi();

        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        mBookmarkModel.getDesktopFolderId(),
                        0,
                        "Bookmark to Delete",
                        JUnitTestGURLs.URL_1);

        mMediator.deleteBookmark(bookmarkId);
        verify(mSnackbarManager).showSnackbar(mSnackbarCaptor.capture());
        clearInvocations(mItemsModel, mPopupCoordinator, mSnackbarManager);

        Profile newProfile = mock(Profile.class);
        when(newProfile.getOriginalProfile()).thenReturn(newProfile);
        when(mUserPrefsJni.get(newProfile)).thenReturn(mPrefService);

        mProfileSupplier.set(newProfile);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mItemsModel).clear();
        verify(mPopupCoordinator).dismiss();
        verify(mSnackbarManager).dismissSnackbars(mSnackbarCaptor.getValue().getController());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.FLYOUT_IN_BOOKMARKS_BAR)
    public void testEmptyFolder_ShowsEmptyItem() {
        BookmarkId emptyFolderId =
                mBookmarkModel.addFolder(mBookmarkModel.getDesktopFolderId(), 0, "Empty Folder");
        ModelList menuModelList =
                mMediator.buildMenuModelListForFolder(mBookmarkModel, emptyFolderId);
        assertEquals(1, menuModelList.size());
        assertEquals(
                mActivity.getString(R.string.bookmarks_bar_empty_message),
                menuModelList.get(0).model.get(ListMenuItemProperties.TITLE));
        assertEquals(
                R.style.TextAppearance_TextMedium_Disabled,
                menuModelList.get(0).model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
        assertFalse(menuModelList.get(0).model.get(ListMenuItemProperties.ENABLED));
    }

    @Test
    public void testDestroy_CancelsPendingBookmarkModelLoadCallback() {
        BookmarkModel mockBookmarkModel = mock(BookmarkModel.class);
        BookmarkModel.setInstanceForTesting(mockBookmarkModel);

        Profile newProfile = mock(Profile.class);
        mProfileSupplier.set(newProfile);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mockBookmarkModel).finishLoadingBookmarkModel(mRunnableCaptor.capture());

        mMediator.destroy();
        mRunnableCaptor.getValue().run();

        verify(mockBookmarkModel, never()).addObserver(any());
    }

    @Test
    public void testOnProfileChange_CancelsPendingBookmarkModelLoadCallback() {
        // Flush the initial profile notification which is posted during construction.
        RobolectricUtil.runAllBackgroundAndUi();

        // Simulate a bookmark model which has not yet finished loading.
        FakeBookmarkModel model = spy(mBookmarkModel);
        doReturn(false).when(model).finishLoadingBookmarkModel(any());
        BookmarkModel.setInstanceForTesting(model);
        clearInvocations(mImageServiceBridgeJni);

        // Change the active profile multiple times before the model finishes loading, ending on
        // the original profile. This happens, for example, when the last incognito tab is closed
        // and the incognito tab model is then selected and deselected (crbug.com/597016494).
        Profile otrProfile = mock(Profile.class);
        mProfileSupplier.set(otrProfile);
        mProfileSupplier.set(mProfile);
        mProfileSupplier.set(otrProfile);
        mProfileSupplier.set(mProfile);

        // Finish loading the model.
        verify(model, atLeastOnce()).finishLoadingBookmarkModel(mRunnableCaptor.capture());
        for (Runnable callback : mRunnableCaptor.getAllValues()) {
            callback.run();
        }

        // Only the latest profile change should instantiate dependencies. Dependencies instantiated
        // by stale callbacks would otherwise be overwritten without being destroyed.
        verify(mImageServiceBridgeJni).init(mProfile);
        verify(model).addObserver(any(BookmarkBarItemsProvider.class));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU)
    public void testBookmarkItemEnterKey_DoesNotTriggerStrayContextMenu() {
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        mBookmarkModel.getDesktopFolderId(),
                        /* index= */ 0,
                        "Bookmark",
                        JUnitTestGURLs.URL_1);
        mMediator.onBookmarkItemAdded(
                ObservationId.LOCAL, mBookmarkModel.getBookmarkById(bookmarkId), /* index= */ 0);
        verify(mItemsModel).add(eq(/* index= */ 0), mListItemCaptor.capture());

        BookmarkBarButton button =
                (BookmarkBarButton)
                        mActivity
                                .getLayoutInflater()
                                .inflate(
                                        R.layout.bookmark_bar_button,
                                        mBookmarkBarView,
                                        /* attachToRoot= */ false);
        PropertyModelChangeProcessor.create(
                mListItemCaptor.getValue().model, button, BookmarkBarButtonViewBinder::bind);
        mBookmarkBarView.addView(button);
        button.layout(/* l= */ 0, /* t= */ 0, /* r= */ 100, /* b= */ 100);
        button.setFocusableInTouchMode(/* focusableInTouchMode= */ true);
        assertTrue(button.requestFocus());

        button.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ENTER));
        button.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_ENTER));
        ShadowLooper.idleMainLooper(
                /* duration= */ ViewConfiguration.getLongPressTimeout() + 100L,
                TimeUnit.MILLISECONDS);

        verify(mBookmarkOpener).openBookmarkInCurrentTab(bookmarkId, /* incognito= */ false);
        verify(mPopupCoordinator, never()).showContextMenuPopup(any(), any(), any(), anyBoolean());
    }

    @Test
    public void testBarButton_TitledUrlBookmark_TwoLineTooltip() {
        GURL url = new GURL("https://testing.com/");
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(mBookmarkModel.getDesktopFolderId(), 0, "Testing", url);
        PropertyModel model = addBookmarkBarItem(bookmarkId);

        assertEquals("Testing", model.get(BookmarkBarButtonProperties.TITLE));
        assertNull(model.get(BookmarkBarButtonProperties.CONTENT_DESCRIPTION));
        assertEquals(
                "Testing\nhttps://testing.com", model.get(BookmarkBarButtonProperties.TOOLTIP));
    }

    @Test
    public void testBarButton_TitledHttpUrlBookmark_OmitsHttpScheme() {
        GURL url = new GURL("http://testing.com/");
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(mBookmarkModel.getDesktopFolderId(), 0, "Testing", url);
        PropertyModel model = addBookmarkBarItem(bookmarkId);

        assertEquals("Testing", model.get(BookmarkBarButtonProperties.TITLE));
        assertEquals("Testing\ntesting.com", model.get(BookmarkBarButtonProperties.TOOLTIP));
    }

    @Test
    public void testBarButton_UrlWithCredentials_StripsUsernameAndPassword() {
        GURL url = new GURL("https://user:password@testing.com/");
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(mBookmarkModel.getDesktopFolderId(), 0, "Testing", url);
        PropertyModel model = addBookmarkBarItem(bookmarkId);

        assertEquals(
                "Testing\nhttps://testing.com", model.get(BookmarkBarButtonProperties.TOOLTIP));
    }

    @Test
    public void testBarButton_EmptyUrl_NoBlankSecondLine() {
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        mBookmarkModel.getDesktopFolderId(), 0, "Testing", GURL.emptyGURL());
        PropertyModel model = addBookmarkBarItem(bookmarkId);

        assertEquals("Testing", model.get(BookmarkBarButtonProperties.TOOLTIP));
    }

    @Test
    public void testBarButton_UntitledUrlBookmark_OneLineUrlTooltip() {
        GURL url = new GURL("https://testing.com/");
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(mBookmarkModel.getDesktopFolderId(), 0, "Testing", url);
        mBookmarkModel.setBookmarkTitle(bookmarkId, "");
        PropertyModel model = addBookmarkBarItem(bookmarkId);

        assertEquals("", model.get(BookmarkBarButtonProperties.TITLE));
        assertEquals(
                "https://testing.com", model.get(BookmarkBarButtonProperties.CONTENT_DESCRIPTION));
        assertEquals("https://testing.com", model.get(BookmarkBarButtonProperties.TOOLTIP));
    }

    @Test
    public void testBarButton_UrlTitleMatchesUrl_OneLineUrlTooltip() {
        GURL url = new GURL("https://testing.com/");
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        mBookmarkModel.getDesktopFolderId(), 0, "https://testing.com", url);
        PropertyModel model = addBookmarkBarItem(bookmarkId);

        assertEquals("https://testing.com", model.get(BookmarkBarButtonProperties.TITLE));
        assertEquals("https://testing.com", model.get(BookmarkBarButtonProperties.TOOLTIP));
    }

    @Test
    public void testBarButton_TitledFolder_OneLineTooltip() {
        BookmarkId folderId =
                mBookmarkModel.addFolder(mBookmarkModel.getDesktopFolderId(), 0, "Something");
        PropertyModel model = addBookmarkBarItem(folderId);

        assertEquals("Something", model.get(BookmarkBarButtonProperties.TITLE));
        assertEquals(
                mActivity.getString(R.string.bookmark_bar_folder_content_description, "Something"),
                model.get(BookmarkBarButtonProperties.CONTENT_DESCRIPTION));
        assertEquals("Something", model.get(BookmarkBarButtonProperties.TOOLTIP));
    }

    @Test
    public void testBarButton_UntitledFolder_UnnamedFolderTooltip() {
        BookmarkId folderId = mBookmarkModel.addFolder(mBookmarkModel.getDesktopFolderId(), 0, "");
        PropertyModel model = addBookmarkBarItem(folderId);

        assertEquals("", model.get(BookmarkBarButtonProperties.TITLE));
        assertEquals(
                mActivity.getString(R.string.bookmark_folder),
                model.get(BookmarkBarButtonProperties.CONTENT_DESCRIPTION));
        assertEquals(
                mActivity.getString(R.string.unnamed_bookmark_folder),
                model.get(BookmarkBarButtonProperties.TOOLTIP));
    }

    @Test
    public void testPopupItems_BookmarkAndFolderTooltipsAndTitles() {
        GURL url = new GURL("https://testing.com/");
        BookmarkId parentFolderId =
                mBookmarkModel.addFolder(mBookmarkModel.getDesktopFolderId(), 0, "Parent");
        mBookmarkModel.addBookmark(parentFolderId, 0, "Testing", url);
        BookmarkId untitledBookmarkId = mBookmarkModel.addBookmark(parentFolderId, 1, "Temp", url);
        mBookmarkModel.setBookmarkTitle(untitledBookmarkId, "");
        mBookmarkModel.addFolder(parentFolderId, 2, "Something");
        mBookmarkModel.addFolder(parentFolderId, 3, "");

        ModelList modelList = mMediator.buildMenuModelListForFolder(mBookmarkModel, parentFolderId);
        assertEquals(4, modelList.size());

        PropertyModel titledBookmark = modelList.get(0).model;
        assertEquals("Testing", titledBookmark.get(ListMenuItemProperties.TITLE));
        assertNull(titledBookmark.get(ListMenuItemProperties.CONTENT_DESCRIPTION));
        assertEquals(
                "Testing\nhttps://testing.com", titledBookmark.get(ListMenuItemProperties.TOOLTIP));

        PropertyModel untitledBookmark = modelList.get(1).model;
        assertEquals("", untitledBookmark.get(ListMenuItemProperties.TITLE));
        assertEquals(
                "https://testing.com",
                untitledBookmark.get(ListMenuItemProperties.CONTENT_DESCRIPTION));
        assertEquals("https://testing.com", untitledBookmark.get(ListMenuItemProperties.TOOLTIP));

        PropertyModel titledFolder = modelList.get(2).model;
        assertEquals("Something", titledFolder.get(ListMenuItemProperties.TITLE));
        assertEquals(
                mActivity.getString(R.string.bookmark_bar_folder_content_description, "Something"),
                titledFolder.get(ListMenuItemProperties.CONTENT_DESCRIPTION));
        assertEquals("Something", titledFolder.get(ListMenuItemProperties.TOOLTIP));

        PropertyModel untitledFolder = modelList.get(3).model;
        assertEquals("", untitledFolder.get(ListMenuItemProperties.TITLE));
        assertEquals(
                mActivity.getString(R.string.bookmark_folder),
                untitledFolder.get(ListMenuItemProperties.CONTENT_DESCRIPTION));
        assertEquals(
                mActivity.getString(R.string.unnamed_bookmark_folder),
                untitledFolder.get(ListMenuItemProperties.TOOLTIP));
    }

    private PropertyModel addBookmarkBarItem(BookmarkId itemId) {
        BookmarkItem item = mBookmarkModel.getBookmarkById(itemId);
        mMediator.onBookmarkItemAdded(ObservationId.LOCAL, item, /* index= */ 0);
        verify(mItemsModel).add(eq(/* index= */ 0), mListItemCaptor.capture());
        return mListItemCaptor.getValue().model;
    }

    private ClickWithMetaStateCallback captureClickCallbackForBarItem(BookmarkId itemId) {
        ClickWithMetaStateCallback clickCallback =
                addBookmarkBarItem(itemId).get(BookmarkBarButtonProperties.CLICK_CALLBACK);
        assertNotNull(clickCallback);
        return clickCallback;
    }

    private boolean middleReleaseOnFirstPopupItem(BookmarkId folderId, int metaState) {
        ModelList modelList = mMediator.buildMenuModelListForFolder(mBookmarkModel, folderId);
        View.OnGenericMotionListener listener =
                modelList.get(0).model.get(ListMenuItemProperties.GENERIC_MOTION_LISTENER);
        assertNotNull(listener);
        MotionEvent releaseEvent = mock(MotionEvent.class);
        when(releaseEvent.getActionMasked()).thenReturn(MotionEvent.ACTION_BUTTON_RELEASE);
        when(releaseEvent.getActionButton()).thenReturn(MotionEvent.BUTTON_TERTIARY);
        when(releaseEvent.getMetaState()).thenReturn(metaState);
        return listener.onGenericMotion(new View(mActivity), releaseEvent);
    }

    private int countFaviconFetches() {
        int count = 0;
        for (Invocation invocation : mockingDetails(mFaviconHelperJni).getInvocations()) {
            if (invocation.getMethod().getName().endsWith("FaviconImageForURL")) count++;
        }
        return count;
    }

    private View createAttachedView() {
        View view = new View(mActivity);
        mBookmarkBarView.addView(view);
        assertTrue(view.isAttachedToWindow());
        return view;
    }

    private boolean findPasteItemEnabled(ModelList menuModel) {
        String pasteTitle = mActivity.getString(android.R.string.paste);
        for (ListItem item : menuModel) {
            if (item.model.containsKey(ListMenuItemProperties.TITLE)
                    && Objects.equals(pasteTitle, item.model.get(ListMenuItemProperties.TITLE))) {
                return item.model.get(ListMenuItemProperties.ENABLED);
            }
        }
        throw new AssertionError("Paste menu item not found");
    }
}
