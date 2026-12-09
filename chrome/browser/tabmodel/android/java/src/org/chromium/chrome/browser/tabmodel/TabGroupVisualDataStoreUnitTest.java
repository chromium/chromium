// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils.UNSET_TAB_GROUP_TITLE;

import android.content.Context;
import android.content.SharedPreferences;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ContextUtils;
import org.chromium.base.Token;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.tab.TabGroupCollectionData;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.HashSet;
import java.util.Set;

/** Tests for {@link TabGroupVisualDataStore}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabGroupVisualDataStoreUnitTest {
    private static final int TAB_ID = 456;
    private static final TabGroupId TAB_GROUP_ID = TabGroupId.fromRawToken(new Token(123L, 456L));
    private static final String TAB_TITLE = "Tab";
    private static final int TAB_COLOR = 1;

    @Test
    public void testStoreAndGetTabGroupTitle() {
        TabGroupVisualDataStore.storeTabGroupTitle(TAB_GROUP_ID, TAB_TITLE);
        assertEquals(TAB_TITLE, TabGroupVisualDataStore.getTabGroupTitle(TAB_GROUP_ID));
    }

    @Test
    public void testStoreAndGetTabGroupTitle_Empty() {
        TabGroupVisualDataStore.storeTabGroupTitle(TAB_GROUP_ID, UNSET_TAB_GROUP_TITLE);
        assertEquals(UNSET_TAB_GROUP_TITLE, TabGroupVisualDataStore.getTabGroupTitle(TAB_GROUP_ID));
    }

    @Test
    public void testDeleteTabGroupTitle() {
        TabGroupVisualDataStore.storeTabGroupTitle(TAB_GROUP_ID, TAB_TITLE);
        assertEquals(TAB_TITLE, TabGroupVisualDataStore.getTabGroupTitle(TAB_GROUP_ID));

        TabGroupVisualDataStore.deleteTabGroupTitle(TAB_GROUP_ID);
        assertEquals(UNSET_TAB_GROUP_TITLE, TabGroupVisualDataStore.getTabGroupTitle(TAB_GROUP_ID));
    }

    @Test
    public void testStoreAndGetTabGroupColor() {
        TabGroupVisualDataStore.storeTabGroupColor(TAB_GROUP_ID, TAB_COLOR);
        assertEquals(TAB_COLOR, TabGroupVisualDataStore.getTabGroupColor(TAB_GROUP_ID));
    }

    @Test
    public void testDeleteTabGroupColor() {
        TabGroupVisualDataStore.storeTabGroupColor(TAB_GROUP_ID, TAB_COLOR);
        assertEquals(TAB_COLOR, TabGroupVisualDataStore.getTabGroupColor(TAB_GROUP_ID));

        TabGroupVisualDataStore.deleteTabGroupColor(TAB_GROUP_ID);
        assertEquals(
                TabGroupColorUtils.INVALID_COLOR_ID,
                TabGroupVisualDataStore.getTabGroupColor(TAB_GROUP_ID));
    }

    @Test
    public void testStoreAndGetTabGroupCollapsed() {
        TabGroupVisualDataStore.storeTabGroupCollapsed(TAB_GROUP_ID, /* isCollapsed= */ true);
        assertTrue(TabGroupVisualDataStore.getTabGroupCollapsed(TAB_GROUP_ID));

        TabGroupVisualDataStore.storeTabGroupCollapsed(TAB_GROUP_ID, /* isCollapsed= */ false);
        assertFalse(TabGroupVisualDataStore.getTabGroupCollapsed(TAB_GROUP_ID));
    }

    @Test
    public void testDeleteTabGroupCollapsed() {
        TabGroupVisualDataStore.storeTabGroupCollapsed(TAB_GROUP_ID, /* isCollapsed= */ true);
        assertTrue(TabGroupVisualDataStore.getTabGroupCollapsed(TAB_GROUP_ID));

        TabGroupVisualDataStore.deleteTabGroupCollapsed(TAB_GROUP_ID);
        assertFalse(TabGroupVisualDataStore.getTabGroupCollapsed(TAB_GROUP_ID));
    }

    @Test
    public void testDeleteAllVisualDataForGroup() {
        TabGroupVisualDataStore.storeTabGroupTitle(TAB_GROUP_ID, TAB_TITLE);
        TabGroupVisualDataStore.storeTabGroupColor(TAB_GROUP_ID, TAB_COLOR);
        TabGroupVisualDataStore.storeTabGroupCollapsed(TAB_GROUP_ID, /* isCollapsed= */ true);

        assertEquals(TAB_TITLE, TabGroupVisualDataStore.getTabGroupTitle(TAB_GROUP_ID));
        assertEquals(TAB_COLOR, TabGroupVisualDataStore.getTabGroupColor(TAB_GROUP_ID));
        assertTrue(TabGroupVisualDataStore.getTabGroupCollapsed(TAB_GROUP_ID));

        TabGroupVisualDataStore.deleteAllVisualDataForGroup(TAB_GROUP_ID);

        assertEquals(UNSET_TAB_GROUP_TITLE, TabGroupVisualDataStore.getTabGroupTitle(TAB_GROUP_ID));
        assertEquals(
                TabGroupColorUtils.INVALID_COLOR_ID,
                TabGroupVisualDataStore.getTabGroupColor(TAB_GROUP_ID));
        assertFalse(TabGroupVisualDataStore.getTabGroupCollapsed(TAB_GROUP_ID));
    }

    @Test
    public void testMigrateToTokenKeyedStorage() {
        Context context = ContextUtils.getApplicationContext();
        String rootIdKey = String.valueOf(TAB_ID);
        SharedPreferences titlePrefs =
                context.getSharedPreferences(
                        TabGroupVisualDataStore.TAB_GROUP_TITLES_FILE_NAME, Context.MODE_PRIVATE);
        SharedPreferences colorPrefs =
                context.getSharedPreferences(
                        TabGroupVisualDataStore.TAB_GROUP_COLORS_FILE_NAME, Context.MODE_PRIVATE);
        SharedPreferences collapsedPrefs =
                context.getSharedPreferences(
                        TabGroupVisualDataStore.TAB_GROUP_COLLAPSED_FILE_NAME,
                        Context.MODE_PRIVATE);

        titlePrefs.edit().putString(rootIdKey, TAB_TITLE).apply();
        colorPrefs.edit().putInt(rootIdKey, TAB_COLOR).apply();
        collapsedPrefs.edit().putBoolean(rootIdKey, true).apply();

        TabGroupVisualDataStore.migrateToTokenKeyedStorage(TAB_ID, TAB_GROUP_ID);

        assertFalse(titlePrefs.contains(rootIdKey));
        assertFalse(colorPrefs.contains(rootIdKey));
        assertFalse(collapsedPrefs.contains(rootIdKey));

        assertEquals(TAB_TITLE, TabGroupVisualDataStore.getTabGroupTitle(TAB_GROUP_ID));
        assertEquals(TAB_COLOR, TabGroupVisualDataStore.getTabGroupColor(TAB_GROUP_ID));
        assertTrue(TabGroupVisualDataStore.getTabGroupCollapsed(TAB_GROUP_ID));
    }

    @Test
    public void testDeleteTabGroupDataExcluding() {
        // 1. Store some data for three tab groups.
        TabGroupId tabGroupId1 = TabGroupId.fromRawToken(new Token(1L, 1L));
        TabGroupId tabGroupId2 = TabGroupId.fromRawToken(new Token(2L, 2L));
        TabGroupId tabGroupId3 = TabGroupId.fromRawToken(new Token(3L, 3L));
        String title1 = "Group 1";
        String title2 = "Group 2";
        String title3 = "Group 3";
        int color1 = 1;
        int color2 = 2;
        int color3 = 3;

        TabGroupVisualDataStore.storeTabGroupTitle(tabGroupId1, title1);
        TabGroupVisualDataStore.storeTabGroupColor(tabGroupId1, color1);
        TabGroupVisualDataStore.storeTabGroupCollapsed(tabGroupId1, /* isCollapsed= */ true);

        TabGroupVisualDataStore.storeTabGroupTitle(tabGroupId2, title2);
        TabGroupVisualDataStore.storeTabGroupColor(tabGroupId2, color2);
        // Do not store collapsed state for group 2 to test default values.

        TabGroupVisualDataStore.storeTabGroupTitle(tabGroupId3, title3);
        TabGroupVisualDataStore.storeTabGroupColor(tabGroupId3, color3);
        TabGroupVisualDataStore.storeTabGroupCollapsed(tabGroupId3, /* isCollapsed= */ true);

        // 2. Call deleteTabGroupDataExcluding with a subset of tab group IDs.
        Set<String> tabGroupIdsToKeep = new HashSet<>();
        tabGroupIdsToKeep.add(tabGroupId1.toString());
        TabGroupVisualDataStore.deleteTabGroupDataExcluding(tabGroupIdsToKeep);

        // 3. Verify that the data for the excluded tab group IDs is deleted.
        assertEquals(UNSET_TAB_GROUP_TITLE, TabGroupVisualDataStore.getTabGroupTitle(tabGroupId2));
        assertEquals(
                TabGroupColorUtils.INVALID_COLOR_ID,
                TabGroupVisualDataStore.getTabGroupColor(tabGroupId2));
        assertFalse(TabGroupVisualDataStore.getTabGroupCollapsed(tabGroupId2));
        assertEquals(UNSET_TAB_GROUP_TITLE, TabGroupVisualDataStore.getTabGroupTitle(tabGroupId3));
        assertEquals(
                TabGroupColorUtils.INVALID_COLOR_ID,
                TabGroupVisualDataStore.getTabGroupColor(tabGroupId3));
        assertFalse(TabGroupVisualDataStore.getTabGroupCollapsed(tabGroupId3));

        // 4. Verify that the data for the tab group IDs passed to the method is not deleted.
        assertEquals(title1, TabGroupVisualDataStore.getTabGroupTitle(tabGroupId1));
        assertEquals(color1, TabGroupVisualDataStore.getTabGroupColor(tabGroupId1));
        assertTrue(TabGroupVisualDataStore.getTabGroupCollapsed(tabGroupId1));
    }

    @Test
    public void testDeleteTabGroupDataExcluding_EmptySet() {
        // 1. Store some data for a tab group.
        TabGroupId tabGroupId1 = TabGroupId.fromRawToken(new Token(1L, 1L));
        String title1 = "Group 1";
        int color1 = 1;

        TabGroupVisualDataStore.storeTabGroupTitle(tabGroupId1, title1);
        TabGroupVisualDataStore.storeTabGroupColor(tabGroupId1, color1);
        TabGroupVisualDataStore.storeTabGroupCollapsed(tabGroupId1, /* isCollapsed= */ true);

        // 2. Call deleteTabGroupDataExcluding with an empty set.
        TabGroupVisualDataStore.deleteTabGroupDataExcluding(new HashSet<>());

        // 3. Verify that all data is deleted.
        assertEquals(UNSET_TAB_GROUP_TITLE, TabGroupVisualDataStore.getTabGroupTitle(tabGroupId1));
        assertEquals(
                TabGroupColorUtils.INVALID_COLOR_ID,
                TabGroupVisualDataStore.getTabGroupColor(tabGroupId1));
        assertFalse(TabGroupVisualDataStore.getTabGroupCollapsed(tabGroupId1));
    }

    @Test
    public void testDeleteTabGroupDataExcluding_KeepAll() {
        // 1. Store some data for two tab groups.
        TabGroupId tabGroupId1 = TabGroupId.fromRawToken(new Token(1L, 1L));
        TabGroupId tabGroupId2 = TabGroupId.fromRawToken(new Token(2L, 2L));
        String title1 = "Group 1";
        String title2 = "Group 2";
        int color1 = 1;
        int color2 = 2;

        TabGroupVisualDataStore.storeTabGroupTitle(tabGroupId1, title1);
        TabGroupVisualDataStore.storeTabGroupColor(tabGroupId1, color1);
        TabGroupVisualDataStore.storeTabGroupCollapsed(tabGroupId1, /* isCollapsed= */ true);

        TabGroupVisualDataStore.storeTabGroupTitle(tabGroupId2, title2);
        TabGroupVisualDataStore.storeTabGroupColor(tabGroupId2, color2);
        TabGroupVisualDataStore.storeTabGroupCollapsed(tabGroupId2, /* isCollapsed= */ true);

        // 2. Call deleteTabGroupDataExcluding with all tab group IDs.
        Set<String> tabGroupIdsToKeep = new HashSet<>();
        tabGroupIdsToKeep.add(tabGroupId1.toString());
        tabGroupIdsToKeep.add(tabGroupId2.toString());
        TabGroupVisualDataStore.deleteTabGroupDataExcluding(tabGroupIdsToKeep);

        // 3. Verify that no data is deleted.
        assertEquals(title1, TabGroupVisualDataStore.getTabGroupTitle(tabGroupId1));
        assertEquals(color1, TabGroupVisualDataStore.getTabGroupColor(tabGroupId1));
        assertTrue(TabGroupVisualDataStore.getTabGroupCollapsed(tabGroupId1));
        assertEquals(title2, TabGroupVisualDataStore.getTabGroupTitle(tabGroupId2));
        assertEquals(color2, TabGroupVisualDataStore.getTabGroupColor(tabGroupId2));
        assertTrue(TabGroupVisualDataStore.getTabGroupCollapsed(tabGroupId2));
    }

    @Test
    public void testCacheData() {
        TabGroupId tabGroupId = TabGroupId.fromRawToken(new Token(1L, 1L));
        String title = "Cached Group";
        int color = 5;
        boolean collapsed = true;

        TabGroupCollectionData data = createData(tabGroupId, title, color, collapsed);
        TabGroupCollectionData[] groups = {data};

        TabGroupVisualDataStore.cacheGroups(groups);

        assertEquals(title, TabGroupVisualDataStore.getTabGroupTitle(tabGroupId));
        assertEquals(color, TabGroupVisualDataStore.getTabGroupColor(tabGroupId));
        assertTrue(TabGroupVisualDataStore.getTabGroupCollapsed(tabGroupId));

        TabGroupVisualDataStore.removeCachedGroups(groups);
    }

    @Test
    public void testRemoveCachedData() {
        TabGroupId tabGroupId = TabGroupId.fromRawToken(new Token(1L, 1L));
        String title = "Cached Group";
        int color = 5;
        boolean collapsed = true;

        TabGroupCollectionData data = createData(tabGroupId, title, color, collapsed);
        TabGroupCollectionData[] groups = {data};

        TabGroupVisualDataStore.cacheGroups(groups);
        TabGroupVisualDataStore.removeCachedGroups(groups);

        assertEquals(UNSET_TAB_GROUP_TITLE, TabGroupVisualDataStore.getTabGroupTitle(tabGroupId));
        assertEquals(
                TabGroupColorUtils.INVALID_COLOR_ID,
                TabGroupVisualDataStore.getTabGroupColor(tabGroupId));
        assertFalse(TabGroupVisualDataStore.getTabGroupCollapsed(tabGroupId));
    }

    @Test
    public void testCachedDataPriority() {
        TabGroupId tabGroupId = TabGroupId.fromRawToken(new Token(1L, 1L));
        String cachedTitle = "Cached Title";
        int cachedColor = 10;
        boolean cachedCollapsed = true;

        String storedTitle = "Stored Title";
        int storedColor = 20;
        boolean storedCollapsed = false;

        TabGroupVisualDataStore.storeTabGroupTitle(tabGroupId, storedTitle);
        TabGroupVisualDataStore.storeTabGroupColor(tabGroupId, storedColor);
        TabGroupVisualDataStore.storeTabGroupCollapsed(tabGroupId, storedCollapsed);

        TabGroupCollectionData cachedData =
                createData(tabGroupId, cachedTitle, cachedColor, cachedCollapsed);
        TabGroupCollectionData[] cachedGroups = {cachedData};
        TabGroupVisualDataStore.cacheGroups(cachedGroups);

        assertEquals(cachedTitle, TabGroupVisualDataStore.getTabGroupTitle(tabGroupId));
        assertEquals(cachedColor, TabGroupVisualDataStore.getTabGroupColor(tabGroupId));
        assertTrue(TabGroupVisualDataStore.getTabGroupCollapsed(tabGroupId));

        TabGroupVisualDataStore.removeCachedGroups(cachedGroups);
        assertEquals(storedTitle, TabGroupVisualDataStore.getTabGroupTitle(tabGroupId));
        assertEquals(storedColor, TabGroupVisualDataStore.getTabGroupColor(tabGroupId));
        assertFalse(TabGroupVisualDataStore.getTabGroupCollapsed(tabGroupId));
    }

    private TabGroupCollectionData createData(
            TabGroupId tabGroupId, String title, int color, boolean collapsed) {
        TabGroupCollectionData data = mock(TabGroupCollectionData.class);
        when(data.getTabGroupId()).thenReturn(tabGroupId);
        when(data.getTitle()).thenReturn(title);
        when(data.getColor()).thenReturn(color);
        when(data.isCollapsed()).thenReturn(collapsed);
        return data;
    }
}
