// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.verify;

import android.app.Activity;
import android.content.Context;
import android.view.ContextMenu;
import android.view.ContextThemeWrapper;
import android.view.KeyEvent;
import android.view.MenuItem;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.TextView;

import androidx.annotation.Nullable;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.util.KeyEventUtils;

/** Unit tests for {@link UrlBarContextMenuHelper}. */
@RunWith(BaseRobolectricTestRunner.class)
public class UrlBarContextMenuHelperUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ContextMenu mContextMenu;
    @Mock private MenuItem mCopyMenuItem;
    @Mock private MenuItem mUndoMenuItem;
    @Mock private MenuItem mSelectAllMenuItem;
    @Mock private UrlBarContextMenuHelper.Delegate mDelegate;

    private TextView mAnchorView;
    private UrlBarContextMenuHelper mHelper;

    @Before
    public void setUp() {
        Context context =
                new ContextThemeWrapper(
                        ContextUtils.getApplicationContext(), R.style.Theme_BrowserUI_DayNight);
        mAnchorView = new EditText(context);
        mAnchorView.layout(0, 0, 100, 50);

        mHelper = new UrlBarContextMenuHelper(mAnchorView, mDelegate);
    }

    @After
    public void tearDown() {
        mHelper.destroy();
    }

    @Test
    public void testShowListMenu_addsMenuItems() {
        setupMockContextMenu();

        mHelper.showListMenu(mContextMenu);
        assertTrue(mHelper.getModelListForTesting().size() > 0);
    }

    @Test
    public void testDestroy_dismissesListMenuHost() {
        setupMockContextMenu();

        mHelper.showListMenu(mContextMenu);
        assertTrue(mHelper.getModelListForTesting().size() > 0);

        mHelper.destroy();
    }

    @Test
    public void testMenuItemClick_callsOnTextContextMenuItem() {
        mHelper.onMenuItemClicked(android.R.id.copy);
        verify(mDelegate).onTextContextMenuItem(android.R.id.copy);
    }

    @Test
    public void testMenuItemClick_manageSearchEngines() {
        mHelper.onMenuItemClicked(R.id.url_bar_manage_search_engines);
        verify(mDelegate).onTextContextMenuItem(R.id.url_bar_manage_search_engines);
    }

    @Test
    public void testMenuItemClick_pasteAndGo() {
        mHelper.onMenuItemClicked(R.id.url_bar_paste_and_go);
        verify(mDelegate).onTextContextMenuItem(R.id.url_bar_paste_and_go);
    }

    @Test
    public void testShowListMenu_filtersOutNonAllowedItems() {
        setupMockContextMenu(android.R.id.button1, null);

        assertFalse(mHelper.showListMenu(mContextMenu));
        assertEquals(0, mHelper.getModelListForTesting().size());
    }

    @Test
    public void testShowListMenu_returnsTrueWhenAttachedToWindow() {
        ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup();
        try {
            Activity activity = controller.get();
            activity.setTheme(R.style.Theme_BrowserUI_DayNight);
            TextView attachedAnchor = new EditText(activity);
            FrameLayout container = new FrameLayout(activity);
            container.addView(attachedAnchor);
            activity.setContentView(container);

            UrlBarContextMenuHelper attachedHelper =
                    new UrlBarContextMenuHelper(attachedAnchor, mDelegate);
            try {
                setupMockContextMenu();
                assertTrue(attachedHelper.showListMenu(mContextMenu));
            } finally {
                attachedHelper.destroy();
            }
        } finally {
            controller.close();
        }
    }

    @Test
    public void testShowListMenu_nonCheckableItemNotMarkedCheckable() {
        setupMockContextMenu();

        mHelper.showListMenu(mContextMenu);
        PropertyModel model = mHelper.getModelListForTesting().get(0).model;
        assertFalse(model.get(ListMenuItemProperties.CHECKABLE));
    }

    @Test
    public void testShowListMenu_ordersItemsAndAddsDividers() {
        configureMenuItem(mUndoMenuItem, android.R.id.undo, "Undo");
        configureMenuItem(mCopyMenuItem, android.R.id.copy, "Copy");
        configureMenuItem(mSelectAllMenuItem, android.R.id.selectAll, "Select all");

        doReturn(3).when(mContextMenu).size();
        doReturn(true).when(mContextMenu).hasVisibleItems();
        doReturn(mSelectAllMenuItem).when(mContextMenu).getItem(0);
        doReturn(mUndoMenuItem).when(mContextMenu).getItem(1);
        doReturn(mCopyMenuItem).when(mContextMenu).getItem(2);

        mHelper.showListMenu(mContextMenu);

        assertEquals(5, mHelper.getModelListForTesting().size());
        assertEquals(
                android.R.id.undo,
                mHelper.getModelListForTesting()
                        .get(0)
                        .model
                        .get(ListMenuItemProperties.MENU_ITEM_ID));
        assertEquals(
                android.R.id.copy,
                mHelper.getModelListForTesting()
                        .get(2)
                        .model
                        .get(ListMenuItemProperties.MENU_ITEM_ID));
        assertEquals(
                android.R.id.selectAll,
                mHelper.getModelListForTesting()
                        .get(4)
                        .model
                        .get(ListMenuItemProperties.MENU_ITEM_ID));
    }

    private void configureMenuItem(MenuItem item, int itemId, @Nullable String title) {
        doReturn(itemId).when(item).getItemId();
        if (title != null) {
            doReturn(title).when(item).getTitle();
            doReturn(true).when(item).isEnabled();
        }
        doReturn(true).when(item).isVisible();
    }

    private void setupMockContextMenu() {
        setupMockContextMenu(android.R.id.copy, "Copy");
    }

    private void setupMockContextMenu(int itemId, @Nullable String title) {
        doReturn(1).when(mContextMenu).size();
        doReturn(true).when(mContextMenu).hasVisibleItems();
        configureMenuItem(mCopyMenuItem, itemId, title);
        doReturn(mCopyMenuItem).when(mContextMenu).getItem(0);
    }

    @Test
    public void testShowListMenu_allowsAlwaysShowAiMode_checked() {
        verifyAlwaysShowAiMode(true);
    }

    @Test
    public void testShowListMenu_allowsAlwaysShowAiMode_unchecked() {
        verifyAlwaysShowAiMode(false);
    }

    @Test
    public void testOnKeyDown_togglesKeyboardContextMenuFlagAroundShowContextMenu() {
        ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup();
        try {
            Activity activity = controller.get();
            activity.setTheme(R.style.Theme_BrowserUI_DayNight);
            boolean[] flagDuringShow = new boolean[1];
            UrlBarContextMenuHelper[] helperRef = new UrlBarContextMenuHelper[1];
            EditText anchor =
                    new EditText(activity) {
                        @Override
                        public boolean showContextMenu(float x, float y) {
                            flagDuringShow[0] = helperRef[0].isKeyboardContextMenu();
                            return true;
                        }
                    };
            FrameLayout container = new FrameLayout(activity);
            container.addView(anchor);
            activity.setContentView(container);

            UrlBarContextMenuHelper helper = new UrlBarContextMenuHelper(anchor, mDelegate);
            helperRef[0] = helper;
            try {
                assertFalse(helper.isKeyboardContextMenu());
                KeyEvent shiftF10 =
                        new KeyEvent(
                                /* downTime= */ 0,
                                /* eventTime= */ 0,
                                KeyEvent.ACTION_DOWN,
                                KeyEvent.KEYCODE_F10,
                                /* repeat= */ 0,
                                KeyEvent.META_SHIFT_ON);
                assertTrue(helper.onKeyDown(KeyEvent.KEYCODE_F10, shiftF10));
                assertTrue(flagDuringShow[0]);
                assertFalse(helper.isKeyboardContextMenu());

                KeyEventUtils.setIsFromAlphabeticKeyboardForTesting(true);
                flagDuringShow[0] = false;
                KeyEvent menuKey =
                        new KeyEvent(
                                /* downTime= */ 0,
                                /* eventTime= */ 0,
                                KeyEvent.ACTION_DOWN,
                                KeyEvent.KEYCODE_MENU,
                                /* repeat= */ 0,
                                /* metaState= */ 0);
                assertTrue(helper.onKeyDown(KeyEvent.KEYCODE_MENU, menuKey));
                assertTrue(flagDuringShow[0]);
                assertFalse(helper.isKeyboardContextMenu());
            } finally {
                helper.destroy();
            }
        } finally {
            controller.close();
        }
    }

    private void verifyAlwaysShowAiMode(boolean isChecked) {
        setupMockContextMenu(R.id.url_bar_always_show_ai_mode, "Always show AI mode");
        doReturn(true).when(mCopyMenuItem).isCheckable();
        doReturn(isChecked).when(mCopyMenuItem).isChecked();

        mHelper.showListMenu(mContextMenu);
        assertEquals(1, mHelper.getModelListForTesting().size());

        ListItem item = mHelper.getModelListForTesting().get(0);
        PropertyModel model = item.model;
        assertEquals(
                R.id.url_bar_always_show_ai_mode, model.get(ListMenuItemProperties.MENU_ITEM_ID));
        int expectedIcon = isChecked ? R.drawable.ic_done_blue : 0;
        assertEquals(expectedIcon, model.get(ListMenuItemProperties.END_ICON_ID));
        assertTrue(model.get(ListMenuItemProperties.CHECKABLE));
        assertEquals(isChecked, model.get(ListMenuItemProperties.CHECKED));
    }

    @Test
    public void testShowListMenu_allowsRedo() {
        setupMockContextMenu(android.R.id.redo, "Redo");

        mHelper.showListMenu(mContextMenu);
        assertEquals(1, mHelper.getModelListForTesting().size());
        assertEquals(
                android.R.id.redo,
                mHelper.getModelListForTesting()
                        .get(0)
                        .model
                        .get(ListMenuItemProperties.MENU_ITEM_ID));
    }
}
