// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.chromium.base.ThreadUtils.assertOnUiThread;
import static org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils.UNSET_TAB_GROUP_TITLE;
import static org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils.isTitleUnset;

import android.content.SharedPreferences;

import org.chromium.base.shared_preferences.KeyPrefix;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileKeyedMap;
import org.chromium.chrome.browser.profiles.ProfileSharedPreferences;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabGroupCollectionData;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;

import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;

/**
 * Helper class to handle persistence of tab group metadata. This includes the title, color, and
 * collapsed state. This is not intended to be used directly. All access should route through the
 * {@link TabModel}.
 *
 * <p>Data is stored per profile. Off-the-record tab groups are stored with their original profile.
 */
@NullMarked
public class TabGroupVisualDataStore {
    static final String TAB_GROUP_TITLES_FILE_NAME = "tab_group_titles";
    static final String TAB_GROUP_COLLAPSED_FILE_NAME = "tab_group_collapsed";
    static final String TAB_GROUP_COLORS_FILE_NAME = "tab_group_colors";
    private static final String TAB_GROUP_TITLES_TOKEN_FILE_NAME = "tab_group_titles_token";
    private static final String TAB_GROUP_COLLAPSED_TOKEN_FILE_NAME = "tab_group_collapsed_token";
    private static final String TAB_GROUP_COLORS_TOKEN_FILE_NAME = "tab_group_colors_token";
    // Matches every key in a side-store file.
    private static final KeyPrefix ALL_KEYS = new KeyPrefix("*");
    private static final ProfileKeyedMap<Map<TabGroupId, TabGroupCollectionData>> sGroupsCache =
            new ProfileKeyedMap<>(
                    ProfileKeyedMap.ProfileSelection.REDIRECTED_TO_ORIGINAL,
                    ProfileKeyedMap.noRequiredCleanupAction());

    /**
     * Deletes all the data for keys not in {@code tabGroupTokenIdStrings}. This should only be
     * performed synchronously on the UI thread with an exhaustive list of in-use tab group ids from
     * all tab group models of the profile.
     *
     * @param profile The profile whose tab group data should be cleaned up.
     * @param tabGroupTokenIdStrings The set of all the stringified {@link TabGroupId}s that are
     *     known about.
     */
    public static void deleteTabGroupDataExcluding(
            Profile profile, Set<String> tabGroupTokenIdStrings) {
        assertOnUiThread();
        SharedPreferencesManager titles = getTokenTitleSharedPreferences(profile);
        SharedPreferencesManager colors = getTokenColorSharedPreferences(profile);
        SharedPreferencesManager collapsed = getTokenCollapsedSharedPreferences(profile);
        if (tabGroupTokenIdStrings.isEmpty()) {
            titles.getEditor().clear().apply();
            colors.getEditor().clear().apply();
            collapsed.getEditor().clear().apply();
            return;
        }
        deleteTabGroupDataExcludingForSharedPreference(
                titles, titles.readStringsWithPrefix(ALL_KEYS).keySet(), tabGroupTokenIdStrings);
        deleteTabGroupDataExcludingForSharedPreference(
                colors, colors.readIntsWithPrefix(ALL_KEYS).keySet(), tabGroupTokenIdStrings);
        deleteTabGroupDataExcludingForSharedPreference(
                collapsed,
                collapsed.readBooleansWithPrefix(ALL_KEYS).keySet(),
                tabGroupTokenIdStrings);
    }

    private static void deleteTabGroupDataExcludingForSharedPreference(
            SharedPreferencesManager prefs, Set<String> storedKeys, Set<String> tabGroupIds) {
        SharedPreferences.Editor editor = prefs.getEditor();
        Set<String> orphanedKeys = new HashSet<>(storedKeys);
        orphanedKeys.removeAll(tabGroupIds);
        for (String key : orphanedKeys) {
            editor.remove(key);
        }
        editor.apply();
    }

