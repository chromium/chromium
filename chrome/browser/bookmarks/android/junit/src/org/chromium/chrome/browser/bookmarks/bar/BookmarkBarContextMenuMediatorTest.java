// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks.bar;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.verify;

import android.app.Activity;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.bookmarks.FakeBookmarkModel;
import org.chromium.chrome.browser.bookmarks.R;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarContextMenuMetrics.BookmarkBarContextMenuAction;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarContextMenuMetrics.BookmarkBarContextMenuEntrypoint;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.bookmarks.BookmarkItem;
import org.chromium.components.bookmarks.BookmarkType;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.listmenu.ListItemType;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.listmenu.ListMenuSubmenuItemProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.function.Supplier;

/** Unit tests for the {@link BookmarkBarContextMenuMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures({ChromeFeatureList.BOOKMARKS_BAR_NTP, ChromeFeatureList.FLYOUT_IN_BOOKMARKS_BAR})
@EnableFeatures({
    ChromeFeatureList.BOOKMARKS_BAR_CONTEXT_MENU,
    ChromeFeatureList.BOOKMARKS_BAR_CUT_COPY_PASTE,
})
public class BookmarkBarContextMenuMediatorTest {
    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Tab mCurrentTab;
    @Mock private Runnable mDismissRunnable;
    @Mock private BookmarkBarContextMenuDelegate mContextMenuDelegate;
    @Mock private Profile mProfile;

    private Activity mActivity;
    private FakeBookmarkModel mBookmarkModel;
    private BookmarkBarContextMenuMediator mMediator;

    @Before
    public void setUp() {
        mActivityScenarioRule.getScenario().onActivity((activity) -> mActivity = activity);

        mBookmarkModel = FakeBookmarkModel.createModel();
        mBookmarkModel.setEditBookmarksEnabled(/* enabled= */ true);
        doReturn(JUnitTestGURLs.URL_1).when(mCurrentTab).getUrl();
        IncognitoUtils.setEnabledForTesting(/* enabled= */ true);

        mMediator =
                new BookmarkBarContextMenuMediator(
                        mActivity,
                        ObservableSuppliers.createMonotonic(mProfile),
                        () -> mCurrentTab,
                        mContextMenuDelegate,
                        mDismissRunnable,
                        ObservableSuppliers.createNonNull(false));
    }

    // Tests for the layout of the context menu.

    @Test
    public void testBookmarkItem() {
        ModelList list = buildBookmarkItemMenu("Bookmark", JUnitTestGURLs.URL_1);

        assertMenuStructure(
                list,
                enabled(R.string.contextmenu_open_in_new_tab),
                enabled(R.string.contextmenu_open_in_new_window),
                enabled(R.string.contextmenu_open_in_incognito_window),
                divider(),
                enabled(R.string.contextmenu_edit_bookmark_ellipsis),
                enabled(R.string.bookmark_item_move),
                divider(),
                enabled(android.R.string.cut),
                enabled(android.R.string.copy),
                disabled(android.R.string.paste),
                divider(),
                enabled(R.string.bookmark_item_delete),
                divider(),
                enabled(R.string.contextmenu_add_page),
                enabled(R.string.contextmenu_add_folder),
                divider(),
                enabled(R.string.contextmenu_open_bookmarks_manager),
                enabled(R.string.contextmenu_show_bookmarks_bar));
    }

    @Test
    public void testBookmarkItem_JavascriptBookmarklet() {
        ModelList list = buildBookmarkItemMenu("Bookmarklet", new GURL("javascript:alert(1)"));

        assertItemMenu(
                list,
                openBookmarkItems(/* enabled= */ false),
                /* canEdit= */ true,
                enabled(R.string.contextmenu_show_bookmarks_bar));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testBookmarkItem_NtpFeatureEnabled() {
        ModelList list = buildBookmarkItemMenu("Bookmark", JUnitTestGURLs.URL_1);

        assertItemMenu(
                list,
                openBookmarkItems(/* enabled= */ true),
                /* canEdit= */ true,
                ntpVisibilityItems());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.BOOKMARKS_BAR_NTP,
        ChromeFeatureList.FLYOUT_IN_BOOKMARKS_BAR
    })
    public void testBookmarkItem_NtpAndSubmenuFeatureEnabled() {
        ModelList list = buildBookmarkItemMenu("Bookmark", JUnitTestGURLs.URL_1);

        assertItemMenu(
                list,
                openBookmarkItems(/* enabled= */ true),
                /* canEdit= */ true,
                divider(),
                submenu(R.string.bookmark_bar_settings_title));
        assertVisibilitySubmenu(list, /* checkIcons= */ true);
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.BOOKMARKS_BAR_NTP,
        ChromeFeatureList.FLYOUT_IN_BOOKMARKS_BAR
    })
    public void testBookmarkItem_Incognito() {
        doReturn(true).when(mProfile).isOffTheRecord();

        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        mBookmarkModel.getDesktopFolderId(),
                        /* index= */ 0,
                        "Bookmark",
                        JUnitTestGURLs.URL_1);
        ModelList list =
                mMediator.buildContextMenuModelList(
                        mBookmarkModel.getBookmarkById(bookmarkId),
                        mBookmarkModel,
                        BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_ITEM,
                        /* canPaste= */ false);

        for (ListItem item : list) {
            if (item.type != ListItemType.DIVIDER) {
                assertEquals(
                        R.style.TextAppearance_DensityAdaptive_TextLarge_Primary_Baseline_Light,
                        item.model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
            }
        }

        Supplier<List<ListItem>> submenuProvider =
                list.get(list.size() - 1).model.get(ListMenuSubmenuItemProperties.SUBMENU_PROVIDER);
        assertNotNull(submenuProvider);
        List<ListItem> submenuItems = submenuProvider.get();
        assertFalse(submenuItems.isEmpty());
        for (ListItem submenuItem : submenuItems) {
            assertEquals(
                    R.style.TextAppearance_DensityAdaptive_TextLarge_Primary_Baseline_Light,
                    submenuItem.model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
        }
    }

    @Test
    public void testIncognito_OmitsIncognitoWindowOptions() {
        doReturn(/* toBeReturned= */ true).when(mProfile).isOffTheRecord();
        BookmarkId folderId =
                mBookmarkModel.addFolder(
                        mBookmarkModel.getDesktopFolderId(), /* index= */ 0, "Folder");
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        mBookmarkModel.getDesktopFolderId(),
                        /* index= */ 1,
                        "Bookmark",
                        JUnitTestGURLs.URL_1);
        mBookmarkModel.addBookmark(folderId, /* index= */ 0, "Child", JUnitTestGURLs.URL_1);

        assertOmitsIncognitoWindow(
                mMediator.buildContextMenuModelList(
                        mBookmarkModel.getBookmarkById(bookmarkId),
                        mBookmarkModel,
                        BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_ITEM,
                        /* canPaste= */ false),
                /* isBulk= */ false);
        assertOmitsIncognitoWindow(
                mMediator.buildContextMenuModelList(
                        mBookmarkModel.getBookmarkById(folderId),
                        mBookmarkModel,
                        BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_FOLDER,
                        /* canPaste= */ false),
                /* isBulk= */ true);
        assertOmitsIncognitoWindow(
                mMediator.buildBookmarksBarEmptySpaceContextMenuModelList(
                        mBookmarkModel, /* canPaste= */ false),
                /* isBulk= */ true);
    }

    @Test
    public void testIncognitoModeDisabled_OmitsIncognitoWindowOptions() {
        IncognitoUtils.setEnabledForTesting(/* enabled= */ false);
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        mBookmarkModel.getDesktopFolderId(),
                        /* index= */ 0,
                        "Bookmark",
                        JUnitTestGURLs.URL_1);

        assertOmitsIncognitoWindow(
                mMediator.buildContextMenuModelList(
                        mBookmarkModel.getBookmarkById(bookmarkId),
                        mBookmarkModel,
                        BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_ITEM,
                        /* canPaste= */ false),
                /* isBulk= */ false);
        assertOmitsIncognitoWindow(
                mMediator.buildBookmarksBarEmptySpaceContextMenuModelList(
                        mBookmarkModel, /* canPaste= */ false),
                /* isBulk= */ true);
    }

    @Test
    public void testFolder_Empty() {
        ModelList list = buildFolderMenu("Empty Folder");

        assertItemMenu(
                list,
                openFolderItems(/* count= */ 0),
                /* canEdit= */ true,
                enabled(R.string.contextmenu_show_bookmarks_bar));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testFolder_Empty_NtpFeatureEnabled() {
        ModelList list = buildFolderMenu("Empty Folder");

        assertItemMenu(
                list, openFolderItems(/* count= */ 0), /* canEdit= */ true, ntpVisibilityItems());
    }

    @Test
    public void testFolder_SingleBookmark() {
        ModelList list = buildFolderMenu("Folder", JUnitTestGURLs.URL_1);

        assertItemMenu(
                list,
                openFolderItems(/* count= */ 1),
                /* canEdit= */ true,
                enabled(R.string.contextmenu_show_bookmarks_bar));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testFolder_SingleBookmark_NtpFeatureEnabled() {
        ModelList list = buildFolderMenu("Folder", JUnitTestGURLs.URL_1);

        assertItemMenu(
                list, openFolderItems(/* count= */ 1), /* canEdit= */ true, ntpVisibilityItems());
    }

    @Test
    public void testFolder_MultipleBookmarks() {
        ModelList list = buildFolderMenu("Folder", JUnitTestGURLs.URL_1, JUnitTestGURLs.URL_2);

        assertItemMenu(
                list,
                openFolderItems(/* count= */ 2),
                /* canEdit= */ true,
                enabled(R.string.contextmenu_show_bookmarks_bar));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testFolder_MultipleBookmarks_NtpFeatureEnabled() {
        ModelList list = buildFolderMenu("Folder", JUnitTestGURLs.URL_1, JUnitTestGURLs.URL_2);

        assertItemMenu(
                list, openFolderItems(/* count= */ 2), /* canEdit= */ true, ntpVisibilityItems());
    }

    @Test
    public void testFolder_JavascriptBookmarks() {
        BookmarkId folderId =
                addFolder(
                        "Folder",
                        new GURL("javascript:alert(1)"),
                        GURL.emptyGURL(),
                        JUnitTestGURLs.INVALID_URL);
        ModelList list =
                buildItemMenu(folderId, BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_FOLDER);
        assertItemMenu(
                list,
                openFolderItems(/* count= */ 0),
                /* canEdit= */ true,
                enabled(R.string.contextmenu_show_bookmarks_bar));

        mBookmarkModel.addBookmark(
                folderId, /* index= */ 3, "Child Bookmark 2", JUnitTestGURLs.URL_1);
        list = buildItemMenu(folderId, BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_FOLDER);
        assertItemMenu(
                list,
                openFolderItems(/* count= */ 1),
                /* canEdit= */ true,
                enabled(R.string.contextmenu_show_bookmarks_bar));
    }

    @Test
    public void testDesktopRootFolder_DisabledActions() {
        ModelList list =
                buildItemMenu(
                        mBookmarkModel.getDesktopFolderId(),
                        BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_FOLDER);

        assertItemMenu(
                list,
                openFolderItems(/* count= */ 0),
                /* canEdit= */ false,
                enabled(R.string.contextmenu_show_bookmarks_bar));
    }

    @Test
    public void testManagedFolder_CopyEnabledCutDisabled() {
        BookmarkId managedFolderId =
                mBookmarkModel.addManagedFolder(
                        mBookmarkModel.getDesktopFolderId(), "Managed Folder");
        ModelList list =
                buildItemMenu(
                        managedFolderId,
                        BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_FOLDER,
                        /* canPaste= */ true);

        assertCutDisabledAndCopy(list, /* copyEnabled= */ true);
        assertFalse(isMenuItemEnabled(list, android.R.string.paste));
    }

    @Test
    public void testNonEditableNormalBookmark_CopyEnabledCutDisabled() {
        BookmarkItem item =
                new BookmarkItem(
                        new BookmarkId(999L, BookmarkType.NORMAL),
                        "Read-only",
                        JUnitTestGURLs.URL_1,
                        /* isFolder= */ false,
                        mBookmarkModel.getDesktopFolderId(),
                        /* isEditable= */ false,
                        /* isManaged= */ false,
                        /* dateAdded= */ 0,
                        /* read= */ false,
                        /* dateLastOpened= */ 0,
                        /* isAccountBookmark= */ false);
        ModelList list =
                mMediator.buildContextMenuModelList(
                        item,
                        mBookmarkModel,
                        BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_ITEM,
                        /* canPaste= */ true);

        assertCutDisabledAndCopy(list, /* copyEnabled= */ true);
        assertTrue(isMenuItemEnabled(list, android.R.string.paste));
    }

    @Test
    public void testPartnerBookmark_CutCopyAndPasteDisabled() {
        BookmarkId partnerBookmarkId =
                mBookmarkModel.addPartnerBookmarkItem("Partner", JUnitTestGURLs.URL_1);
        ModelList list =
                buildItemMenu(
                        partnerBookmarkId,
                        BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_ITEM,
                        /* canPaste= */ true);

        assertCutDisabledAndCopy(list, /* copyEnabled= */ false);
        assertFalse(isMenuItemEnabled(list, android.R.string.paste));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.BOOKMARKS_BAR_CUT_COPY_PASTE)
    public void testCutCopyPasteDisabled_OmitsClipboardItemsAndExtraDividers() {
        BookmarkId bookmarkId = addBookmark("Bookmark", JUnitTestGURLs.URL_1);
        ModelList itemMenu =
                buildItemMenu(
                        bookmarkId,
                        BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_ITEM,
                        /* canPaste= */ true);

        assertNotNull(getMenuItem(itemMenu, R.string.contextmenu_edit_bookmark_ellipsis));
        assertNotNull(getMenuItem(itemMenu, R.string.bookmark_item_move));
        assertNotNull(getMenuItem(itemMenu, R.string.bookmark_item_delete));
        assertNull(getMenuItem(itemMenu, android.R.string.cut));
        assertNull(getMenuItem(itemMenu, android.R.string.copy));
        assertNull(getMenuItem(itemMenu, android.R.string.paste));
        assertNoConsecutiveDividers(itemMenu);

        ModelList emptySpaceMenu = buildEmptySpaceMenu(/* canPaste= */ true);
        assertNull(getMenuItem(emptySpaceMenu, android.R.string.cut));
        assertNull(getMenuItem(emptySpaceMenu, android.R.string.copy));
        assertNull(getMenuItem(emptySpaceMenu, android.R.string.paste));
        assertNoConsecutiveDividers(emptySpaceMenu);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testDesktopRootFolder_DisabledActions_NtpFeatureEnabled() {
        ModelList list =
                buildItemMenu(
                        mBookmarkModel.getDesktopFolderId(),
                        BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_FOLDER);

        assertItemMenu(
                list, openFolderItems(/* count= */ 0), /* canEdit= */ false, ntpVisibilityItems());
    }

    @Test
    public void testAddFolder_disabledWhenNotEditable() {
        BookmarkId managedFolderId =
                mBookmarkModel.addManagedFolder(
                        mBookmarkModel.getDesktopFolderId(), "Managed Folder");
        ModelList managedList =
                buildItemMenu(
                        managedFolderId, BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_FOLDER);
        assertFalse(
                getMenuItem(managedList, R.string.contextmenu_add_folder)
                        .get(ListMenuItemProperties.ENABLED));

        BookmarkId userFolderId = addFolder("User Folder");
        mBookmarkModel.setEditBookmarksEnabled(/* enabled= */ false);
        ModelList policyDisabledList =
                buildItemMenu(userFolderId, BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_FOLDER);
        assertFalse(
                getMenuItem(policyDisabledList, R.string.contextmenu_add_folder)
                        .get(ListMenuItemProperties.ENABLED));
    }

    @Test
    public void testEmptySpaceContextMenu_NtpFeatureDisabled() {
        ModelList list = buildEmptySpaceMenu();

        assertEmptySpaceMenu(
                list,
                openFolderItems(/* count= */ 0),
                enabled(R.string.contextmenu_show_bookmarks_bar));
    }

    @Test
    public void testEmptySpaceContextMenu_CanPasteEnabled() {
        ModelList list = buildEmptySpaceMenu(/* canPaste= */ true);
        assertFalse(isMenuItemEnabled(list, android.R.string.cut));
        assertFalse(isMenuItemEnabled(list, android.R.string.copy));
        assertTrue(isMenuItemEnabled(list, android.R.string.paste));

        mBookmarkModel.setEditBookmarksEnabled(/* enabled= */ false);
        ModelList disabledList = buildEmptySpaceMenu(/* canPaste= */ true);
        assertFalse(isMenuItemEnabled(disabledList, android.R.string.paste));
    }

    @Test
    public void testEmptySpaceContextMenu_JavascriptBookmarks() {
        mBookmarkModel.addBookmark(
                mBookmarkModel.getDesktopFolderId(),
                /* index= */ 0,
                "Bookmarklet",
                new GURL("javascript:alert(1)"));
        mBookmarkModel.addBookmark(
                mBookmarkModel.getDesktopFolderId(), /* index= */ 1, "Empty URL", GURL.emptyGURL());
        mBookmarkModel.addBookmark(
                mBookmarkModel.getDesktopFolderId(),
                /* index= */ 2,
                "Invalid URL",
                JUnitTestGURLs.INVALID_URL);
        assertEmptySpaceMenu(
                buildEmptySpaceMenu(),
                openFolderItems(/* count= */ 0),
                enabled(R.string.contextmenu_show_bookmarks_bar));

        mBookmarkModel.addBookmark(
                mBookmarkModel.getDesktopFolderId(),
                /* index= */ 3,
                "Bookmark 2",
                JUnitTestGURLs.URL_1);
        assertEmptySpaceMenu(
                buildEmptySpaceMenu(),
                openFolderItems(/* count= */ 1),
                enabled(R.string.contextmenu_show_bookmarks_bar));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testEmptySpaceContextMenu_NtpFeatureEnabled() {
        ModelList list = buildEmptySpaceMenu();

        assertEmptySpaceMenu(list, openFolderItems(/* count= */ 0), ntpVisibilityItems());
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.BOOKMARKS_BAR_NTP,
        ChromeFeatureList.FLYOUT_IN_BOOKMARKS_BAR
    })
    public void testEmptySpaceContextMenu_NtpAndSubmenuFeatureEnabled() {
        ModelList list = buildEmptySpaceMenu();

        assertEmptySpaceMenu(
                list,
                openFolderItems(/* count= */ 0),
                divider(),
                submenu(R.string.bookmark_bar_settings_title));
        assertVisibilitySubmenu(list, /* checkIcons= */ false);
    }

    // Tests for actions of the items in the context menu.

    @Test
    public void testClickOpenInNewTab() {
        BookmarkId bookmarkId = addBookmark("Bookmark", JUnitTestGURLs.URL_1);
        clickAndVerifyDismiss(
                buildItemMenu(bookmarkId, BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_ITEM),
                R.string.contextmenu_open_in_new_tab);
        verify(mContextMenuDelegate).openInNewTab(eq(bookmarkId));
    }

    @Test
    public void testClickOpenInNewWindow() {
        BookmarkId bookmarkId = addBookmark("Bookmark", JUnitTestGURLs.URL_1);
        clickAndVerifyDismiss(
                buildItemMenu(bookmarkId, BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_ITEM),
                R.string.contextmenu_open_in_new_window);
        verify(mContextMenuDelegate).openInNewWindow(eq(bookmarkId));
    }

    @Test
    public void testClickOpenInIncognitoWindow() {
        BookmarkId bookmarkId = addBookmark("Bookmark", JUnitTestGURLs.URL_1);
        clickAndVerifyDismiss(
                buildItemMenu(bookmarkId, BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_ITEM),
                R.string.contextmenu_open_in_incognito_window);
        verify(mContextMenuDelegate).openInIncognitoWindow(eq(bookmarkId));
    }

    @Test
    public void testClickOpenAll() {
        BookmarkId folderId = addFolder("My Special Folder", JUnitTestGURLs.URL_1);
        clickPluralAndVerifyDismiss(
                buildItemMenu(folderId, BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_FOLDER),
                R.plurals.contextmenu_open_all_plural,
                /* quantity= */ 1);
        verify(mContextMenuDelegate).openFolderInNewTabs(eq(folderId));
    }

    @Test
    public void testClickOpenAllInNewWindow() {
        BookmarkId folderId = addFolder("My Special Folder", JUnitTestGURLs.URL_1);
        clickPluralAndVerifyDismiss(
                buildItemMenu(folderId, BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_FOLDER),
                R.plurals.contextmenu_open_all_in_new_window_plural,
                /* quantity= */ 1);
        verify(mContextMenuDelegate).openFolderInNewWindow(eq(folderId));
    }

    @Test
    public void testClickOpenAllInIncognitoWindow() {
        BookmarkId folderId = addFolder("My Special Folder", JUnitTestGURLs.URL_1);
        clickPluralAndVerifyDismiss(
                buildItemMenu(folderId, BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_FOLDER),
                R.plurals.contextmenu_open_all_in_incognito_window_plural,
                /* quantity= */ 1);
        verify(mContextMenuDelegate).openFolderInIncognitoWindow(eq(folderId));
    }

    @Test
    public void testClickOpenAllInNewTabGroup() {
        BookmarkId folderId = addFolder("My Special Folder", JUnitTestGURLs.URL_1);
        clickPluralAndVerifyDismiss(
                buildItemMenu(folderId, BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_FOLDER),
                R.plurals.contextmenu_open_all_in_new_tab_group_plural,
                /* quantity= */ 1);
        verify(mContextMenuDelegate).openFolderInNewTabGroup(eq(folderId), eq("My Special Folder"));
    }

    @Test
    public void testClickEdit() {
        BookmarkId bookmarkId = addBookmark("Bookmark", JUnitTestGURLs.URL_1);
        clickAndVerifyDismiss(
                buildItemMenu(bookmarkId, BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_ITEM),
                R.string.contextmenu_edit_bookmark_ellipsis);
        verify(mContextMenuDelegate).editBookmark(eq(bookmarkId));
    }

    @Test
    public void testClickMove() {
        BookmarkId bookmarkId = addBookmark("Bookmark", JUnitTestGURLs.URL_1);
        clickAndVerifyDismiss(
                buildItemMenu(bookmarkId, BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_ITEM),
                R.string.bookmark_item_move);
        verify(mContextMenuDelegate).moveBookmark(eq(bookmarkId));
    }

    @Test
    public void testClickDelete() {
        BookmarkId bookmarkId = addBookmark("Bookmark", JUnitTestGURLs.URL_1);
        clickAndVerifyDismiss(
                buildItemMenu(bookmarkId, BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_ITEM),
                R.string.bookmark_item_delete);
        verify(mContextMenuDelegate).deleteBookmark(eq(bookmarkId));
    }

    @Test
    public void testClickCut() {
        BookmarkId bookmarkId = addBookmark("Bookmark", JUnitTestGURLs.URL_1);
        clickAndVerifyAction(
                buildItemMenu(bookmarkId, BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_ITEM),
                android.R.string.cut,
                "Bookmarks.BookmarkBar.ContextMenu.BookmarkBarItem.Action",
                BookmarkBarContextMenuAction.CUT);
        verify(mContextMenuDelegate).cutBookmark(eq(bookmarkId));
    }

    @Test
    public void testClickCopy() {
        BookmarkId bookmarkId = addBookmark("Bookmark", JUnitTestGURLs.URL_1);
        clickAndVerifyAction(
                buildItemMenu(bookmarkId, BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_ITEM),
                android.R.string.copy,
                "Bookmarks.BookmarkBar.ContextMenu.BookmarkBarItem.Action",
                BookmarkBarContextMenuAction.COPY);
        verify(mContextMenuDelegate).copyBookmark(eq(bookmarkId));
    }

    @Test
    public void testClickPaste_BookmarkItem() {
        BookmarkId parentId = mBookmarkModel.getDesktopFolderId();
        BookmarkId bookmarkId = addBookmark("Bookmark", JUnitTestGURLs.URL_1);
        clickAndVerifyAction(
                buildItemMenu(
                        bookmarkId,
                        BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_ITEM,
                        /* canPaste= */ true),
                android.R.string.paste,
                "Bookmarks.BookmarkBar.ContextMenu.BookmarkBarItem.Action",
                BookmarkBarContextMenuAction.PASTE);
        verify(mContextMenuDelegate).pasteBookmark(eq(parentId), eq(bookmarkId));
    }

    @Test
    public void testClickPaste_Folder() {
        BookmarkId folderId = addFolder("My Special Folder");
        clickAndVerifyAction(
                buildItemMenu(
                        folderId,
                        BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_FOLDER,
                        /* canPaste= */ true),
                android.R.string.paste,
                "Bookmarks.BookmarkBar.ContextMenu.BookmarkBarFolder.Action",
                BookmarkBarContextMenuAction.PASTE);
        verify(mContextMenuDelegate).pasteBookmark(eq(folderId), /* insertAfterId= */ eq(null));
    }

    @Test
    public void testClickPaste_EmptySpace() {
        BookmarkId expectedParentId = mBookmarkModel.getAccountDesktopFolderId();
        clickAndVerifyAction(
                buildEmptySpaceMenu(/* canPaste= */ true),
                android.R.string.paste,
                "Bookmarks.BookmarkBar.ContextMenu.EmptySpace.Action",
                BookmarkBarContextMenuAction.PASTE);
        verify(mContextMenuDelegate)
                .pasteBookmark(eq(expectedParentId), /* insertAfterId= */ eq(null));
    }

    @Test
    public void testClickAddPage() {
        BookmarkId folderId = addFolder("My Special Folder");
        clickAndVerifyDismiss(
                buildItemMenu(folderId, BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_FOLDER),
                R.string.contextmenu_add_page);
        verify(mContextMenuDelegate).addPage(eq(folderId));
    }

    @Test
    public void testClickAddFolder() {
        BookmarkId folderId = addFolder("My Special Folder");
        clickAndVerifyDismiss(
                buildItemMenu(folderId, BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_FOLDER),
                R.string.contextmenu_add_folder);
        verify(mContextMenuDelegate).addFolder(eq(folderId));
    }

    @Test
    public void testClickOpenBookmarksManager() {
        BookmarkId folderId = addFolder("My Special Folder");
        clickAndVerifyDismiss(
                buildItemMenu(folderId, BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_FOLDER),
                R.string.contextmenu_open_bookmarks_manager);
        verify(mContextMenuDelegate).openBookmarksManager(eq(folderId));
    }

    @Test
    public void testClickShowBookmarksBar() {
        clickAndVerifyDismiss(buildEmptySpaceMenu(), R.string.contextmenu_show_bookmarks_bar);
        verify(mContextMenuDelegate).toggleBookmarksBar();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testClickOnlyShowBookmarkBarOnNTP() {
        clickAndVerifyDismiss(
                buildEmptySpaceMenu(), R.string.contextmenu_only_show_bookmarks_bar_on_ntp);
        verify(mContextMenuDelegate).setBookmarksBarVisibilityToOnlyShowOnNTP();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testClickAlwaysHideBookmarksBar() {
        clickAndVerifyDismiss(
                buildEmptySpaceMenu(), R.string.contextmenu_always_hide_bookmarks_bar);
        verify(mContextMenuDelegate).setBookmarksBarVisibilityToAlwaysHide();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.BOOKMARKS_BAR_NTP)
    public void testClickAlwaysShowBookmarksBar() {
        clickAndVerifyDismiss(
                buildEmptySpaceMenu(), R.string.contextmenu_always_show_bookmarks_bar);
        verify(mContextMenuDelegate).setBookmarksBarVisibilityToAlwaysShow();
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.BOOKMARKS_BAR_NTP,
        ChromeFeatureList.FLYOUT_IN_BOOKMARKS_BAR
    })
    public void testSubmenuClickAlwaysHideBookmarksBar() {
        clickAndVerifyDismiss(
                getVisibilitySubmenuItems(buildEmptySpaceMenu()),
                R.string.contextmenu_always_hide_bookmarks_bar);
        verify(mContextMenuDelegate).setBookmarksBarVisibilityToAlwaysHide();
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.BOOKMARKS_BAR_NTP,
        ChromeFeatureList.FLYOUT_IN_BOOKMARKS_BAR
    })
    public void testSubmenuClickAlwaysShowBookmarksBar() {
        clickAndVerifyDismiss(
                getVisibilitySubmenuItems(buildEmptySpaceMenu()),
                R.string.contextmenu_always_show_bookmarks_bar);
        verify(mContextMenuDelegate).setBookmarksBarVisibilityToAlwaysShow();
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.BOOKMARKS_BAR_NTP,
        ChromeFeatureList.FLYOUT_IN_BOOKMARKS_BAR
    })
    public void testSubmenuClickOnlyShowOnNTP() {
        clickAndVerifyDismiss(
                getVisibilitySubmenuItems(buildEmptySpaceMenu()),
                R.string.contextmenu_only_show_bookmarks_bar_on_ntp);
        verify(mContextMenuDelegate).setBookmarksBarVisibilityToOnlyShowOnNTP();
    }

    @Test
    public void testEmptySpaceClickOpenAll() {
        BookmarkId bookmarkId = addBookmark("Bookmark", JUnitTestGURLs.URL_1);
        clickPluralAndVerifyDismiss(
                buildEmptySpaceMenu(), R.plurals.contextmenu_open_all_plural, /* quantity= */ 1);
        verify(mContextMenuDelegate).openBookmarksInNewTabs(eq(List.of(bookmarkId)));
    }

    @Test
    public void testEmptySpaceClickOpenAllInNewWindow() {
        BookmarkId bookmarkId = addBookmark("Bookmark", JUnitTestGURLs.URL_1);
        clickPluralAndVerifyDismiss(
                buildEmptySpaceMenu(),
                R.plurals.contextmenu_open_all_in_new_window_plural,
                /* quantity= */ 1);
        verify(mContextMenuDelegate).openBookmarksInNewWindow(eq(List.of(bookmarkId)));
    }

    @Test
    public void testEmptySpaceClickOpenAllInIncognitoWindow() {
        BookmarkId bookmarkId = addBookmark("Bookmark", JUnitTestGURLs.URL_1);
        clickPluralAndVerifyDismiss(
                buildEmptySpaceMenu(),
                R.plurals.contextmenu_open_all_in_incognito_window_plural,
                /* quantity= */ 1);
        verify(mContextMenuDelegate).openBookmarksInIncognitoWindow(eq(List.of(bookmarkId)));
    }

    @Test
    public void testEmptySpaceClickOpenAllInNewTabGroup() {
        BookmarkId bookmarkId = addBookmark("Bookmark", JUnitTestGURLs.URL_1);
        clickPluralAndVerifyDismiss(
                buildEmptySpaceMenu(),
                R.plurals.contextmenu_open_all_in_new_tab_group_plural,
                /* quantity= */ 1);
        verify(mContextMenuDelegate)
                .openBookmarksInNewTabGroup(eq(List.of(bookmarkId)), eq("Bookmarks bar"));
    }

    // Helper methods for performing actions on menu items.

    private void click(Iterable<ListItem> list, int titleResId) {
        PropertyModel item = getMenuItem(list, titleResId);
        String name = mActivity.getResources().getResourceEntryName(titleResId);
        assertNotNull("Cannot click '" + name + "' because the item is null", item);
        item.get(ListMenuItemProperties.CLICK_LISTENER).onClick(null);
    }

    private void clickPlural(Iterable<ListItem> list, int pluralResId, int quantity) {
        PropertyModel item = getMenuItem(list, pluralResId, quantity);
        String name = mActivity.getResources().getResourceEntryName(pluralResId);
        assertNotNull("Cannot click '" + name + "' because the item is null", item);
        item.get(ListMenuItemProperties.CLICK_LISTENER).onClick(null);
    }

    // Helper methods for fetching menu items.

    private PropertyModel getMenuItem(Iterable<ListItem> list, int titleResId) {
        return getMenuItemByTitle(list, mActivity.getString(titleResId));
    }

    private PropertyModel getMenuItem(Iterable<ListItem> list, int pluralResId, int quantity) {
        return getMenuItemByTitle(
                list, mActivity.getResources().getQuantityString(pluralResId, quantity, quantity));
    }

    private PropertyModel getMenuItemByTitle(Iterable<ListItem> list, String expectedTitle) {
        for (ListItem item : list) {
            if (item.model.containsKey(ListMenuItemProperties.TITLE)) {
                String title = item.model.get(ListMenuItemProperties.TITLE).toString();
                if (expectedTitle.equals(title)) {
                    return item.model;
                }
            }
        }
        return null;
    }

    // Helper class and methods to verify presence and ordering of menu items.

    private static class ExpectedItem {
        public final String title;
        public final boolean isDivider;
        public final boolean isSubmenu;
        public final boolean isEnabled;

        ExpectedItem(String title, boolean isDivider, boolean isSubmenu, boolean isEnabled) {
            this.title = title;
            this.isDivider = isDivider;
            this.isSubmenu = isSubmenu;
            this.isEnabled = isEnabled;
        }
    }

    private ExpectedItem divider() {
        return new ExpectedItem(
                /* title= */ null,
                /* isDivider= */ true,
                /* isSubmenu= */ false,
                /* isEnabled= */ false);
    }

    private ExpectedItem enabled(int titleResId) {
        return new ExpectedItem(
                mActivity.getString(titleResId),
                /* isDivider= */ false,
                /* isSubmenu= */ false,
                /* isEnabled= */ true);
    }

    private ExpectedItem disabled(int titleResId) {
        return new ExpectedItem(
                mActivity.getString(titleResId),
                /* isDivider= */ false,
                /* isSubmenu= */ false,
                /* isEnabled= */ false);
    }

    private ExpectedItem enabledPlural(int pluralResId, int quantity) {
        return new ExpectedItem(
                mActivity.getResources().getQuantityString(pluralResId, quantity, quantity),
                /* isDivider= */ false,
                /* isSubmenu= */ false,
                /* isEnabled= */ true);
    }

    private BookmarkId addBookmark(String title, GURL url) {
        return mBookmarkModel.addBookmark(
                mBookmarkModel.getDesktopFolderId(), /* index= */ 0, title, url);
    }

    private BookmarkId addFolder(String title, GURL... childUrls) {
        BookmarkId folderId =
                mBookmarkModel.addFolder(
                        mBookmarkModel.getDesktopFolderId(), /* index= */ 0, title);
        for (int i = 0; i < childUrls.length; i++) {
            mBookmarkModel.addBookmark(folderId, i, "Child Bookmark " + (i + 1), childUrls[i]);
        }
        return folderId;
    }

    private ModelList buildItemMenu(
            BookmarkId id, @BookmarkBarContextMenuEntrypoint int entrypoint) {
        return buildItemMenu(id, entrypoint, /* canPaste= */ false);
    }

    private ModelList buildItemMenu(
            BookmarkId id, @BookmarkBarContextMenuEntrypoint int entrypoint, boolean canPaste) {
        return mMediator.buildContextMenuModelList(
                mBookmarkModel.getBookmarkById(id), mBookmarkModel, entrypoint, canPaste);
    }

    private ModelList buildBookmarkItemMenu(String title, GURL url) {
        return buildItemMenu(
                addBookmark(title, url), BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_ITEM);
    }

    private ModelList buildFolderMenu(String title, GURL... childUrls) {
        return buildItemMenu(
                addFolder(title, childUrls), BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_FOLDER);
    }

    private ModelList buildEmptySpaceMenu() {
        return buildEmptySpaceMenu(/* canPaste= */ false);
    }

    private ModelList buildEmptySpaceMenu(boolean canPaste) {
        return mMediator.buildBookmarksBarEmptySpaceContextMenuModelList(mBookmarkModel, canPaste);
    }

    private static void assertNoConsecutiveDividers(ModelList list) {
        for (int i = 1; i < list.size(); i++) {
            assertFalse(
                    "Consecutive dividers at index " + i,
                    list.get(i - 1).type == ListItemType.DIVIDER
                            && list.get(i).type == ListItemType.DIVIDER);
        }
    }

    private void assertCutDisabledAndCopy(ModelList list, boolean copyEnabled) {
        assertFalse(isMenuItemEnabled(list, android.R.string.cut));
        assertEquals(copyEnabled, isMenuItemEnabled(list, android.R.string.copy));
    }

    private void clickAndVerifyDismiss(Iterable<ListItem> list, int titleResId) {
        click(list, titleResId);
        verify(mDismissRunnable).run();
    }

    private void clickPluralAndVerifyDismiss(
            Iterable<ListItem> list, int pluralResId, int quantity) {
        clickPlural(list, pluralResId, quantity);
        verify(mDismissRunnable).run();
    }

    private void clickAndVerifyAction(
            ModelList list,
            int titleResId,
            String histogramName,
            @BookmarkBarContextMenuAction int expectedAction) {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(histogramName, expectedAction)
                        .build();
        assertTrue(isMenuItemEnabled(list, titleResId));
        clickAndVerifyDismiss(list, titleResId);
        histogramWatcher.assertExpected();
    }

    private List<ListItem> getVisibilitySubmenuItems(ModelList list) {
        Supplier<List<ListItem>> submenuProvider =
                list.get(list.size() - 1).model.get(ListMenuSubmenuItemProperties.SUBMENU_PROVIDER);
        assertNotNull(submenuProvider);
        return submenuProvider.get();
    }

    private void assertVisibilitySubmenu(ModelList list, boolean checkIcons) {
        List<ListItem> submenuItems = getVisibilitySubmenuItems(list);
        assertEquals(3, submenuItems.size());
        int[] titleResIds = {
            R.string.contextmenu_always_hide_bookmarks_bar,
            R.string.contextmenu_always_show_bookmarks_bar,
            R.string.contextmenu_only_show_bookmarks_bar_on_ntp,
        };
        for (int i = 0; i < titleResIds.length; i++) {
            PropertyModel model = submenuItems.get(i).model;
            assertEquals(
                    mActivity.getString(titleResIds[i]), model.get(ListMenuItemProperties.TITLE));
            if (checkIcons) {
                int expectedIcon =
                        i == 0 ? R.drawable.material_ic_check_24dp : android.R.color.transparent;
                assertEquals(expectedIcon, model.get(ListMenuItemProperties.END_ICON_ID));
            }
            assertTrue(model.get(ListMenuItemProperties.CHECKABLE));
            assertEquals(i == 0, model.get(ListMenuItemProperties.CHECKED));
            assertEquals(i, model.get(ListMenuItemProperties.POSITION));
        }
    }

    private List<ExpectedItem> openBookmarkItems(boolean enabled) {
        return List.of(
                item(R.string.contextmenu_open_in_new_tab, enabled),
                item(R.string.contextmenu_open_in_new_window, enabled),
                item(R.string.contextmenu_open_in_incognito_window, enabled));
    }

    private List<ExpectedItem> openFolderItems(int count) {
        if (count == 0) {
            return List.of(
                    disabled(R.string.contextmenu_open_all),
                    disabled(R.string.contextmenu_open_all_in_new_window),
                    disabled(R.string.contextmenu_open_all_in_incognito_window),
                    disabled(R.string.contextmenu_open_all_in_new_tab_group));
        }
        return List.of(
                enabledPlural(R.plurals.contextmenu_open_all_plural, count),
                enabledPlural(R.plurals.contextmenu_open_all_in_new_window_plural, count),
                enabledPlural(R.plurals.contextmenu_open_all_in_incognito_window_plural, count),
                enabledPlural(R.plurals.contextmenu_open_all_in_new_tab_group_plural, count));
    }

    private ExpectedItem[] ntpVisibilityItems() {
        return new ExpectedItem[] {
            divider(),
            enabled(R.string.contextmenu_always_hide_bookmarks_bar),
            enabled(R.string.contextmenu_always_show_bookmarks_bar),
            enabled(R.string.contextmenu_only_show_bookmarks_bar_on_ntp),
        };
    }

    private void assertItemMenu(
            ModelList list,
            List<ExpectedItem> openItems,
            boolean canEdit,
            ExpectedItem... visibilityItems) {
        List<ExpectedItem> expected = new ArrayList<>(openItems);
        expected.addAll(
                List.of(
                        divider(),
                        item(R.string.contextmenu_edit_bookmark_ellipsis, canEdit),
                        item(R.string.bookmark_item_move, canEdit),
                        divider(),
                        item(android.R.string.cut, canEdit),
                        item(android.R.string.copy, canEdit),
                        disabled(android.R.string.paste),
                        divider(),
                        item(R.string.bookmark_item_delete, canEdit),
                        divider(),
                        enabled(R.string.contextmenu_add_page),
                        enabled(R.string.contextmenu_add_folder),
                        divider(),
                        enabled(R.string.contextmenu_open_bookmarks_manager)));
        expected.addAll(Arrays.asList(visibilityItems));
        assertMenuStructure(list, expected.toArray(new ExpectedItem[0]));
    }

    private void assertEmptySpaceMenu(
            ModelList list, List<ExpectedItem> openItems, ExpectedItem... visibilityItems) {
        List<ExpectedItem> expected = new ArrayList<>(openItems);
        expected.addAll(
                List.of(
                        divider(),
                        disabled(android.R.string.cut),
                        disabled(android.R.string.copy),
                        disabled(android.R.string.paste),
                        divider(),
                        enabled(R.string.contextmenu_add_page),
                        enabled(R.string.contextmenu_add_folder),
                        divider(),
                        enabled(R.string.contextmenu_open_bookmarks_manager)));
        expected.addAll(Arrays.asList(visibilityItems));
        assertMenuStructure(list, expected.toArray(new ExpectedItem[0]));
    }

    private ExpectedItem item(int titleResId, boolean enabled) {
        return enabled ? enabled(titleResId) : disabled(titleResId);
    }

    private boolean isMenuItemEnabled(ModelList list, int titleResId) {
        PropertyModel item = getMenuItem(list, titleResId);
        assertNotNull("Menu item not found: " + mActivity.getString(titleResId), item);
        return item.get(ListMenuItemProperties.ENABLED);
    }

    private ExpectedItem submenu(int titleResId) {
        return new ExpectedItem(
                mActivity.getString(titleResId),
                /* isDivider= */ false,
                /* isSubmenu= */ true,
                /* isEnabled= */ true);
    }

    private void assertMenuStructure(ModelList list, ExpectedItem... expectedItems) {
        assertEquals("Menu item count mismatch!", expectedItems.length, list.size());

        for (int i = 0; i < expectedItems.length; i++) {
            ExpectedItem expected = expectedItems[i];
            ListItem actual = list.get(i);

            if (expected.isDivider) {
                assertEquals(
                        "Index " + i + " should be a DIVIDER", ListItemType.DIVIDER, actual.type);
            } else if (expected.isSubmenu) {
                assertEquals(
                        "Index " + i + " should be a MENU_ITEM_WITH_SUBMENU",
                        ListItemType.MENU_ITEM_WITH_SUBMENU,
                        actual.type);

                String actualTitle = actual.model.get(ListMenuItemProperties.TITLE).toString();
                assertEquals("Title mismatch at index " + i, expected.title, actualTitle);
                assertEquals(
                        "Enabled state mismatch for: " + expected.title,
                        expected.isEnabled,
                        actual.model.get(ListMenuItemProperties.ENABLED));
            } else {
                assertEquals(
                        "Index " + i + " should be a MENU_ITEM",
                        ListItemType.MENU_ITEM,
                        actual.type);

                String actualTitle = actual.model.get(ListMenuItemProperties.TITLE).toString();
                assertEquals("Title mismatch at index " + i, expected.title, actualTitle);
                assertEquals(
                        "Enabled state mismatch for: " + expected.title,
                        expected.isEnabled,
                        actual.model.get(ListMenuItemProperties.ENABLED));
            }
        }
    }

    private void assertOmitsIncognitoWindow(ModelList list, boolean isBulk) {
        if (isBulk) {
            assertNotNull(
                    getMenuItem(
                            list,
                            R.plurals.contextmenu_open_all_in_new_window_plural,
                            /* quantity= */ 1));
            assertNull(
                    getMenuItem(
                            list,
                            R.plurals.contextmenu_open_all_in_incognito_window_plural,
                            /* quantity= */ 1));
        } else {
            assertNotNull(getMenuItem(list, R.string.contextmenu_open_in_new_window));
            assertNull(getMenuItem(list, R.string.contextmenu_open_in_incognito_window));
        }
    }

    @Test
    public void testRecordMetrics_EmptySpace() {
        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Bookmarks.BookmarkBar.ContextMenu.EmptySpace.Action",
                                BookmarkBarContextMenuAction.ADD_PAGE)
                        .build();

        ModelList list =
                mMediator.buildBookmarksBarEmptySpaceContextMenuModelList(
                        mBookmarkModel, /* canPaste= */ false);
        click(list, R.string.contextmenu_add_page);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testRecordActionMetric() {
        BookmarkId bookmarkId =
                mBookmarkModel.addBookmark(
                        mBookmarkModel.getDesktopFolderId(), 0, "Bookmark", JUnitTestGURLs.URL_1);
        BookmarkItem bookmarkItem = mBookmarkModel.getBookmarkById(bookmarkId);

        var histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Bookmarks.BookmarkBar.ContextMenu.BookmarkBarItem.Action",
                                BookmarkBarContextMenuAction.OPEN_IN_NEW_TAB)
                        .build();

        ModelList list =
                mMediator.buildContextMenuModelList(
                        bookmarkItem,
                        mBookmarkModel,
                        BookmarkBarContextMenuEntrypoint.BOOKMARK_BAR_ITEM,
                        /* canPaste= */ false);
        click(list, R.string.contextmenu_open_in_new_tab);

        histogramWatcher.assertExpected();
    }
}
