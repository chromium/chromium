// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/system_section.h"

#include "base/check.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/settings_utils.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"

#if !BUILDFLAG(IS_MAC)
#include "chrome/grit/branded_strings.h"
#endif

#if BUILDFLAG(IS_WIN) && BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "base/feature_list.h"
#include "chrome/browser/browser_features.h"
#endif

namespace settings_search {

namespace {

using mojom::SettingId;

constexpr int kGeneralBreadcrumbs[] = {IDS_SETTINGS_GENERAL};
#if BUILDFLAG(IS_MAC)
constexpr int kAppearanceBreadcrumbs[] = {IDS_SETTINGS_APPEARANCE};
#endif

}  // namespace

SystemSection::SystemSection(SettingsSearchRegistry* registry, Profile* profile)
    : SettingsSection(registry) {
  CHECK(profile);
  RegisterSearchItems(profile);
}

SystemSection::~SystemSection() = default;

void SystemSection::RegisterSearchItems(Profile* profile) {
  // Mirrors page_visibility.ts: guests don't get the General page.
  if (settings_utils::IsGuest(profile)) {
    return;
  }

  Page general(registry(), chrome::kGeneralSubPage, kGeneralBreadcrumbs);
#if !BUILDFLAG(IS_MAC)
  general.Add(SettingId::kBackgroundApps,
              IDS_SETTINGS_SYSTEM_BACKGROUND_APPS_LABEL,
              IDS_SETTINGS_TAG_BACKGROUND_APPS);
#endif
  general.Add(SettingId::kHardwareAcceleration,
              IDS_SETTINGS_SYSTEM_HARDWARE_ACCELERATION_LABEL,
              IDS_SETTINGS_TAG_HARDWARE_ACCELERATION);
#if BUILDFLAG(IS_WIN)
  // Mirrors loadTimeData "showProcessIsolationSetting".
  if (settings_utils::ShouldShowProcessIsolationSetting()) {
    general.Add(SettingId::kProcessIsolation,
                IDS_SETTINGS_SYSTEM_ISOLATION_STATE_LABEL,
                IDS_SETTINGS_TAG_PROCESS_ISOLATION);
  }
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  // Mirrors loadTimeData "showFeatureNotificationsSetting".
  if (base::FeatureList::IsEnabled(features::kRegisterOsUpdateHandlerWin)) {
    general.Add(SettingId::kFeatureNotifications,
                IDS_SETTINGS_SYSTEM_FEATURE_NOTIFICATIONS_LABEL);
  }
#endif
#endif
#if BUILDFLAG(IS_MAC)
  // TODO(b/571674268): Register on chrome::kGeneralSubPage with
  // kGeneralBreadcrumbs once browser.confirm_to_quit moves from
  // appearance_page_v2.html.ts to system_page.html.ts.
  Page(registry(), chrome::kAppearanceSubPage, kAppearanceBreadcrumbs)
      .Add(SettingId::kWarnBeforeQuitting,
           IDS_SETTINGS_WARN_BEFORE_QUITTING_PREF,
           IDS_SETTINGS_TAG_WARN_BEFORE_QUITTING);
#endif
  // Mirrors system_page.html.ts: the proxy row is always shown, even when
  // policy- or extension-controlled.
  general.Add(SettingId::kProxySettings,
              IDS_SETTINGS_SYSTEM_PROXY_SETTINGS_LABEL,
              IDS_SETTINGS_TAG_PROXY_SETTINGS);
}

}  // namespace settings_search
