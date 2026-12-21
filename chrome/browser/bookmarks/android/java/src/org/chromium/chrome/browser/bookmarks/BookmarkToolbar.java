// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.util.AttributeSet;
import android.view.Menu;
import android.view.MenuItem;
import android.view.SubMenu;
import android.view.View;
import android.view.View.OnClickListener;

import androidx.annotation.IdRes;
import androidx.appcompat.content.res.AppCompatResources;
import androidx.appcompat.widget.Toolbar.OnMenuItemClickListener;
import androidx.core.view.MenuCompat;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.bookmarks.BookmarkToolbarProperties.OverflowMenuItem;
import org.chromium.chrome.browser.bookmarks.BookmarkUiState.BookmarkUiMode;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.browser_ui.util.ToolbarUtils;
import org.chromium.components.browser_ui.widget.selectable_list.SelectableListToolbar;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate;

import java.util.ArrayList;
import java.util.List;
import java.util.function.Function;

/**
 * Main toolbar of bookmark UI. It is responsible for displaying title and buttons associated with
 * the current context.
 */
@NullMarked
public class BookmarkToolbar extends SelectableListToolbar<BookmarkId>
        implements OnMenuItemClickListener, OnClickListener {
    @SuppressWarnings("HidingField")
    private @Nullable SelectionDelegate<BookmarkId> mSelectionDelegate;

    private boolean mEditButtonVisible;
    private boolean mNewFolderButtonVisible;
    private boolean mNewFolderButtonEnabled;
    private boolean mSelectionShowEdit;
    private boolean mSelectionShowOpenInNewTab;
    private boolean mSelectionShowOpenInIncognito;
    private boolean mSelectionShowMove;
    private boolean mSelectionShowCopyLink;
    private boolean mSelectionShowMarkRead;
    private boolean mSelectionShowMarkUnread;
    private boolean mChromeIconVisible;
    private List<OverflowMenuItem> mOverflowMenuItems = List.of();
    private @NavigationButton int mNavigationButtonState = NavigationButton.NONE;

    public static final List<Integer> SORT_MENU_IDS =
            List.of(
                    R.id.sort_by_manual,
                    R.id.sort_by_newest,
                    R.id.sort_by_oldest,
                    R.id.sort_by_last_opened,
                    R.id.sort_by_alpha,
                    R.id.sort_by_reverse_alpha);
    public static final List<Integer> VIEW_MENU_IDS = List.of(R.id.visual_view, R.id.compact_view);
    // Normal-mode actions kept as icons while the overflow menu shows.
    private static final List<Integer> OVERFLOW_ROW_MENU_IDS =
            List.of(
                    R.id.normal_options_submenu,
                    R.id.edit_menu_id,
                    R.id.create_new_folder_menu_id,
                    R.id.normal_overflow_menu_id,
                    R.id.close_menu_id);

    private @Nullable List<Integer> mSortMenuIds;
    private boolean mSortMenuIdsEnabled;

    private @Nullable Runnable mNavigateBackRunnable;
    private @Nullable Function<Integer, Boolean> mMenuIdClickedFunction;
    private @Nullable View mNextFocusableView;

    public BookmarkToolbar(Context context, AttributeSet attrs) {
        super(context, attrs);
        setNavigationOnClickListener(this);

        inflateMenu(R.menu.bookmark_toolbar_menu_improved);
        MenuCompat.setGroupDividerEnabled(
                assumeNonNull(getMenu().findItem(R.id.normal_options_submenu).getSubMenu()), true);

        setOnMenuItemClickListener(this);
    }

    void setSelectionDelegate(SelectionDelegate<BookmarkId> selectionDelegate) {
        mSelectionDelegate = selectionDelegate;
        getMenu().setGroupEnabled(R.id.selection_mode_menu_group, true);
    }

    void setBookmarkUiMode(@BookmarkUiMode int mode) {
        if (mode != BookmarkUiMode.LOADING) {
            showNormalView();
        }
    }

    void setSoftKeyboardVisible(boolean visible) {
        if (!visible) hideKeyboard();
    }

    void setIsDialogUi(boolean isDialogUi) {
        if (!isDialogUi) getMenu().removeItem(R.id.close_menu_id);
    }

    void setDragEnabled(boolean dragEnabled) {
        // Disable menu items while dragging.
        getMenu().setGroupEnabled(R.id.selection_mode_menu_group, !dragEnabled);
        ToolbarUtils.setOverFlowMenuEnabled(this, !dragEnabled);

        // Disable listeners while dragging.
        setNavigationOnClickListener(dragEnabled ? null : this);
        setOnMenuItemClickListener(dragEnabled ? null : this);
    }

    void setEditButtonVisible(boolean visible) {
        mEditButtonVisible = visible;
        getMenu().findItem(R.id.edit_menu_id).setVisible(visible);
    }

    void setNewFolderButtonVisible(boolean visible) {
        mNewFolderButtonVisible = visible;
        getMenu().findItem(R.id.create_new_folder_menu_id).setVisible(visible);
    }

    void setNewFolderButtonEnabled(boolean enabled) {
        mNewFolderButtonEnabled = enabled;
        getMenu().findItem(R.id.create_new_folder_menu_id).setEnabled(enabled);
    }

    /**
     * Sets the items in the overflow menu before the close button. Clicks are dispatched with each
     * item's menu id. The menu is hidden while there are none.
     */
    void setOverflowMenuItems(List<OverflowMenuItem> items) {
        mOverflowMenuItems = items;
        // Selection mode hides the normal menu group; showNormalView() re-applies the items.
        if (mIsSelectionEnabled) return;
        MenuItem overflowMenu = getMenu().findItem(R.id.normal_overflow_menu_id);
        SubMenu subMenu = assumeNonNull(overflowMenu.getSubMenu());
        subMenu.clear();
        for (OverflowMenuItem item : items) {
            subMenu.add(Menu.NONE, item.menuId, Menu.NONE, item.titleRes);
        }
        boolean visible = !items.isEmpty();
        overflowMenu.setVisible(visible);
        // With the overflow menu, the actions may not all fit on narrow phones. Keep them all
        // as icons so no system overflow appears after the close button; the title ellipsizes
        // instead.
        int showAsAction =
                visible ? MenuItem.SHOW_AS_ACTION_ALWAYS : MenuItem.SHOW_AS_ACTION_IF_ROOM;
        for (int id : OVERFLOW_ROW_MENU_IDS) {
            // setIsDialogUi(false) removes the close button.
            MenuItem item = getMenu().findItem(id);
            if (item != null) item.setShowAsAction(showAsAction);
        }
    }

    void setChromeIconVisible(boolean visible) {
        mChromeIconVisible = visible;
        if (visible) {
            setNavigationIcon(
                    AppCompatResources.getDrawable(getContext(), R.drawable.chrome_logo_24dp));
            setNavigationContentDescription(null);
            setNavigationOnClickListener(null);
        } else if (!mIsSelectionEnabled && mNavigationButtonState == NavigationButton.NONE) {
            setNavigationIcon(null);
        }
    }

    void setSelectionShowEdit(boolean show) {
        mSelectionShowEdit = show;
        if (show) assert mIsSelectionEnabled;
        getMenu().findItem(R.id.selection_mode_edit_menu_id).setVisible(show);
    }

    void setSelectionShowOpenInNewTab(boolean show) {
        mSelectionShowOpenInNewTab = show;
        if (show) assert mIsSelectionEnabled;
        getMenu().findItem(R.id.selection_open_in_new_tab_id).setVisible(show);
    }

    void setSelectionShowOpenInIncognito(boolean show) {
        mSelectionShowOpenInIncognito = show;
        if (show) assert mIsSelectionEnabled;
        getMenu().findItem(R.id.selection_open_in_incognito_tab_id).setVisible(show);
    }

    void setSelectionShowMove(boolean show) {
        mSelectionShowMove = show;
        if (show) assert mIsSelectionEnabled;
        getMenu().findItem(R.id.selection_mode_move_menu_id).setVisible(show);
    }

    void setSelectionShowCopyLink(boolean show) {
        mSelectionShowCopyLink = show;
        if (show) assert mIsSelectionEnabled;
        getMenu().findItem(R.id.selection_mode_copy_link).setVisible(show);
    }

    void setSelectionShowMarkRead(boolean show) {
        mSelectionShowMarkRead = show;
        if (show) assert mIsSelectionEnabled;
        getMenu().findItem(R.id.reading_list_mark_as_read_id).setVisible(show);
    }

    void setSelectionShowMarkUnread(boolean show) {
        mSelectionShowMarkUnread = show;
        if (show) assert mIsSelectionEnabled;
        getMenu().findItem(R.id.reading_list_mark_as_unread_id).setVisible(show);
    }

    void setNavigationButtonState(@NavigationButton int navigationButtonState) {
        mNavigationButtonState = navigationButtonState;
        if (!mIsSelectionEnabled) {
            setNavigationButton(navigationButtonState);
            if (mChromeIconVisible && navigationButtonState == NavigationButton.NONE) {
                setChromeIconVisible(true);
            }
        }
    }

    void setCheckedSortMenuId(@IdRes int id) {
        List<Integer> sortIds = mSortMenuIds != null ? mSortMenuIds : SORT_MENU_IDS;
        for (@IdRes int sortId : sortIds) {
            MenuItem item = getMenu().findItem(sortId);
            if (item != null) {
                item.setChecked(sortId == id);
            }
        }
    }

    void setSortMenuIds(List<Integer> sortMenuIds) {
        mSortMenuIds = sortMenuIds;
    }

    void setSortMenuIdsEnabled(boolean enabled) {
        mSortMenuIdsEnabled = enabled;
        for (Integer id : assumeNonNull(mSortMenuIds)) {
            getMenu().findItem(id).setEnabled(enabled);
        }
    }

    void setCheckedViewMenuId(@IdRes int id) {
        for (@IdRes int viewId : VIEW_MENU_IDS) {
            MenuItem item = getMenu().findItem(viewId);
            if (item != null) {
                item.setChecked(viewId == id);
            }
        }
    }

    void setNavigateBackRunnable(Runnable navigateBackRunnable) {
        mNavigateBackRunnable = navigateBackRunnable;
    }

    void setMenuIdClickedFunction(Function<Integer, Boolean> menuIdClickedFunction) {
        mMenuIdClickedFunction = menuIdClickedFunction;
    }

    void fakeSelectionStateChange() {
        onSelectionStateChange(
                new ArrayList<>(assumeNonNull(mSelectionDelegate).getSelectedItems()));
    }

    void setNextFocusableView(View view) {
        mNextFocusableView = view;
    }

    // OnMenuItemClickListener implementation.

    @Override
    public boolean onMenuItemClick(MenuItem menuItem) {
        hideOverflowMenu();
        return assumeNonNull(mMenuIdClickedFunction).apply(menuItem.getItemId());
    }

    // SelectableListToolbar implementation.

    @Override
    protected @Nullable View getNextFocusForward() {
        return mNextFocusableView;
    }

    @Override
    public void onNavigationBack() {
        // The navigation button shouldn't be visible unless the current folder is non-null.
        assumeNonNull(mNavigateBackRunnable).run();
    }

    @Override
    protected void showNormalView() {
        super.showNormalView();

        // SelectableListToolbar will show/hide the entire group.
        setNavigationButtonState(mNavigationButtonState);
        setEditButtonVisible(mEditButtonVisible);
        setNewFolderButtonVisible(mNewFolderButtonVisible);
        setNewFolderButtonEnabled(mNewFolderButtonEnabled);
        setOverflowMenuItems(mOverflowMenuItems);
        setSortMenuIdsEnabled(mSortMenuIdsEnabled);
        setChromeIconVisible(mChromeIconVisible);
    }

    @Override
    protected void showSelectionView(List<BookmarkId> selectedItems, boolean wasSelectionEnabled) {
        super.showSelectionView(selectedItems, wasSelectionEnabled);

        restoreDefaultMenuState();

        setSelectionShowEdit(mSelectionShowEdit);
        setSelectionShowOpenInNewTab(mSelectionShowOpenInNewTab);
        setSelectionShowOpenInIncognito(mSelectionShowOpenInIncognito);
        setSelectionShowMove(mSelectionShowMove);
        setSelectionShowCopyLink(mSelectionShowCopyLink);
        setSelectionShowMarkRead(mSelectionShowMarkRead);
        setSelectionShowMarkUnread(mSelectionShowMarkUnread);
    }

    /**
     * Restores default selection menu and overflow button enabled states on reentry. This
     * establishes a clean slate default on entrance to selection mode, ensuring any cached or
     * transient disabled states (such as those left by a drag-to-deselect race condition) are
     * cleanly reset.
     */
    private void restoreDefaultMenuState() {
        getMenu().setGroupEnabled(R.id.selection_mode_menu_group, true);
        ToolbarUtils.setOverFlowMenuEnabled(this, true);
    }
}
