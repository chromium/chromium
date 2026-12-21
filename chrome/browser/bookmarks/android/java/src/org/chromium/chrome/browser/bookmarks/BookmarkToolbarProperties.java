// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import android.view.View;

import androidx.annotation.IdRes;
import androidx.annotation.StringRes;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.bookmarks.BookmarkUiState.BookmarkUiMode;
import org.chromium.components.bookmarks.BookmarkId;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableBooleanPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableIntDefPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableIntPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableObjectPropertyKey;

import java.util.List;
import java.util.Objects;
import java.util.function.Function;

/**
 * Responsible for hosting properties of BookmarkToolbar views. TODO(crbug.com/40265005) Remove all
 * skipEquality=true usage.
 */
@NullMarked
class BookmarkToolbarProperties {
    /** An item in the toolbar's overflow menu; clicks dispatch its menu id. */
    static final class OverflowMenuItem {
        public final @IdRes int menuId;
        public final @StringRes int titleRes;

        OverflowMenuItem(@IdRes int menuId, @StringRes int titleRes) {
            this.menuId = menuId;
            this.titleRes = titleRes;
        }

        @Override
        public boolean equals(@Nullable Object o) {
            if (this == o) return true;
            if (!(o instanceof OverflowMenuItem other)) return false;
            return menuId == other.menuId && titleRes == other.titleRes;
        }

        @Override
        public int hashCode() {
            return Objects.hash(menuId, titleRes);
        }
    }

    /** Dependencies */
    static final WritableObjectPropertyKey<SelectionDelegate<BookmarkId>> SELECTION_DELEGATE =
            new WritableObjectPropertyKey<>();

    /** UI state properties. */
    // SelectableListToolbar calls #setTitle and we need to override that.
    static final WritableObjectPropertyKey<String> TITLE =
            new WritableObjectPropertyKey<>(/* skipEquality= */ true);

    static final WritableIntDefPropertyKey<BookmarkUiMode> BOOKMARK_UI_MODE =
            new WritableIntDefPropertyKey<>(BookmarkUiMode.LOADING);
    static final WritableObjectPropertyKey<Boolean> SOFT_KEYBOARD_VISIBLE =
            new WritableObjectPropertyKey<>(/* skipEquality= */ true);
    static final WritableBooleanPropertyKey IS_DIALOG_UI = new WritableBooleanPropertyKey();
    static final WritableBooleanPropertyKey DRAG_ENABLED = new WritableBooleanPropertyKey();
    static final WritableBooleanPropertyKey EDIT_BUTTON_VISIBLE = new WritableBooleanPropertyKey();
    static final WritableBooleanPropertyKey NEW_FOLDER_BUTTON_VISIBLE =
            new WritableBooleanPropertyKey();
    static final WritableBooleanPropertyKey NEW_FOLDER_BUTTON_ENABLED =
            new WritableBooleanPropertyKey();
    static final WritableBooleanPropertyKey CHROME_ICON_VISIBLE = new WritableBooleanPropertyKey();
    // Items in the overflow menu before the close button; the menu is hidden while empty.
    static final WritableObjectPropertyKey<List<OverflowMenuItem>> OVERFLOW_MENU_ITEMS =
            new WritableObjectPropertyKey<>();
    // Can change within SelectableListToolbar which makes the model value to become stale.
    static final WritableObjectPropertyKey<Integer> NAVIGATION_BUTTON_STATE =
            new WritableObjectPropertyKey<>(/* skipEquality= */ true);
    static final WritableObjectPropertyKey<List<Integer>> SORT_MENU_IDS =
            new WritableObjectPropertyKey<>();
    static final WritableBooleanPropertyKey SORT_MENU_IDS_ENABLED =
            new WritableBooleanPropertyKey();
    static final WritableIntPropertyKey CHECKED_SORT_MENU_ID = new WritableIntPropertyKey();
    static final WritableIntPropertyKey CHECKED_VIEW_MENU_ID = new WritableIntPropertyKey();
    static final WritableBooleanPropertyKey SELECTION_MODE_SHOW_EDIT =
            new WritableBooleanPropertyKey();
    static final WritableBooleanPropertyKey SELECTION_MODE_SHOW_OPEN_IN_NEW_TAB =
            new WritableBooleanPropertyKey();
    static final WritableBooleanPropertyKey SELECTION_MODE_SHOW_OPEN_IN_INCOGNITO =
            new WritableBooleanPropertyKey();
    static final WritableBooleanPropertyKey SELECTION_MODE_SHOW_MOVE =
            new WritableBooleanPropertyKey();
    static final WritableBooleanPropertyKey SELECTION_MODE_SHOW_COPY_LINK =
            new WritableBooleanPropertyKey();
    static final WritableBooleanPropertyKey SELECTION_MODE_SHOW_MARK_READ =
            new WritableBooleanPropertyKey();
    static final WritableBooleanPropertyKey SELECTION_MODE_SHOW_MARK_UNREAD =
            new WritableBooleanPropertyKey();

    static final WritableObjectPropertyKey<Boolean> FAKE_SELECTION_STATE_CHANGE =
            new WritableObjectPropertyKey<>(/* skipEquality= */ true);

    /** Callables to delegate business logic back to the mediator */
    static final WritableObjectPropertyKey<Function<Integer, Boolean>> MENU_ID_CLICKED_FUNCTION =
            new WritableObjectPropertyKey<>();

    static final WritableObjectPropertyKey<Runnable> NAVIGATE_BACK_RUNNABLE =
            new WritableObjectPropertyKey<>();

    static final WritableObjectPropertyKey<View> NEXT_FOCUSABLE_VIEW =
            new WritableObjectPropertyKey<>();

    static final PropertyKey[] ALL_KEYS = {
        SELECTION_DELEGATE,
        TITLE,
        BOOKMARK_UI_MODE,
        SOFT_KEYBOARD_VISIBLE,
        IS_DIALOG_UI,
        DRAG_ENABLED,
        EDIT_BUTTON_VISIBLE,
        NEW_FOLDER_BUTTON_VISIBLE,
        NEW_FOLDER_BUTTON_ENABLED,
        CHROME_ICON_VISIBLE,
        OVERFLOW_MENU_ITEMS,
        NAVIGATION_BUTTON_STATE,
        SORT_MENU_IDS,
        SORT_MENU_IDS_ENABLED,
        CHECKED_SORT_MENU_ID,
        CHECKED_VIEW_MENU_ID,
        MENU_ID_CLICKED_FUNCTION,
        NAVIGATE_BACK_RUNNABLE,
        FAKE_SELECTION_STATE_CHANGE,
        SELECTION_MODE_SHOW_EDIT,
        SELECTION_MODE_SHOW_OPEN_IN_NEW_TAB,
        SELECTION_MODE_SHOW_OPEN_IN_INCOGNITO,
        SELECTION_MODE_SHOW_MOVE,
        SELECTION_MODE_SHOW_COPY_LINK,
        SELECTION_MODE_SHOW_MARK_READ,
        SELECTION_MODE_SHOW_MARK_UNREAD,
        NEXT_FOCUSABLE_VIEW
    };
}
