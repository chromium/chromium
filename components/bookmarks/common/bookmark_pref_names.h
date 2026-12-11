// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Constants for the names of various bookmarks preferences.

#ifndef COMPONENTS_BOOKMARKS_COMMON_BOOKMARK_PREF_NAMES_H_
#define COMPONENTS_BOOKMARKS_COMMON_BOOKMARK_PREF_NAMES_H_

#include "build/build_config.h"

namespace bookmarks::prefs {

// Modifying bookmarks is completely disabled when this is set to false.
// This includes uploading bookmarks to a sync-ing account.
inline constexpr char kEditBookmarksEnabled[] = "bookmarks.editing_enabled";
// A list of bookmarks to include in a Managed Bookmarks root node. Each
// list item is a dictionary containing a "name" and an "url" entry, detailing
// the bookmark name and target URL respectively.
inline constexpr char kManagedBookmarks[] = "bookmarks.managed_bookmarks";
// String which specifies the Managed Bookmarks folder name
inline constexpr char kManagedBookmarksFolderName[] =
    "bookmarks.managed_bookmarks_folder_name";
// Time pref used to trigger a metric log for the storage computation of
// permanent nodes periodically.
inline constexpr char kBookmarkStorageComputationLastUpdatePref[] =
    "bookmark.storage_computation_last_update";
// Boolean which specifies whether the apps shortcut is visible on the bookmark
// bar.
inline constexpr char kShowAppsShortcutInBookmarkBar[] =
    "bookmark_bar.show_apps_shortcut";

// Boolean which specifies whether the saved tab groups are visible on the
// bookmark bar.
inline constexpr char kShowTabGroupsInBookmarkBar[] =
    "bookmark_bar.show_tab_groups";

// Boolean which specifies whether the Managed Bookmarks folder is visible on
// the bookmark bar.
inline constexpr char kShowManagedBookmarksInBookmarkBar[] =
    "bookmark_bar.show_managed_bookmarks";
// Boolean which specifies whether the bookmark bar is visible on all tabs.
inline constexpr char kShowBookmarkBar[] = "bookmark_bar.show_on_all_tabs";

// Integer pref which specifies the visibility state of the bookmark bar.
// Maps to bookmarks::BookmarkBarVisibilityState.
inline constexpr char kBookmarkBarVisibilityState[] =
    "bookmark_bar.visibility_state";

#if BUILDFLAG(IS_ANDROID)
// Boolean indicating whether the user chose to show the bookmark bar on this
// tablet. Unlike bookmarks::prefs::kShowBookmarkBar, it is not synced, and it
// is only meaningful once the user has set it. Migrated from the Android
// SharedPreferences key "Chrome.BookmarkBar.ShowBookmarkBar".
inline constexpr char kBookmarkBarDeviceShowBookmarkBar[] =
    "bookmark_bar.device_show_bookmark_bar";

// Integer containing the bookmarks::BookmarkBarVisibilityState the user chose
// for the bookmark bar on this tablet. Unlike
// bookmarks::prefs::kBookmarkBarVisibilityState, it is not synced, and it is
// only meaningful once the user has set it. Migrated from the Android
// SharedPreferences key "Chrome.BookmarkBar.BookmarkBarVisibilityState".
inline constexpr char kBookmarkBarDeviceVisibilityState[] =
    "bookmark_bar.device_visibility_state";

// String containing the serialized BookmarkId of the folder that new bookmarks
// were last saved to. Empty if no folder has been used yet. Migrated from the
// Android SharedPreferences key "enhanced_bookmark_last_used_parent_folder".
inline constexpr char kBookmarksLastUsedParentFolder[] =
    "bookmarks.last_used_parent_folder";

// String containing the URL of the bookmark manager folder that was last
// shown, used to reopen the bookmark manager in the same folder. Empty if
// unset. Migrated from the Android SharedPreferences key
// "enhanced_bookmark_last_used_url".
inline constexpr char kBookmarksLastUsedUrl[] = "bookmarks.last_used_url";

// Integer containing the BookmarkUiPrefs.BookmarkRowSortOrder used to sort
// bookmark manager rows. Migrated from the Android SharedPreferences key
// "Chrome.Bookmarks.BookmarkRowSortOrder".
inline constexpr char kBookmarksRowSortOrder[] = "bookmarks.row_sort_order";

// Integer containing the BookmarkUiPrefs.BookmarkRowDisplayPref (compact or
// visual) used to display bookmark manager rows. Migrated from the Android
// SharedPreferences key "Chrome.Bookmarks.BookmarkRowDisplay".
inline constexpr char kBookmarksRowDisplay[] = "bookmarks.row_display";
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace bookmarks::prefs

#endif  // COMPONENTS_BOOKMARKS_COMMON_BOOKMARK_PREF_NAMES_H_
