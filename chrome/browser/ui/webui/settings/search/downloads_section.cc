// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/downloads_section.h"

#include "base/check.h"
#include "build/build_config.h"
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

DownloadsSection::DownloadsSection(SettingsSearchRegistry* registry,
                                   Profile* profile)
    : SettingsSection(registry) {
  CHECK(profile);
  RegisterSearchItems(profile);
}

DownloadsSection::~DownloadsSection() = default;

void DownloadsSection::RegisterSearchItems(Profile* profile) {
  // Mirrors page_visibility.ts: guests don't get the General page on any
  // platform (including ChromeOS).
  if (settings_utils::IsGuest(profile)) {
    return;
  }

  Page(registry(), chrome::kGeneralSubPage, /*breadcrumb_ids=*/{})
      .Add(SettingId::kGeneral, IDS_SETTINGS_GENERAL);

  Page general(registry(), chrome::kGeneralSubPage, kGeneralBreadcrumbs);
  general.Add(SettingId::kDownloadLocation, IDS_SETTINGS_DOWNLOAD_LOCATION);
  general.Add(SettingId::kPromptForDownload, IDS_SETTINGS_PROMPT_FOR_DOWNLOAD);
#if !BUILDFLAG(IS_CHROMEOS)
  // Mirrors loadTimeData "downloadBubblePartialViewControlledByPref".
  general.Add(SettingId::kShowDownloadsWhenFinished,
              IDS_SETTINGS_DOWNLOADS_SHOW_WHEN_FINISHED);
#endif
}

}  // namespace settings_search
