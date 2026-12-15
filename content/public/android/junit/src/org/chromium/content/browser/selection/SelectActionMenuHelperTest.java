// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser.selection;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.content_public.browser.test.util.SelectionTestUtils.assertIdsAreEqual;
import static org.chromium.content_public.browser.test.util.SelectionTestUtils.createResolveInfoWithActivityInfo;

import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.content.res.TypedArray;
import android.graphics.drawable.Drawable;
import android.view.Menu;
import android.view.View;
import android.widget.PopupMenu;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.RuntimeEnvironment;

import org.chromium.base.ContextUtils;
import org.chromium.base.SelectionActionMenuClientWrapper.DefaultItem;
import org.chromium.base.SelectionActionMenuClientWrapper.MenuType;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Feature;
import org.chromium.content.R;
import org.chromium.content_public.browser.selection.PendingSelectionMenu;
import org.chromium.content_public.browser.selection.SelectionActionMenuDelegate;
import org.chromium.content_public.browser.selection.SelectionMenuItem;
import org.chromium.content_public.browser.test.util.TestSelectionActionMenuDelegate;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Set;

/** Unit tests for {@link SelectActionMenuHelper}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SelectActionMenuHelperTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private SelectActionMenuHelper.TextSelectionCapabilitiesDelegate mCapabilities;
    @Mock private Context mContext;
    @Mock private TypedArray mTypedArray;
    @Mock private PackageManager mPackageManager;
    @Mock private Drawable mDrawable;

    private final SelectionActionMenuDelegate mDelegate = new TestSelectionActionMenuDelegate();

    private final SelectActionMenuHelper.ItemBuilder mBuilder =
            new SelectActionMenuHelper.ItemBuilder(mDelegate, MenuType.DROPDOWN, false, "");

    @Before
    public void setUp() {
        // Used to mock out getting menu item icons.
        when(mContext.obtainStyledAttributes(any(int[].class))).thenReturn(mTypedArray);
        when(mTypedArray.getResourceId(anyInt(), anyInt())).thenReturn(0);

        setCapabilities(
                Set.of(
                        DefaultItem.CUT,
                        DefaultItem.COPY,
                        DefaultItem.PASTE,
                        DefaultItem.SELECT_ALL,
                        DefaultItem.WEB_SEARCH,
                        DefaultItem.PASTE_AS_PLAIN_TEXT,
                        DefaultItem.SHARE));
    }

    @Test
    @Feature({"TextInput"})
    public void testDefaultMenuItemsOrder_floating() {
        PendingSelectionMenu pendingMenu = new PendingSelectionMenu(mContext);
        SelectActionMenuHelper.addDefaultItems(
                pendingMenu, mContext, mCapabilities, MenuType.FLOATING, mBuilder, mDelegate);
        List<SelectionMenuItem> menuItems = pendingMenu.getMenuItemsForTesting();
        assertEquals(7, menuItems.size());
        assertIdsAreEqual(R.id.select_action_menu_cut, menuItems.get(0).id);
        assertIdsAreEqual(R.id.select_action_menu_copy, menuItems.get(1).id);
        assertIdsAreEqual(android.R.id.paste, menuItems.get(2).id);
        assertIdsAreEqual(android.R.id.pasteAsPlainText, menuItems.get(3).id);
        assertIdsAreEqual(R.id.select_action_menu_share, menuItems.get(4).id);
        assertIdsAreEqual(R.id.select_action_menu_select_all, menuItems.get(5).id);
        assertIdsAreEqual(R.id.select_action_menu_web_search, menuItems.get(6).id);
    }

    @Test
    @Feature({"TextInput"})
    public void testDefaultMenuItemsOrder_dropdown() {
        PendingSelectionMenu pendingMenu = new PendingSelectionMenu(mContext);
        SelectActionMenuHelper.addDefaultItems(
                pendingMenu, mContext, mCapabilities, MenuType.DROPDOWN, mBuilder, mDelegate);
        List<SelectionMenuItem> menuItems = pendingMenu.getMenuItemsForTesting();
        assertEquals(7, menuItems.size());
        assertIdsAreEqual(R.id.select_action_menu_cut, menuItems.get(0).id);
        assertIdsAreEqual(R.id.select_action_menu_copy, menuItems.get(1).id);
        assertIdsAreEqual(android.R.id.paste, menuItems.get(2).id);
        assertIdsAreEqual(android.R.id.pasteAsPlainText, menuItems.get(3).id);
        assertIdsAreEqual(R.id.select_action_menu_share, menuItems.get(4).id);
        assertIdsAreEqual(R.id.select_action_menu_select_all, menuItems.get(5).id);
        assertIdsAreEqual(R.id.select_action_menu_web_search, menuItems.get(6).id);
    }

    @Test
    @Feature({"TextInput"})
    public void testOrderConstants() {
        PendingSelectionMenu pendingMenu = new PendingSelectionMenu(mContext);
        SelectActionMenuHelper.addDefaultItems(
                pendingMenu, mContext, mCapabilities, MenuType.FLOATING, mBuilder, mDelegate);
        List<SelectionMenuItem> menuItems = pendingMenu.getMenuItemsForTesting();
        assertEquals(7, menuItems.size());
        int defaultItemsOffset = SelectionMenuItem.ItemGroupOffset.DEFAULT_ITEMS - 1;
        assertEquals(defaultItemsOffset + DefaultItem.CUT, menuItems.get(0).order);
        assertEquals(defaultItemsOffset + DefaultItem.COPY, menuItems.get(1).order);
        assertEquals(defaultItemsOffset + DefaultItem.PASTE, menuItems.get(2).order);
        assertEquals(defaultItemsOffset + DefaultItem.PASTE_AS_PLAIN_TEXT, menuItems.get(3).order);
        assertEquals(defaultItemsOffset + DefaultItem.SHARE, menuItems.get(4).order);
        assertEquals(defaultItemsOffset + DefaultItem.SELECT_ALL, menuItems.get(5).order);
        assertEquals(defaultItemsOffset + DefaultItem.WEB_SEARCH, menuItems.get(6).order);
    }

    @Test
    @Feature({"TextInput"})
    public void testDefaultMenuItemsOrder_editable_cannotSelectAll() {
        when(mCapabilities.canSelectAll(MenuType.DROPDOWN)).thenReturn(false);
        PendingSelectionMenu pendingMenu = new PendingSelectionMenu(mContext);

        SelectActionMenuHelper.addDefaultItems(
                pendingMenu, mContext, mCapabilities, MenuType.DROPDOWN, mBuilder, mDelegate);
        List<SelectionMenuItem> menuItems = pendingMenu.getMenuItemsForTesting();
        assertEquals(6, menuItems.size());
        assertIdsAreEqual(R.id.select_action_menu_cut, menuItems.get(0).id);
        assertIdsAreEqual(R.id.select_action_menu_copy, menuItems.get(1).id);
        assertIdsAreEqual(android.R.id.paste, menuItems.get(2).id);
        assertIdsAreEqual(android.R.id.pasteAsPlainText, menuItems.get(3).id);
        assertIdsAreEqual(R.id.select_action_menu_share, menuItems.get(4).id);
        assertIdsAreEqual(R.id.select_action_menu_web_search, menuItems.get(5).id);
    }

    @Test
    @Feature({"TextInput"})
    public void testDisabledMenuItems_dropdown_areNotPresent() {
        setCapabilities(Set.of()); // Disable all capabilities

        PendingSelectionMenu pendingMenu = new PendingSelectionMenu(mContext);
        SelectActionMenuHelper.addDefaultItems(
                pendingMenu, mContext, mCapabilities, MenuType.DROPDOWN, mBuilder, mDelegate);
        List<SelectionMenuItem> menuItems = pendingMenu.getMenuItemsForTesting();
        assertEquals(0, menuItems.size());
    }

    @Test
    @Feature({"TextInput"})
    public void testDisabledMenuItems_floating_areNotPresent() {
        setCapabilities(Set.of()); // Disable all capabilities

        PendingSelectionMenu pendingMenu = new PendingSelectionMenu(mContext);
        SelectActionMenuHelper.addDefaultItems(
                pendingMenu, mContext, mCapabilities, MenuType.FLOATING, mBuilder, mDelegate);
        List<SelectionMenuItem> menuItems = pendingMenu.getMenuItemsForTesting();
        assertEquals(0, menuItems.size());
    }

    @Test
    @Feature({"TextInput"})
    public void testDefaultMenuItemsOrderUsingSelectionActionMenuDelegate_dropdown() {
        SelectionActionMenuDelegate selectionActionMenuDelegate =
                new TestSelectionActionMenuDelegate() {
                    @Override
                    public @DefaultItem int[] getDefaultMenuItemOrder(int menuType) {
                        return new @DefaultItem int[] {
                            DefaultItem.CUT,
                            DefaultItem.COPY,
                            DefaultItem.PASTE,
                            DefaultItem.PASTE_AS_PLAIN_TEXT,
                            DefaultItem.SELECT_ALL,
                            DefaultItem.SHARE,
                            DefaultItem.WEB_SEARCH
                        };
                    }
                };
        PendingSelectionMenu pendingMenu = new PendingSelectionMenu(mContext);

        SelectActionMenuHelper.addDefaultItems(
                pendingMenu,
                mContext,
                mCapabilities,
                MenuType.DROPDOWN,
                mBuilder,
                selectionActionMenuDelegate);
        List<SelectionMenuItem> menuItems = pendingMenu.getMenuItemsForTesting();
        assertEquals(7, menuItems.size());
        assertIdsAreEqual(R.id.select_action_menu_cut, menuItems.get(0).id);
        assertIdsAreEqual(R.id.select_action_menu_copy, menuItems.get(1).id);
        assertIdsAreEqual(android.R.id.paste, menuItems.get(2).id);
        assertIdsAreEqual(android.R.id.pasteAsPlainText, menuItems.get(3).id);
        assertIdsAreEqual(R.id.select_action_menu_select_all, menuItems.get(4).id);
        assertIdsAreEqual(R.id.select_action_menu_share, menuItems.get(5).id);
        assertIdsAreEqual(R.id.select_action_menu_web_search, menuItems.get(6).id);
    }

    @Test
    @Feature({"TextInput"})
    public void testDefaultMenuItemsOrderUsingSelectionActionMenuDelegate_floating() {
        SelectionActionMenuDelegate selectionActionMenuDelegate =
                new TestSelectionActionMenuDelegate() {
                    @Override
                    public @DefaultItem int[] getDefaultMenuItemOrder(int menuType) {
                        return new @DefaultItem int[] {
                            DefaultItem.CUT,
                            DefaultItem.COPY,
                            DefaultItem.PASTE,
                            DefaultItem.PASTE_AS_PLAIN_TEXT,
                            DefaultItem.SELECT_ALL,
                            DefaultItem.SHARE,
                            DefaultItem.WEB_SEARCH
                        };
                    }
                };
        PendingSelectionMenu pendingMenu = new PendingSelectionMenu(mContext);

        SelectActionMenuHelper.addDefaultItems(
                pendingMenu,
                mContext,
                mCapabilities,
                MenuType.FLOATING,
                mBuilder,
                selectionActionMenuDelegate);
        List<SelectionMenuItem> menuItems = pendingMenu.getMenuItemsForTesting();
        assertEquals(7, menuItems.size());
        assertIdsAreEqual(R.id.select_action_menu_cut, menuItems.get(0).id);
        assertIdsAreEqual(R.id.select_action_menu_copy, menuItems.get(1).id);
        assertIdsAreEqual(android.R.id.paste, menuItems.get(2).id);
        assertIdsAreEqual(android.R.id.pasteAsPlainText, menuItems.get(3).id);
        assertIdsAreEqual(R.id.select_action_menu_select_all, menuItems.get(4).id);
        assertIdsAreEqual(R.id.select_action_menu_share, menuItems.get(5).id);
        assertIdsAreEqual(R.id.select_action_menu_web_search, menuItems.get(6).id);
    }

    @Test
    @Feature({"TextInput"})
    public void testAddTextProcessingItems() {
        ContextUtils.initApplicationContextForTests(mContext);
        List<ResolveInfo> list2 = new ArrayList<>();
        ResolveInfo resolveInfo2 =
                spy(createResolveInfoWithActivityInfo("ProcessTextActivity2", true, mDrawable));
        list2.add(resolveInfo2);
        doReturn(mPackageManager).when(mContext).getPackageManager();
        when(mPackageManager.queryIntentActivities(any(Intent.class), anyInt())).thenReturn(list2);
        SelectionActionMenuDelegate selectionActionMenuDelegate =
                new TestSelectionActionMenuDelegate() {
                    @Override
                    public List<ResolveInfo> filterTextProcessingActivities(
                            @MenuType int menuType, List<ResolveInfo> activities) {
                        List<ResolveInfo> updatedSupportedItems = new ArrayList<>();
                        List<String> splitTextManagerApps = Arrays.asList("ProcessTextActivity2");
                        for (int i = 0; i < activities.size(); i++) {
                            ResolveInfo resolveInfo = activities.get(i);
                            if (resolveInfo.activityInfo == null
                                    || !splitTextManagerApps.contains(
                                            resolveInfo.activityInfo.packageName)) {
                                continue;
                            }
                            updatedSupportedItems.add(resolveInfo);
                        }
                        return updatedSupportedItems;
                    }
                };
        PendingSelectionMenu pendingMenu = new PendingSelectionMenu(mContext);
        SelectActionMenuHelper.addTextProcessingItems(
                pendingMenu,
                mContext,
                MenuType.FLOATING,
                false,
                true,
                "test",
                true,
                mBuilder,
                mDelegate);
        List<SelectionMenuItem> menuItems = pendingMenu.getMenuItemsForTesting();
        assertNotNull(menuItems);
        assertEquals(1, menuItems.size());
        assertNull(menuItems.get(0).getIcon(mContext));
        verify(resolveInfo2, never()).loadIcon(any());

        pendingMenu = new PendingSelectionMenu(mContext);
        SelectActionMenuHelper.addTextProcessingItems(
                pendingMenu,
                mContext,
                MenuType.FLOATING,
                false,
                true,
                "test",
                true,
                mBuilder,
                selectionActionMenuDelegate);
        menuItems = pendingMenu.getMenuItemsForTesting();
        assertNotNull(menuItems);
        assertTrue(menuItems.isEmpty());
    }

    @Test
    @Feature({"TextInput"})
    public void testAddTextProcessingItems_emptySelection() {
        PendingSelectionMenu pendingMenu = new PendingSelectionMenu(mContext);
        SelectActionMenuHelper.addTextProcessingItems(
                pendingMenu,
                mContext,
                MenuType.FLOATING,
                false,
                true,
                "",
                true,
                mBuilder,
                mDelegate);
        assertTrue(pendingMenu.getMenuItemsForTesting().isEmpty());
    }

    @Test
    @Feature({"TextInput"})
    public void setMenuItemOrder_doesNotSpillIntoNextGroup() {
        int largeOffset = 10000;
        SelectionMenuItem primaryAssistItem =
                new SelectionMenuItem.Builder("")
                        .setOrderAndCategory(
                                largeOffset, SelectionMenuItem.ItemGroupOffset.ASSIST_ITEMS)
                        .build();
        SelectionMenuItem defaultItem =
                new SelectionMenuItem.Builder("")
                        .setOrderAndCategory(
                                largeOffset, SelectionMenuItem.ItemGroupOffset.DEFAULT_ITEMS)
                        .build();
        SelectionMenuItem secondaryAssistItem =
                new SelectionMenuItem.Builder("")
                        .setOrderAndCategory(
                                largeOffset,
                                SelectionMenuItem.ItemGroupOffset.SECONDARY_ASSIST_ITEMS)
                        .build();

        assertTrue(primaryAssistItem.order < SelectionMenuItem.ItemGroupOffset.DEFAULT_ITEMS);
        assertTrue(defaultItem.order < SelectionMenuItem.ItemGroupOffset.SECONDARY_ASSIST_ITEMS);
        assertTrue(
                secondaryAssistItem.order
                        < SelectionMenuItem.ItemGroupOffset.TEXT_PROCESSING_ITEMS);
    }

    @Test
    @Feature({"TextInput"})
    public void testUntrustedIcons_areNotLoaded() {
        ContextUtils.initApplicationContextForTests(mContext);
        List<ResolveInfo> resolveInfoList = new ArrayList<>();
        ResolveInfo resolveInfo =
                spy(createResolveInfoWithActivityInfo("ProcessTextActivity2", true, mDrawable));
        resolveInfo.activityInfo.packageName = "ProcessTextActivity2";
        resolveInfoList.add(resolveInfo);
        doReturn(mPackageManager).when(mContext).getPackageManager();
        when(mPackageManager.queryIntentActivities(any(Intent.class), anyInt()))
                .thenReturn(resolveInfoList);
        SelectionActionMenuDelegate selectionActionMenuDelegate =
                new TestSelectionActionMenuDelegate() {
                    @Override
                    public boolean shouldLoadTextProcessingIcons() {
                        return false;
                    }
                };
        PendingSelectionMenu pendingMenu = new PendingSelectionMenu(mContext);
        SelectActionMenuHelper.addTextProcessingItems(
                pendingMenu,
                mContext,
                MenuType.FLOATING,
                false,
                true,
                "test",
                true,
                mBuilder,
                selectionActionMenuDelegate);
        List<SelectionMenuItem> menuItems = pendingMenu.getMenuItemsForTesting();
        assertNotNull(menuItems);
        assertEquals(1, menuItems.size());
        assertNull(menuItems.get(0).getIcon(mContext));
        verify(resolveInfo, never()).loadIcon(any());
    }

    @Test
    @Feature({"TextInput"})
    public void testUntrustedIcons_areLoaded_whenEnabledInDelegate() {
        ContextUtils.initApplicationContextForTests(mContext);
        List<ResolveInfo> resolveInfoList = new ArrayList<>();
        ResolveInfo resolveInfo =
                spy(createResolveInfoWithActivityInfo("ProcessTextActivity2", true, mDrawable));
        resolveInfo.activityInfo.packageName = "ProcessTextActivity2";
        resolveInfoList.add(resolveInfo);
        doReturn(mPackageManager).when(mContext).getPackageManager();
        when(mPackageManager.queryIntentActivities(any(Intent.class), anyInt()))
                .thenReturn(resolveInfoList);
        SelectionActionMenuDelegate selectionActionMenuDelegate =
                new TestSelectionActionMenuDelegate() {
                    @Override
                    public boolean shouldLoadTextProcessingIcons() {
                        return true;
                    }
                };
        PendingSelectionMenu pendingMenu = new PendingSelectionMenu(mContext);
        SelectActionMenuHelper.addTextProcessingItems(
                pendingMenu,
                mContext,
                MenuType.FLOATING,
                false,
                true,
                "test",
                true,
                mBuilder,
                selectionActionMenuDelegate);
        List<SelectionMenuItem> menuItems = pendingMenu.getMenuItemsForTesting();
        assertNotNull(menuItems);
        assertEquals(1, menuItems.size());
        assertEquals(mDrawable, menuItems.get(0).getIcon(mContext));
        verify(resolveInfo).loadIcon(any());
    }

    @Test
    @Feature({"TextInput"})
    public void testGetMenuAsActionMode_noDuplicateEntries() {
        Context context = RuntimeEnvironment.getApplication();
        Menu menu = new PopupMenu(context, new View(context)).getMenu();
        menu.add(Menu.NONE, 1, Menu.NONE, "HostAppItem");

        PendingSelectionMenu pendingMenu = new PendingSelectionMenu(mContext);
        pendingMenu.addMenuItem(
                new SelectionMenuItem.Builder("DelegateItem")
                        .setId(100)
                        .setGroupId(R.id.select_action_menu_delegate_items)
                        .setOrderAndCategory(0, SelectionMenuItem.ItemGroupOffset.ASSIST_ITEMS)
                        .build());

        pendingMenu.getMenuAsActionMode(menu);
        pendingMenu.getMenuAsActionMode(menu);

        assertEquals(2, menu.size());
        assertNotNull("Host app menu item should be preserved", menu.findItem(1));
        assertNotNull("Delegate menu item should be present", menu.findItem(100));
    }

    private void setCapabilities(Set<@DefaultItem Integer> capabilities) {
        when(mCapabilities.canCut()).thenReturn(capabilities.contains(DefaultItem.CUT));
        when(mCapabilities.canCopy()).thenReturn(capabilities.contains(DefaultItem.COPY));
        when(mCapabilities.canPaste()).thenReturn(capabilities.contains(DefaultItem.PASTE));
        when(mCapabilities.canSelectAll(anyInt()))
                .thenReturn(capabilities.contains(DefaultItem.SELECT_ALL));
        when(mCapabilities.canWebSearch(anyInt()))
                .thenReturn(capabilities.contains(DefaultItem.WEB_SEARCH));
        when(mCapabilities.canPasteAsPlainText())
                .thenReturn(capabilities.contains(DefaultItem.PASTE_AS_PLAIN_TEXT));
        when(mCapabilities.canShare(anyInt())).thenReturn(capabilities.contains(DefaultItem.SHARE));
    }
}