    /**
     * This method checks if visual data for the specified tab group is currently present in the
     * in-memory cache, populated during tab restore.
     *
     * <p>This is used to determine if a storage update is required to flush potentially dirty
     * cached data to SharedPreferences, even if the incoming value matches the cached value.
     *
     * <p>Package protected as all access should route through the {@link TabModel}.
     *
     * @param profile The profile of the tab group.
     * @param tabGroupId The identifier for the tab group.
     * @return True if the tab group data is currently cached, false otherwise.
     */
    /* package */ static boolean isTabGroupCachedForRestore(
            Profile profile, TabGroupId tabGroupId) {
        return getCachedData(profile, tabGroupId) != null;
    }

    /**
     * Stores the tab group title associated with {@code tabGroupId}.
     *
     * @param profile The profile of the tab group.
     * @param tabGroupId The identifier for the tab group.
     * @param title The tab group title to store.
     */
    /* package */ static void storeTabGroupTitle(
            Profile profile, TabGroupId tabGroupId, String title) {
        flushCachedData(profile, tabGroupId);
        if (isTitleUnset(title)) {
            deleteTabGroupTitle(profile, tabGroupId);
        } else {
            getTokenTitleSharedPreferences(profile).writeString(tabGroupId.toString(), title);
        }
    }

    /**
     * Deletes the stored tab group title associated with {@code tabGroupId}.
     *
     * @param profile The profile of the tab group.
     * @param tabGroupId The identifier for the tab group.
     */
    /* package */ static void deleteTabGroupTitle(Profile profile, TabGroupId tabGroupId) {
        flushCachedData(profile, tabGroupId);
        getTokenTitleSharedPreferences(profile).removeKey(tabGroupId.toString());
    }

    /**
     * Fetches the tab group title associated with {@code tabGroupId}.
     *
     * @param profile The profile of the tab group.
     * @param tabGroupId The identifier for the tab group.
     * @return The stored title of the target tab group, default value is {@link
     *     TabGroupTitleUtils#UNSET_TAB_GROUP_TITLE}. If the group is present in the cache, data
     *     will be read from there first.
     */
    /* package */ static String getTabGroupTitle(Profile profile, TabGroupId tabGroupId) {
        TabGroupCollectionData groupCollectionData = getCachedData(profile, tabGroupId);
        if (groupCollectionData != null) {
            return groupCollectionData.getTitle();
        }
        return getTokenTitleSharedPreferences(profile)
                .readString(tabGroupId.toString(), UNSET_TAB_GROUP_TITLE);
    }

    private static SharedPreferencesManager getTokenTitleSharedPreferences(Profile profile) {
        return getSideStore(profile, TAB_GROUP_TITLES_TOKEN_FILE_NAME);
    }

    /**
     * Stores the tab group color associated with {@code tabGroupId}.
     *
     * @param profile The profile of the tab group.
     * @param tabGroupId The identifier for the tab group.
     * @param color The tab group color {@link TabGroupColorId} to store.
     */
    /* package */ static void storeTabGroupColor(
            Profile profile, TabGroupId tabGroupId, @TabGroupColorId int color) {
        flushCachedData(profile, tabGroupId);
        getTokenColorSharedPreferences(profile).writeInt(tabGroupId.toString(), color);
    }

    /**
     * Deletes the stored tab group color associated with {@code tabGroupId}.
     *
     * @param profile The profile of the tab group.
     * @param tabGroupId The identifier for the tab group.
     */
    /* package */ static void deleteTabGroupColor(Profile profile, TabGroupId tabGroupId) {
        flushCachedData(profile, tabGroupId);
        getTokenColorSharedPreferences(profile).removeKey(tabGroupId.toString());
    }

    /**
     * Fetches the tab group color associated with {@code tabGroupId}.
     *
     * @param profile The profile of the tab group.
     * @param tabGroupId The identifier for the tab group.
     * @return The stored color of the target tab group, default value is {@link
     *     TabGroupColorUtils#INVALID_COLOR_ID}. If the group is present in the cache, data will be
     *     read from there first.
     */
    /* package */ static int getTabGroupColor(Profile profile, TabGroupId tabGroupId) {
        TabGroupCollectionData groupCollectionData = getCachedData(profile, tabGroupId);
        if (groupCollectionData != null) {
            return groupCollectionData.getColor();
        }
        return getTokenColorSharedPreferences(profile)
                .readInt(tabGroupId.toString(), TabGroupColorUtils.INVALID_COLOR_ID);
    }

