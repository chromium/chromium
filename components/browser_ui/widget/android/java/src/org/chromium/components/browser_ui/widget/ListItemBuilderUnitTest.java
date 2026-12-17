// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.widget;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import static org.chromium.components.browser_ui.widget.ListItemBuilder.buildSimpleMenuItem;

import android.graphics.Bitmap;
import android.graphics.drawable.Drawable;
import android.view.View.OnClickListener;

import androidx.annotation.ColorRes;
import androidx.annotation.DrawableRes;
import androidx.annotation.IdRes;
import androidx.annotation.StringRes;
import androidx.annotation.StyleRes;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.ui.listmenu.ListItemType;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.listmenu.ListMenuSubmenuItemProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.Collections;
import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;

/** Unit tests for {@link ListItemBuilder}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ListItemBuilderUnitTest {
    @Mock private Bitmap mBitmap;
    @Mock private Drawable mDrawable;
    @Mock private OnClickListener mClickListener;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private static final @StringRes int FAKE_TITLE_ID = R.string.search_menu_title;
    private static final @IdRes int FAKE_MENU_ID = R.id.menu;
    private static final @DrawableRes int FAKE_START_ICON_ID = R.drawable.ic_call_answer;
    private static final @DrawableRes int FAKE_END_ICON_ID = R.drawable.ic_call_decline;
    private static final @ColorRes int FAKE_TINT_ID = R.color.background_material_light;
    private static final @StyleRes int FAKE_STYLE_ID = R.style.Base_AlertDialog_AppCompat;
    private static final String FAKE_TITLE_STRING = "TITLE";
    private static final String FAKE_CONTENT_DESC = "DESCRIPTION";

    @Test
    public void testBuild_defaultValues() {
        ListItem listItem = new ListItemBuilder().build();
        PropertyModel model = listItem.model;

        assertEquals(ListItemType.MENU_ITEM, listItem.type);
        assertTrue(model.get(ListMenuItemProperties.ENABLED));
        assertEquals(
                BrowserUiListMenuUtils.getDefaultTextAppearanceStyle(),
                model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
        assertEquals(
                BrowserUiListMenuUtils.getDefaultIconTintColorStateListId(),
                model.get(ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID));

        assertNull(model.get(ListMenuItemProperties.TITLE));
        assertEquals(0, model.get(ListMenuItemProperties.TITLE_ID));
        assertNull(model.get(ListMenuItemProperties.SHORTCUT_TEXT));
        assertFalse(model.get(ListMenuItemProperties.IS_TEXT_ELLIPSIZED_AT_END));
        assertNull(model.get(ListMenuItemProperties.CONTENT_DESCRIPTION));
    }

    @Test
    public void testBuild_withAllProperties_nonIncognito() {
        ListItemBuilder builder =
                new ListItemBuilder()
                        .withTitle(FAKE_TITLE_STRING)
                        .withTitleRes(FAKE_TITLE_ID)
                        .withMenuId(FAKE_MENU_ID)
                        .withStartIconRes(FAKE_START_ICON_ID)
                        .withEndIconRes(FAKE_END_ICON_ID)
                        .withEnabled(false)
                        .withContentDescription(FAKE_CONTENT_DESC)
                        .withIsTextEllipsizedAtEnd(true)
                        .withIsIncognito(false)
                        .withIconTintColorStateList(FAKE_TINT_ID)
                        .withTextAppearanceStyle(FAKE_STYLE_ID);

        ListItem listItem = builder.build();
        PropertyModel model = listItem.model;

        assertEquals(FAKE_TITLE_STRING, model.get(ListMenuItemProperties.TITLE));
        assertEquals(
                "Title ID should not be set when String title exists",
                0,
                model.get(ListMenuItemProperties.TITLE_ID));
        assertEquals(FAKE_MENU_ID, model.get(ListMenuItemProperties.MENU_ITEM_ID));
        assertEquals(FAKE_START_ICON_ID, model.get(ListMenuItemProperties.START_ICON_ID));
        assertEquals(FAKE_END_ICON_ID, model.get(ListMenuItemProperties.END_ICON_ID));
        assertFalse(model.get(ListMenuItemProperties.ENABLED));
        assertEquals(FAKE_CONTENT_DESC, model.get(ListMenuItemProperties.CONTENT_DESCRIPTION));
        assertTrue(model.get(ListMenuItemProperties.IS_TEXT_ELLIPSIZED_AT_END));

        // Custom appearance/tint should override defaults.
        assertEquals(FAKE_STYLE_ID, model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
        assertEquals(FAKE_TINT_ID, model.get(ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID));
    }

    @Test
    public void testBuild_withSwitch() {
        ListItem listItem =
                new ListItemBuilder()
                        .withTitle("Captions")
                        .withSwitch(true)
                        .withClickListener(v -> {})
                        .build();
        assertEquals(BrowserUiListMenuUtils.MENU_ITEM_WITH_SWITCH, listItem.type);
        assertTrue(listItem.model.get(ListMenuItemProperties.CHECKED));
        assertEquals("Captions", listItem.model.get(ListMenuItemProperties.TITLE));

        // A switch only changes through its click listener.
        ListItemBuilder noClickListener = new ListItemBuilder().withSwitch(true);
        assertThrows(AssertionError.class, noClickListener::build);
    }

    @Test
    public void testBuild_titleIdOnly() {
        ListItem listItem = new ListItemBuilder().withTitleRes(FAKE_TITLE_ID).build();
        PropertyModel model = listItem.model;

        assertEquals(FAKE_TITLE_ID, model.get(ListMenuItemProperties.TITLE_ID));
        assertNull(model.get(ListMenuItemProperties.TITLE));
    }

    @Test
    public void testBuildSimpleMenuItem() {
        ListItem listItem = buildSimpleMenuItem(FAKE_TITLE_ID);
        PropertyModel model = listItem.model;

        assertEquals(FAKE_TITLE_ID, model.get(ListMenuItemProperties.TITLE_ID));
        assertNull(model.get(ListMenuItemProperties.TITLE));
    }

    @Test
    public void testBuild_incognito_withDefaults() {
        ListItem listItem = new ListItemBuilder().withIsIncognito(true).build();
        PropertyModel model = listItem.model;

        assertEquals(
                R.style.TextAppearance_DensityAdaptive_TextLarge_Primary_Baseline_Light,
                model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
        assertEquals(
                R.style.TextAppearance_TextMedium_Secondary_Baseline_Light,
                model.get(ListMenuItemProperties.SHORTCUT_TEXT_APPEARANCE_ID));
        assertEquals(
                R.color.default_icon_color_light_tint_list,
                model.get(ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID));
    }

    @Test
    public void testBuild_incognito_withCustomStyles() {
        ListItem listItem =
                new ListItemBuilder()
                        .withIsIncognito(true)
                        .withTextAppearanceStyle(FAKE_STYLE_ID)
                        .withIconTintColorStateList(FAKE_TINT_ID)
                        .build();
        PropertyModel model = listItem.model;

        assertEquals(FAKE_STYLE_ID, model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
        assertEquals(FAKE_TINT_ID, model.get(ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID));
    }

    @Test
    public void testBuild_noContentDescription() {
        ListItem listItem = new ListItemBuilder().build();
        PropertyModel model = listItem.model;

        assertNull(
                "Content description should not be present in the model if not set",
                model.get(ListMenuItemProperties.CONTENT_DESCRIPTION));
    }

    @Test
    public void testBuild_noEllipsize() {
        ListItem listItem = new ListItemBuilder().build();
        PropertyModel model = listItem.model;

        assertFalse(
                "Ellipsize property should not be present or false in the model if not set",
                model.get(ListMenuItemProperties.IS_TEXT_ELLIPSIZED_AT_END));
    }

    @Test
    public void testBuild_withStartIconBitmap() {
        ListItem listItem = new ListItemBuilder().withStartIconBitmap(mBitmap).build();
        assertEquals(mBitmap, listItem.model.get(ListMenuItemProperties.START_ICON_BITMAP));
    }

    @Test
    public void testBuild_withStartIconDrawable() {
        ListItem listItem = new ListItemBuilder().withStartIconDrawable(mDrawable).build();
        assertEquals(mDrawable, listItem.model.get(ListMenuItemProperties.START_ICON_DRAWABLE));
    }

    @Test
    public void testBuild_withClickListener() {
        ListItem listItem = new ListItemBuilder().withClickListener(mClickListener).build();
        assertEquals(mClickListener, listItem.model.get(ListMenuItemProperties.CLICK_LISTENER));
    }

    @Test
    public void testBuild_withSubmenu() {
        List<ListItem> submenuItems = Collections.singletonList(new ListItemBuilder().build());
        ListItem listItem =
                new ListItemBuilder()
                        .withTitle(FAKE_TITLE_STRING)
                        .withSubmenuItems(submenuItems)
                        .build();

        assertEquals(ListItemType.MENU_ITEM_WITH_SUBMENU, listItem.type);
        assertEquals(FAKE_TITLE_STRING, listItem.model.get(ListMenuItemProperties.TITLE));
        assertEquals(
                submenuItems,
                listItem.model.get(ListMenuSubmenuItemProperties.SUBMENU_PROVIDER).get());
    }

    @Test
    public void testBuild_withSubmenuProvider() {
        AtomicInteger callCount = new AtomicInteger();
        List<ListItem> submenuItems = Collections.singletonList(new ListItemBuilder().build());
        ListItem listItem =
                new ListItemBuilder()
                        .withTitle(FAKE_TITLE_STRING)
                        .withSubmenuProvider(
                                () -> {
                                    callCount.incrementAndGet();
                                    return submenuItems;
                                })
                        .build();

        assertEquals(0, callCount.get());
        assertEquals(ListItemType.MENU_ITEM_WITH_SUBMENU, listItem.type);
        assertEquals(FAKE_TITLE_STRING, listItem.model.get(ListMenuItemProperties.TITLE));
        assertEquals(
                submenuItems,
                listItem.model.get(ListMenuSubmenuItemProperties.SUBMENU_PROVIDER).get());
        assertEquals(1, callCount.get());
    }

    @Test
    public void testBuild_submenu_incognito() {
        List<ListItem> submenuItems = Collections.singletonList(new ListItemBuilder().build());
        ListItem listItem =
                new ListItemBuilder()
                        .withTitle(FAKE_TITLE_STRING)
                        .withSubmenuItems(submenuItems)
                        .withIsIncognito(true)
                        .build();

        PropertyModel model = listItem.model;
        assertEquals(ListItemType.MENU_ITEM_WITH_SUBMENU, listItem.type);
        assertEquals(FAKE_TITLE_STRING, model.get(ListMenuItemProperties.TITLE));
        assertEquals(submenuItems, model.get(ListMenuSubmenuItemProperties.SUBMENU_PROVIDER).get());
        assertEquals(
                R.style.TextAppearance_DensityAdaptive_TextLarge_Primary_Baseline_Light,
                model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
        assertEquals(
                R.color.default_icon_color_light_tint_list,
                model.get(ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID));
    }

    @Test
    public void testBuild_noTint() {
        ListItem listItem = new ListItemBuilder().withShouldTintIcon(false).build();
        PropertyModel model = listItem.model;

        assertEquals(
                "Icon tint should be 0 when tinting is disabled",
                0,
                model.get(ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID));
    }

    @Test
    public void testBuild_noTint_incognito() {
        ListItem listItem =
                new ListItemBuilder().withIsIncognito(true).withShouldTintIcon(false).build();
        PropertyModel model = listItem.model;

        assertEquals(
                "Icon tint should be 0 when tinting is disabled in incognito",
                0,
                model.get(ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID));
    }

    @Test
    public void testBuild_withStartIconWidth() {
        int width = 12;
        ListItem listItem = new ListItemBuilder().withStartIconWidth(width).build();
        assertEquals(width, (int) listItem.model.get(ListMenuItemProperties.START_ICON_WIDTH));
    }

    @Test
    public void testBuild_withShortcutText() {
        String shortcutText = "Ctrl+T";
        ListItem listItem = new ListItemBuilder().withShortcutText(shortcutText).build();
        assertEquals(shortcutText, listItem.model.get(ListMenuItemProperties.SHORTCUT_TEXT));
    }

    @Test
    public void testBuild_withSubtitleAndEllipsize() {
        ListItem listItem =
                new ListItemBuilder()
                        .withTitle(FAKE_TITLE_STRING)
                        .withSubtitle("Subtitle text")
                        .withSubtitleTextAppearanceStyle(FAKE_STYLE_ID)
                        .withIsSubtitleEllipsizedAtEnd(true)
                        .build();
        PropertyModel model = listItem.model;

        assertEquals("Subtitle text", model.get(ListMenuItemProperties.SUBTITLE));
        assertEquals(FAKE_STYLE_ID, model.get(ListMenuItemProperties.SUBTITLE_TEXT_APPEARANCE_ID));
        assertTrue(model.get(ListMenuItemProperties.IS_SUBTITLE_ELLIPSIZED_AT_END));
    }

    @Test
    public void testBuild_withSubtitleEllipsizeIgnoredWithoutSubtitle() {
        ListItem listItem =
                new ListItemBuilder()
                        .withTitle(FAKE_TITLE_STRING)
                        .withIsSubtitleEllipsizedAtEnd(true)
                        .build();
        assertFalse(listItem.model.get(ListMenuItemProperties.IS_SUBTITLE_ELLIPSIZED_AT_END));
    }
}
