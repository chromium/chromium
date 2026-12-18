// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/reset_section.h"

#include "base/check.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/settings_utils.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"

namespace settings_search {

namespace {

using mojom::SettingId;

constexpr int kGeneralBreadcrumbs[] = {IDS_SETTINGS_GENERAL};

}  // namespace

ResetSection::ResetSection(SettingsSearchRegistry* registry, Profile* profile)
    : SettingsSection(registry) {
  CHECK(profile);
  RegisterSearchItems(profile);
}

ResetSection::~ResetSection() = default;

void ResetSection::RegisterSearchItems(Profile* profile) {
  // Mirrors page_visibility.ts: guests don't get the General page on any
  // platform (including ChromeOS).
  if (settings_utils::IsGuest(profile)) {
    return;
  }

  // Mirrors reset_page.html.ts under SettingsRefresh2026: "Reset all settings"
  // opens the navigable /resetProfileSettings confirmation dialog.
  Page(registry(), chrome::kGeneralSubPage, kGeneralBreadcrumbs)
      .AddLink(SettingId::kResetSettings, chrome::kResetProfileSettingsSubPage,
               IDS_SETTINGS_RESET_ALL_SETTINGS,
               IDS_SETTINGS_TAG_RESET_SETTINGS);
}

}  // namespace settings_search
