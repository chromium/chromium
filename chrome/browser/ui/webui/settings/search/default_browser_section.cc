// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/default_browser_section.h"

#include "base/check.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/settings_utils.h"
#include "chrome/grit/generated_resources.h"

namespace settings_search {

namespace {

using mojom::SettingId;

constexpr int kHomeBreadcrumbs[] = {IDS_SETTINGS_HOME};

}  // namespace

DefaultBrowserSection::DefaultBrowserSection(SettingsSearchRegistry* registry,
                                             Profile* profile)
    : SettingsSection(registry) {
  CHECK(profile);
  RegisterSearchItems(profile);
}

DefaultBrowserSection::~DefaultBrowserSection() = default;

void DefaultBrowserSection::RegisterSearchItems(Profile* profile) {
  // Mirrors page_visibility.ts and home_page.html.ts: guests don't show the
  // Default browser row on Home.
  if (settings_utils::IsGuest(profile)) {
    return;
  }

  Page(registry(), /*sub_page=*/"", kHomeBreadcrumbs)
      .Add(SettingId::kDefaultBrowser, IDS_SETTINGS_DEFAULT_BROWSER,
           IDS_SETTINGS_TAG_DEFAULT_BROWSER);
}

}  // namespace settings_search