    private static SharedPreferencesManager getTokenColorSharedPreferences(Profile profile) {
        return getSideStore(profile, TAB_GROUP_COLORS_TOKEN_FILE_NAME);
    }

    /**
     * Stores the collapsed state of the tab group associated with {@code tabGroupId}.
     *
     * @param profile The profile of the tab group.
     * @param tabGroupId The identifier for the tab group.
     * @param isCollapsed If the tab group is collapsed or expanded.
     */
    /* package */ static void storeTabGroupCollapsed(
            Profile profile, TabGroupId tabGroupId, boolean isCollapsed) {
        flushCachedData(profile, tabGroupId);
        if (isCollapsed) {
            getTokenCollapsedSharedPreferences(profile).writeBoolean(tabGroupId.toString(), true);
        } else {
            deleteTabGroupCollapsed(profile, tabGroupId);
        }
    }

    /**
     * Deletes the collapsed state of the tab group associated with {@code tabGroupId}.
     *
     * @param profile The profile of the tab group.
     * @param tabGroupId The identifier for the tab group.
     */
    /* package */ static void deleteTabGroupCollapsed(Profile profile, TabGroupId tabGroupId) {
        flushCachedData(profile, tabGroupId);
        getTokenCollapsedSharedPreferences(profile).removeKey(tabGroupId.toString());
    }

    /**
     * Fetches the collapsed state of the tab group associated with {@code tabGroupId}.
     *
     * @param profile The profile of the tab group.
     * @param tabGroupId The identifier for the tab group.
     * @return Whether the tab group is collapsed or expanded. If the group is present in the cache,
     *     data will be read from there first.
     */
    /* package */ static boolean getTabGroupCollapsed(Profile profile, TabGroupId tabGroupId) {
        TabGroupCollectionData groupCollectionData = getCachedData(profile, tabGroupId);
        if (groupCollectionData != null) {
            return groupCollectionData.isCollapsed();
        }
        return getTokenCollapsedSharedPreferences(profile)
                .readBoolean(tabGroupId.toString(), false);
    }

    private static SharedPreferencesManager getTokenCollapsedSharedPreferences(Profile profile) {
        return getSideStore(profile, TAB_GROUP_COLLAPSED_TOKEN_FILE_NAME);
    }

    /**
     * Deletes all visual data associated with a given tab group ID.
     *
     * @param profile The profile of the tab group.
     * @param tabGroupId The identifier for the tab group.
     */
    /* package */ static void deleteAllVisualDataForGroup(Profile profile, TabGroupId tabGroupId) {
        deleteTabGroupTitle(profile, tabGroupId);
        deleteTabGroupColor(profile, tabGroupId);
        deleteTabGroupCollapsed(profile, tabGroupId);
    }

    /**
     * Caches a list of tab group visual data. This data is higher priority to, and will be fetched
     * prior to data in SharedPrefs.
     *
     * @param profile The profile of the tab groups.
     * @param groups An array of {@link TabGroupCollectionData} objects representing the tab groups
     *     to cache.
     */
    public static void cacheGroups(Profile profile, TabGroupCollectionData[] groups) {
        if (groups.length == 0) return;
        Map<TabGroupId, TabGroupCollectionData> cache =
                sGroupsCache.getForProfile(profile, p -> new HashMap<>());
        for (TabGroupCollectionData data : groups) {
            cache.put(data.getTabGroupId(), data);
        }
    }

    /**
     * Removes the associated tab group data from the list of cached groups, if present.
     *
     * @param profile The profile of the tab groups.
     * @param groups An array of {@link TabGroupCollectionData} objects representing the cached tab
     *     groups to remove.
     */
    public static void removeCachedGroups(Profile profile, TabGroupCollectionData[] groups) {
        Map<TabGroupId, TabGroupCollectionData> cache = sGroupsCache.getForProfile(profile);
        if (cache == null) return;
        for (TabGroupCollectionData data : groups) {
            cache.remove(data.getTabGroupId());
        }
        if (cache.isEmpty()) {
            var removed = sGroupsCache.removeForProfile(profile);
            assert removed == cache;
        }
    }

    // Migration methods.

