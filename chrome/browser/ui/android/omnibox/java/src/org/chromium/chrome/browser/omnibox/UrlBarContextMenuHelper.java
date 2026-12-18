// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import android.content.res.Resources;
import android.text.Layout;
import android.view.ContextMenu;
import android.view.KeyEvent;
import android.view.MenuItem;
import android.view.View;
import android.widget.TextView;

import androidx.annotation.Px;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.MathUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.components.browser_ui.widget.BrowserUiListMenuUtils;
import org.chromium.components.browser_ui.widget.ListItemBuilder;
import org.chromium.ui.listmenu.BasicListMenu;
import org.chromium.ui.listmenu.ListMenu;
import org.chromium.ui.listmenu.ListMenuDelegate;
import org.chromium.ui.listmenu.ListMenuHost;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.util.KeyEventUtils;
import org.chromium.ui.widget.RectProvider;
import org.chromium.ui.widget.ViewRectProvider;

import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** Helper for the UrlBar context menu. */
@NullMarked
class UrlBarContextMenuHelper {
    /** Interface providing the callback dependencies for the context menu. */
    public interface Delegate {
        /** See {@link android.widget.TextView#onTextContextMenuItem(int)} */
        void onTextContextMenuItem(int id);
    }

    private static final List<List<Integer>> ORDERED_MENU_GROUPS =
            List.of(
                    List.of(android.R.id.undo, android.R.id.redo),
                    List.of(
                            android.R.id.cut,
                            android.R.id.copy,
                            android.R.id.paste,
                            R.id.url_bar_paste_and_go,
                            R.id.url_bar_delete),
                    List.of(android.R.id.selectAll),
                    List.of(R.id.url_bar_manage_search_engines, R.id.url_bar_always_show_ai_mode));

    public static final float INVALID_TOUCH_COORDINATE = -1f;

    private final TextView mAnchorView;
    private final Delegate mDelegate;
    private final ModelList mListItems;
    private final ListMenuHost mListMenuHost;

    private float mTouchX = INVALID_TOUCH_COORDINATE;
    private float mTouchY = INVALID_TOUCH_COORDINATE;
    private boolean mIsKeyboardContextMenu;

    UrlBarContextMenuHelper(TextView anchorView, Delegate delegate) {
        mAnchorView = anchorView;
        mDelegate = delegate;
        mListItems = new ModelList();
        mListMenuHost = new ListMenuHost(mAnchorView, /* attrs= */ null);

        Resources res = mAnchorView.getContext().getResources();
        @Px int maxWidth = res.getDimensionPixelSize(R.dimen.url_bar_context_menu_max_width);
        mListMenuHost.tryToFitLargestItem(true);
        mListMenuHost.setMenuMaxWidth(maxWidth);
        // Ensure that the context menu does not occupy the entire screen and leaves space to click
        // outside to dismiss the menu.
        mListMenuHost.setMenuMaxHeight(
                mAnchorView.getRootView().getHeight()
                        - res.getDimensionPixelSize(R.dimen.min_touch_target_size));
        // Keep the soft keyboard visible while the omnibox context menu is up. The popup stays
        // focusable (for accessibility and key navigation) but does not take input-method focus;
        // otherwise showing it would move IME focus off the url bar and dismiss the keyboard,
        // making it flicker while the menu is open. See crbug.com/544573787.
        mListMenuHost.setKeepSoftInputVisible(true);
        mListMenuHost.setDelegate(createListMenuDelegate(), false);
    }

    void destroy() {
        mListMenuHost.dismiss();
    }

    void setTouchCoordinates(float x, float y) {
        mTouchX = x;
        mTouchY = y;
    }

    void clearTouchCoordinates() {
        mTouchX = INVALID_TOUCH_COORDINATE;
        mTouchY = INVALID_TOUCH_COORDINATE;
    }

    /**
     * Handles keyboard shortcuts that open the UrlBar context menu ({@code Shift+F10} and
     * unmodified {@link KeyEvent#KEYCODE_MENU} from a physical alphabetic keyboard).
     *
     * @return {@code true} if the key event was handled and the context menu was shown.
     */
    boolean onKeyDown(int keyCode, KeyEvent event) {
        if (!isContextMenuKey(keyCode, event)) return false;
        return showContextMenuForKeyboard();
    }

    /** Returns whether the current context menu creation was triggered by a keyboard shortcut. */
    boolean isKeyboardContextMenu() {
        return mIsKeyboardContextMenu;
    }

    private static boolean isContextMenuKey(int keyCode, KeyEvent event) {
        if (event.getRepeatCount() != 0) return false;
        if (keyCode == KeyEvent.KEYCODE_F10) {
            return event.hasModifiers(KeyEvent.META_SHIFT_ON);
        }
        return keyCode == KeyEvent.KEYCODE_MENU
                && event.hasNoModifiers()
                && KeyEventUtils.isFromAlphabeticKeyboard(event);
    }

