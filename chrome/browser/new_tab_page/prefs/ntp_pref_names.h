// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_NEW_TAB_PAGE_PREFS_NTP_PREF_NAMES_H_
#define CHROME_BROWSER_NEW_TAB_PAGE_PREFS_NTP_PREF_NAMES_H_

#include "build/build_config.h"

namespace ntp_prefs {

// Tracks whether the user has chosen to hide the shortcuts tiles on the NTP.
inline constexpr char kNtpShortcutsVisible[] = "ntp.shortcust_visible";

// Tracks whether the user has chosen to use custom links or most visited sites
// for the shortcut tiles on the NTP. This pref is migrated to
// `kNtpShortcutsType`.
inline constexpr char kNtpUseMostVisitedTiles[] = "ntp.use_most_visited_tiles";

// Tracks what type of shortcuts tiles to show. Values must stay in sync with
// `TileType` enum (0 = TopSites, 1 = CustomLinks). This pref is migrated to
// `kNtpCustomLinksVisible` and `kNtpEnterpriseShortcutsVisible`.
inline constexpr char kNtpShortcutsType[] = "ntp.shortcuts_type";

// Tracks whether the user has chosen to show custom links on the NTP.
// When false, the user has chosen to show top sites.
inline constexpr char kNtpCustomLinksVisible[] = "ntp.custom_links_visible";

// Tracks whether the user has chosen to hide the enterprise shortcuts tiles on
// the NTP.
inline constexpr char kNtpEnterpriseShortcutsVisible[] =
    "ntp.enterprise_shortcuts_visible";

// Tracks whether the user has chosen to hide the personal tiles on the NTP.
// Used when enterprise shortcuts are enabled and mixed with personal tiles.
inline constexpr char kNtpPersonalShortcutsVisible[] =
    "ntp.personal_shortcuts_visible";

// Tracks whether the user has chosen to show all most visited tiles on the NTP.
inline constexpr char kNtpShowAllMostVisitedTiles[] =
    "ntp.show_all_most_visited_tiles";

// Tracks the last time the staleness counter was updated for shortcuts.
inline constexpr char kNtpLastShortcutsStalenessUpdate[] =
    "ntp.last_shortcuts_staleness_update";

// Tracks the staleness counter for shortcuts.
inline constexpr char kNtpShortcutsStalenessCount[] =
    "ntp.shortcuts_staleness_count";

// Tracks whether shortcuts auto-removal for inactivity is disabled.
inline constexpr char kNtpShortcutsAutoRemovalDisabled[] =
    "ntp.shortcuts_auto_removal_disabled";

// Time of the previous New Tab Page navigation. The value predates the `ntp.`
// naming convention and must not change, since it is persisted.
inline constexpr char kNtpPrevNavigationTime[] =
    "NewTabPage.PrevNavigationTime";

// Tracks the last time the staleness counter was updated for modules.
inline constexpr char kNtpLastModuleStalenessUpdate[] =
    "ntp.last_module_staleness_update";

// Tracks the staleness counter for each module id.
inline constexpr char kNtpModuleStalenessCountDict[] =
    "ntp.module_staleness_count_dict";

// Tracks whether module auto-removal for inactivity is disabled for each
// module. A special key of "all_modules" indicates that the auto-removal is
// disabled for all modules.
inline constexpr char kNtpModulesAutoRemovalDisabledDict[] =
    "ntp.modules_auto_removal_disabled";

// Tracks whether the user has enabled animated doodles on the NTP.
inline constexpr char kNtpAnimatedDoodlesEnabled[] =
    "ntp.animated_doodles_enabled";

// Tracks whether the user has enabled doodle murals on the NTP.
inline constexpr char kNtpDoodleMuralsEnabled[] = "ntp.doodle_murals_enabled";

// Tracks how many times a user hovers on a NewTabPage tile link.
inline constexpr char kNtpMostVisitedTileHoverCount[] =
    "ntp.most_visited_tile_hover_count";

// Tracks how many times a user navigates to a NewTabPage tile link.
inline constexpr char kNtpMostVisitedTileNavigationCount[] =
    "ntp.most_visited_tile_navigation_count";

// Tracks the user's NTP widget platform presets and active preset selection
// as a dictionary containing the active preset id, per-preset widget layouts
// (order, grid spans, and enabled/disabled state), and the `previewing` and
// `onboarding_preset_selected` flags.
inline constexpr char kNtpWidgetPlatformPresets[] =
    "ntp.widget_platform_presets";

// Tracks how many NTP widget onboarding impressions have been recorded. Kept
// out of the observed presets dictionary so counting does not notify open NTPs.
inline constexpr char kNtpWidgetOnboardingImpressionCount[] =
    "ntp.widget_onboarding_impression_count";

// Tracks whether the user has enabled Focus Mode on the NTP.
inline constexpr char kNtpFocusModeEnabled[] = "ntp.focus_mode_enabled";

// Tracks whether the user has dismissed the browse widgets card on the NTP.
inline constexpr char kNtpWidgetPlatformBrowseWidgetsDismissed[] =
    "ntp.widget_platform_browse_widgets_dismissed";

// Ordered list of enabled shortcut keys (e.g. "bookmarks", "downloads")
// displayed in the Chrome Shortcuts NTP widget. Empty means default shortcuts.
inline constexpr char kNtpChromeShortcutsEnabledTypes[] =
    "ntp.chrome_shortcuts_enabled_types";

#if BUILDFLAG(IS_ANDROID)
// Boolean that is true once the NTP content suggestions surface has been shown,
// so the first-time user action is only recorded once. Migrated from the
// Android SharedPreferences key "content_suggestions_shown".
inline constexpr char kContentSuggestionsShown[] =
    "suggestions.content_suggestions_shown";

// Boolean that is true once the snackbar shown after the NTP theme tip bottom
// sheet or theme promo card has been shown. Migrated from the Android
// SharedPreferences key "Chrome.NtpCustomization.ThemeIsSnackbarShown".
inline constexpr char kNtpCustomizationThemeSnackbarShown[] =
    "ntp_customization.theme_snackbar_shown";

// Int64 time in milliseconds since the Unix epoch when the NTP theme tip bottom
// sheet was shown. Only set once the bottom sheet has been shown. Migrated from
// the Android SharedPreferences key
// "Chrome.NtpCustomization.ThemeTipBottomSheetShownTimestampMs".
inline constexpr char kNtpCustomizationThemeTipBottomSheetShownTimestamp[] =
    "ntp_customization.theme_tip_bottom_sheet_shown_timestamp";

// Integer storing the position of the AI Mode tile in the NTP Most Visited
// Tiles: 0 by default, N (> 0) after the user reordered it among custom
// shortcuts, or -1 if the user removed it. Migrated from the Android
// SharedPreferences key "Chrome.NtpAurora.AiModeTileIndex".
inline constexpr char kNtpMvtAiModeTileIndex[] = "ntp.mvt_ai_mode_tile_index";
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace ntp_prefs

#endif  // CHROME_BROWSER_NEW_TAB_PAGE_PREFS_NTP_PREF_NAMES_H_
