// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/on_startup_section.h"

#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "build/build_config.h"
#include "chrome/browser/prefs/session_startup_pref.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/settings_utils.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/prefs/pref_service.h"

#if BUILDFLAG(IS_WIN)
#include "chrome/browser/startup/startup_features.h"
#include "chrome/grit/branded_strings.h"
#endif

namespace settings_search {

namespace {

using mojom::SettingId;

constexpr int kGeneralBreadcrumbs[] = {IDS_SETTINGS_GENERAL};

}  // namespace

OnStartupSection::OnStartupSection(SettingsSearchRegistry* registry,
                                   Profile* profile)
    : SettingsSection(registry) {
  CHECK(profile);
  RegisterSearchItems(profile);
}

OnStartupSection::~OnStartupSection() = default;

void OnStartupSection::RegisterSearchItems(Profile* profile) {
  // Mirrors page_visibility.ts: guests don't get the On startup settings on any
  // platform (including ChromeOS).
  if (settings_utils::IsGuest(profile)) {
    return;
  }

  Page general(registry(), chrome::kGeneralSubPage, kGeneralBreadcrumbs);
  general.Add(SettingId::kOnStartup, IDS_SETTINGS_ON_STARTUP,
              IDS_SETTINGS_TAG_ON_STARTUP);
#if BUILDFLAG(IS_WIN)
  // Mirrors loadTimeData "isForegroundLaunchFeatureEnabled".
  if (features::IsForegroundLaunchEnabled()) {
    general.Add(SettingId::kLaunchChromeOnWindowsStartup,
                IDS_SETTINGS_FOREGROUND_LAUNCH_ON_STARTUP_LABEL);
  }
#endif

  pref_change_registrar_.Init(profile->GetPrefs());
  auto update_callback = base::BindRepeating(
      &OnStartupSection::UpdateStartupUrlActionItems, base::Unretained(this));
  pref_change_registrar_.Add(prefs::kRestoreOnStartup, update_callback);
  pref_change_registrar_.Add(prefs::kURLsToRestoreOnStartup, update_callback);
  UpdateStartupUrlActionItems();
}

void OnStartupSection::UpdateStartupUrlActionItems() {
  const PrefService* prefs = pref_change_registrar_.prefs();
  // LINT.IfChange(ShowStartupUrlActions)
  const int restore_on_startup = prefs->GetInteger(prefs::kRestoreOnStartup);
  // Mirrors showStartupUrls_() in on_startup_page.ts and
  // shouldAllowUrlsEdit_() in startup_urls_page.ts.
  const bool shown =
      (restore_on_startup == SessionStartupPref::kPrefValueURLs ||
       restore_on_startup == SessionStartupPref::kPrefValueLastAndURLs) &&
      CHECK_DEREF(prefs->FindPreference(prefs::kURLsToRestoreOnStartup))
          .IsUserModifiable();
  // LINT.ThenChange(
  //     //chrome/browser/resources/settings/on_startup_page/on_startup_page.ts:ShowStartupUrls|
  //     //chrome/browser/resources/settings/on_startup_page/startup_urls_page.ts:ShouldAllowUrlsEdit)
  if (shown == startup_url_actions_shown_) {
    return;
  }
  startup_url_actions_shown_ = shown;
  if (!shown) {
    registry()->RemoveItem(SettingId::kOnStartupAddNewPage);
    registry()->RemoveItem(SettingId::kOnStartupUseCurrentPages);
    return;
  }
  Page general(registry(), chrome::kGeneralSubPage, kGeneralBreadcrumbs);
  general.Add(SettingId::kOnStartupAddNewPage,
              IDS_SETTINGS_ON_STARTUP_ADD_NEW_PAGE);
  general.Add(SettingId::kOnStartupUseCurrentPages,
              IDS_SETTINGS_ON_STARTUP_USE_CURRENT);
}

}  // namespace settings_search