    private boolean showContextMenuForKeyboard() {
        if (!mAnchorView.isEnabled() || !mAnchorView.isAttachedToWindow()) return false;

        int end = mAnchorView.getSelectionEnd();
        float anchorX = mAnchorView.getWidth() / 2f;
        float anchorY = mAnchorView.getHeight() / 2f;
        if (end >= 0) {
            mAnchorView.bringPointIntoView(end);
            Layout layout = mAnchorView.getLayout();
            if (layout != null) {
                int offset = MathUtils.clamp(end, 0, layout.getText().length());
                int line = layout.getLineForOffset(offset);
                anchorX =
                        layout.getPrimaryHorizontal(offset)
                                + mAnchorView.getTotalPaddingLeft()
                                - mAnchorView.getScrollX();
                // Subtract 1px from lineBottom so Editor's hit-test stays on `line` in wrapped
                // text while anchoring the popup at the bottom of the caret (matching desktop).
                anchorY =
                        Math.max(layout.getLineTop(line), layout.getLineBottom(line) - 1)
                                + mAnchorView.getTotalPaddingTop()
                                - mAnchorView.getScrollY();
            }
        }

        anchorX = MathUtils.clamp(anchorX, 0, mAnchorView.getWidth());
        anchorY = MathUtils.clamp(anchorY, 0, mAnchorView.getHeight());

        mIsKeyboardContextMenu = true;
        try {
            return mAnchorView.showContextMenu(anchorX, anchorY);
        } finally {
            mIsKeyboardContextMenu = false;
        }
    }

    /**
     * Populates and displays the context menu popup from {@code menu}.
     *
     * @param menu The Android {@link ContextMenu} populated by {@link UrlBar}.
     * @return {@code true} if the popup menu is now showing.
     */
    public boolean showListMenu(ContextMenu menu) {
        if (!menu.hasVisibleItems()) {
            return false;
        }

        Map<Integer, MenuItem> itemMap = new HashMap<>();
        for (int i = 0; i < menu.size(); i++) {
            MenuItem item = menu.getItem(i);
            if (item.isVisible()) {
                itemMap.put(item.getItemId(), item);
            }
        }

        mListItems.clear();
        boolean hasAddedAnyGroup = false;
        for (int groupIndex = 0; groupIndex < ORDERED_MENU_GROUPS.size(); groupIndex++) {
            List<Integer> group = ORDERED_MENU_GROUPS.get(groupIndex);
            boolean groupHasItem = false;
            for (int itemId : group) {
                MenuItem item = itemMap.get(itemId);
                if (item != null) {
                    if (hasAddedAnyGroup && !groupHasItem) {
                        mListItems.add(BasicListMenu.buildMenuDivider(false));
                    }
                    groupHasItem = true;
                    hasAddedAnyGroup = true;

                    mListItems.add(buildListItem(item, itemId));
                }
            }
        }

        if (mListItems.isEmpty()) {
            return false;
        }

        mListMenuHost.showMenu();
        return mListMenuHost.isMenuShowing();
    }

    private static ListItem buildListItem(MenuItem item, int itemId) {
        CharSequence title = item.getTitle();
        ListItemBuilder builder =
                new ListItemBuilder()
                        .withTitle(title != null ? title.toString() : "")
                        .withMenuId(itemId)
                        .withEnabled(item.isEnabled())
                        .withIsTextEllipsizedAtEnd(true);

        if (item.isCheckable() && item.isChecked()) {
            builder.withEndIconRes(R.drawable.ic_done_blue);
        }
        ListItem listItem = builder.build();
        if (item.isCheckable()) {
            listItem.model.set(ListMenuItemProperties.CHECKABLE, true);
            listItem.model.set(ListMenuItemProperties.CHECKED, item.isChecked());
        }
        return listItem;
    }

    private ListMenuDelegate createListMenuDelegate() {
        return new ListMenuDelegate() {
            @Override
            public ListMenu getListMenu() {
                return BrowserUiListMenuUtils.getBasicListMenu(
                        mAnchorView.getContext(),
                        mListItems,
                        (model, view) -> {
                            int id = model.get(ListMenuItemProperties.MENU_ITEM_ID);
                            onMenuItemClicked(id);
                        });
            }

            @Override
            public RectProvider getRectProvider(View view) {
                ViewRectProvider rectProvider = new ViewRectProvider(view);
                rectProvider.setIncludePadding(true);
                if (mTouchX != INVALID_TOUCH_COORDINATE && mTouchY != INVALID_TOUCH_COORDINATE) {
                    rectProvider.setInsetPx(
                            (int) mTouchX,
                            (int) mTouchY,
                            (int) (view.getWidth() - mTouchX),
                            (int) (view.getHeight() - mTouchY));
                }
                return rectProvider;
            }
        };
    }

    @VisibleForTesting
    void onMenuItemClicked(int id) {
        mDelegate.onTextContextMenuItem(id);
    }

    ModelList getModelListForTesting() {
        return mListItems;
    }
}
