// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/appearance_section.h"

#include "base/check.h"
#include "base/feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/tabs/organizer/organizer_panel_utils.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/settings_utils.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/search/ntp_features.h"

#if BUILDFLAG(IS_LINUX)
#include "base/functional/bind.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "ui/color/system_theme.h"
#include "ui/ozone/public/ozone_platform.h"
#endif

namespace settings_search {

namespace {

using mojom::SettingId;

constexpr int kAppearanceBreadcrumbs[] = {IDS_SETTINGS_APPEARANCE};
constexpr int kAccessibilityBreadcrumbs[] = {IDS_SETTINGS_ACCESSIBILITY};

// Shared by non-Linux registration and Linux theme pref updates.
void AddColorSchemeModeItem(SettingsSearchRegistry* registry) {
  SettingsSection::Page appearance(registry, chrome::kAppearanceSubPage,
                                   kAppearanceBreadcrumbs);
  appearance.Add(SettingId::kColorSchemeMode, IDS_SETTINGS_COLOR_SCHEME_MODE,
                 IDS_SETTINGS_TAG_COLOR_SCHEME_MODE);
}

}  // namespace

AppearanceSection::AppearanceSection(SettingsSearchRegistry* registry,
                                     Profile* profile)
    : SettingsSection(registry), profile_(profile) {
  CHECK(profile_);
  RegisterSearchItems();
}

AppearanceSection::~AppearanceSection() = default;

void AppearanceSection::RegisterSearchItems() {
  // Mirrors page_visibility.ts: guests don't get the Appearance page on
  // desktop, and on ChromeOS they don't get some of its controls.
  const bool is_guest = settings_utils::IsGuest(profile_);
#if !BUILDFLAG(IS_CHROMEOS)
  if (is_guest) {
    return;
  }
#endif
  Page(registry(), chrome::kAppearanceSubPage, /*breadcrumb_ids=*/{})
      .Add(SettingId::kAppearance, IDS_SETTINGS_APPEARANCE,
           IDS_SETTINGS_TAG_APPEARANCE);

  Page appearance(registry(), chrome::kAppearanceSubPage,
                  kAppearanceBreadcrumbs);
  appearance.Add(SettingId::kCustomizeToolbar, IDS_SETTINGS_CUSTOMIZE_TOOLBAR,
                 IDS_SETTINGS_TAG_CUSTOMIZE_TOOLBAR);
  appearance.Add(SettingId::kTabStripPosition, IDS_SETTINGS_TAB_STRIP_POSITION,
                 IDS_SETTINGS_TAG_TAB_STRIP_POSITION);
  appearance.Add(SettingId::kShowTabSearchButton,
                 IDS_SETTINGS_SHOW_TAB_SEARCH_BUTTON,
                 IDS_SETTINGS_TAG_SHOW_TAB_SEARCH_BUTTON);
  // Mirrors loadTimeData "showOrganizerPanelEnabled".
  if (!organizer_panel::IsOrganizerPanelFeatureEnabled()) {
    appearance.Add(SettingId::kShowSavedTabGroups,
                   IDS_SETTINGS_SHOW_TAB_GROUPS_IN_BOOKMARKS_BAR,
                   IDS_SETTINGS_TAG_SHOW_SAVED_TAB_GROUPS);
    appearance.Add(SettingId::kAutoPinNewTabGroups,
                   IDS_SETTINGS_AUTO_PIN_NEW_TAB_GROUPS,
                   IDS_SETTINGS_TAG_AUTO_PIN_NEW_TAB_GROUPS);
  }
  appearance.Add(SettingId::kSidePanelPosition,
                 IDS_SETTINGS_SIDE_PANEL_POSITION,
                 IDS_SETTINGS_TAG_SIDE_PANEL_POSITION);
  appearance.Add(SettingId::kFontSize, IDS_SETTINGS_FONT_SIZE_LABEL,
                 IDS_SETTINGS_TAG_FONT_SIZE);
  // TODO(b/549886348): Move to AccessibilitySection once it is implemented.
  Page(registry(), chrome::kAccessibilitySubPage, kAccessibilityBreadcrumbs)
      .AddLink(SettingId::kCustomizeFonts, chrome::kAccessibilityFontSubPage,
               IDS_SETTINGS_CUSTOMIZE_FONTS, IDS_SETTINGS_TAG_CUSTOMIZE_FONTS);
  appearance.Add(SettingId::kSplitViewDragAndDrop,
                 IDS_SETTINGS_ALLOW_SPLIT_VIEW_DRAG_AND_DROP,
                 IDS_SETTINGS_TAG_SPLIT_VIEW_DRAG_AND_DROP);

  if (!is_guest) {
    appearance.Add(SettingId::kThemes, IDS_SETTINGS_THEMES,
                   IDS_SETTINGS_TAG_THEME);
    appearance.Add(SettingId::kShowHomeButton, IDS_SETTINGS_SHOW_HOME_BUTTON,
                   IDS_SETTINGS_TAG_SHOW_HOME_BUTTON);
    // Mirrors loadTimeData "ntpSimplificationBookmarksBarEnabled".
    appearance.Add(SettingId::kShowBookmarksBar,
                   base::FeatureList::IsEnabled(
                       ntp_features::kNtpSimplificationBookmarkBar)
                       ? IDS_SETTINGS_BOOKMARKS_BAR
                       : IDS_SETTINGS_SHOW_BOOKMARKS_BAR,
                   IDS_SETTINGS_TAG_SHOW_BOOKMARKS_BAR);
    // Mirrors loadTimeData "showHoverCardImagesOption".
    appearance.Add(SettingId::kTabHoverCard,
                   base::FeatureList::IsEnabled(features::kTabHoverCardImages)
                       ? IDS_SETTINGS_HOVER_CARD_TITLE
                       : IDS_SETTINGS_SHOW_HOVER_CARD_MEMORY_USAGE_STANDALONE);
    appearance.Add(SettingId::kPageZoom, IDS_SETTINGS_PAGE_ZOOM_LABEL,
                   IDS_SETTINGS_TAG_PAGE_ZOOM);
  }

#if BUILDFLAG(IS_LINUX)
  // Mirrors loadTimeData "showCustomChromeFrame".
  if (ui::OzonePlatform::GetInstance()
          ->GetPlatformRuntimeProperties()
          .supports_server_side_window_decorations) {
    appearance.Add(SettingId::kShowWindowDecorations,
                   IDS_SHOW_WINDOW_DECORATIONS,
                   IDS_SETTINGS_TAG_SHOW_WINDOW_DECORATIONS);
  }
  pref_change_registrar_.Init(profile_->GetPrefs());
  pref_change_registrar_.Add(
      prefs::kCurrentThemeID,
      base::BindRepeating(&AppearanceSection::UpdateColorSchemeModeItem,
                          base::Unretained(this)));
  pref_change_registrar_.Add(
      prefs::kSystemTheme,
      base::BindRepeating(&AppearanceSection::UpdateColorSchemeModeItem,
                          base::Unretained(this)));
  UpdateColorSchemeModeItem();
#else
  AddColorSchemeModeItem(registry());
#endif
}

#if BUILDFLAG(IS_LINUX)
void AppearanceSection::UpdateColorSchemeModeItem() {
  const PrefService* prefs = profile_->GetPrefs();
  const auto system_theme =
      static_cast<ui::SystemTheme>(prefs->GetInteger(prefs::kSystemTheme));
  // Mirrors showColorSchemeMode_() in appearance_page.ts.
  const bool shown = !prefs->GetString(prefs::kCurrentThemeID).empty() ||
                     (system_theme != ui::SystemTheme::kGtk &&
                      system_theme != ui::SystemTheme::kQt);
  if (shown == color_scheme_mode_shown_) {
    return;
  }
  color_scheme_mode_shown_ = shown;
  if (!shown) {
    registry()->RemoveItem(SettingId::kColorSchemeMode);
    return;
  }
  AddColorSchemeModeItem(registry());
}
#endif

}  // namespace settings_search