    /**
     * Migrates all visual data from root ID-based storage to token-based storage for a given tab
     * group.
     *
     * @param profile The profile of the tab group.
     * @param rootId The root ID of the tab group.
     * @param tabGroupId The identifier for the tab group.
     */
    /* package */ static void migrateToTokenKeyedStorage(
            Profile profile, int rootId, TabGroupId tabGroupId) {
        assert rootId != Tab.INVALID_TAB_ID;
        String rootIdKey = String.valueOf(rootId);

        SharedPreferencesManager titlePrefs = getSideStore(profile, TAB_GROUP_TITLES_FILE_NAME);
        String title = titlePrefs.readString(rootIdKey, UNSET_TAB_GROUP_TITLE);
        if (!isTitleUnset(title)) {
            storeTabGroupTitle(profile, tabGroupId, title);
            titlePrefs.removeKey(rootIdKey);
        }

        SharedPreferencesManager colorPrefs = getSideStore(profile, TAB_GROUP_COLORS_FILE_NAME);
        int color = colorPrefs.readInt(rootIdKey, TabGroupColorUtils.INVALID_COLOR_ID);
        if (color != TabGroupColorUtils.INVALID_COLOR_ID) {
            storeTabGroupColor(profile, tabGroupId, color);
            colorPrefs.removeKey(rootIdKey);
        }

        SharedPreferencesManager collapsedPrefs =
                getSideStore(profile, TAB_GROUP_COLLAPSED_FILE_NAME);
        if (collapsedPrefs.readBoolean(rootIdKey, false)) {
            storeTabGroupCollapsed(profile, tabGroupId, /* isCollapsed= */ true);
            collapsedPrefs.removeKey(rootIdKey);
        }
    }

    /**
     * Returns the side store {@code baseFileName} for {@code profile}. Off-the-record profiles use
     * the store of their original profile.
     */
    private static SharedPreferencesManager getSideStore(Profile profile, String baseFileName) {
        return ProfileSharedPreferences.getSideStore(profile.getOriginalProfile(), baseFileName);
    }

    private static @Nullable TabGroupCollectionData getCachedData(
            Profile profile, TabGroupId tabGroupId) {
        Map<TabGroupId, TabGroupCollectionData> cache = sGroupsCache.getForProfile(profile);
        return cache == null ? null : cache.get(tabGroupId);
    }

    /**
     * Removes the group data from the memory cache and ensures all its properties are persisted to
     * SharedPreferences. This prevents data loss for properties not currently being updated when
     * the cache entry is invalidated.
     *
     * @param profile The profile of the tab group.
     * @param tabGroupId The identifier for the tab group.
     */
    private static void flushCachedData(Profile profile, TabGroupId tabGroupId) {
        Map<TabGroupId, TabGroupCollectionData> cache = sGroupsCache.getForProfile(profile);
        if (cache == null) return;
        TabGroupCollectionData data = cache.remove(tabGroupId);
        if (data == null) return;
        if (cache.isEmpty()) {
            var removed = sGroupsCache.removeForProfile(profile);
            assert removed == cache;
        }

        String tabGroupIdString = tabGroupId.toString();

        SharedPreferences.Editor titleEditor = getTokenTitleSharedPreferences(profile).getEditor();
        String title = data.getTitle();
        if (isTitleUnset(title)) {
            titleEditor.remove(tabGroupIdString);
        } else {
            titleEditor.putString(tabGroupIdString, title);
        }
        titleEditor.apply();

        SharedPreferences.Editor colorEditor = getTokenColorSharedPreferences(profile).getEditor();
        @TabGroupColorId int color = data.getColor();
        if (color == TabGroupColorUtils.INVALID_COLOR_ID) {
            colorEditor.remove(tabGroupIdString);
        } else {
            colorEditor.putInt(tabGroupIdString, color);
        }
        colorEditor.apply();

        SharedPreferences.Editor collapsedEditor =
                getTokenCollapsedSharedPreferences(profile).getEditor();
        boolean isCollapsed = data.isCollapsed();
        if (isCollapsed) {
            collapsedEditor.putBoolean(tabGroupIdString, true);
        } else {
            collapsedEditor.remove(tabGroupIdString);
        }
        collapsedEditor.apply();
    }
}
