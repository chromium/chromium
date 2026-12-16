// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/on_startup_section.h"

#include "base/check.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/settings_utils.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"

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
}

}  // namespace settings_search
