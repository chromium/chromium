// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/downloads_section.h"

#include <string_view>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/strings/string_split.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/settings_utils.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/prefs/pref_service.h"

namespace settings_search {

namespace {

using mojom::SettingId;

constexpr int kGeneralBreadcrumbs[] = {IDS_SETTINGS_GENERAL};

// Approximates DownloadPrefs::IsAutoOpenByUserUsed() from prefs directly so
// constructing DownloadsSection does not eagerly initialize DownloadManager and
// DownloadHistory whenever chrome://settings opens. Matches DownloadPrefs's
// constructor in skipping empty and leading-dot entries; only Safe Browsing
// FileTypePolicies filtering of stale disallowed extensions is approximated.
bool HasAutoOpenFileTypes(const PrefService* prefs) {
#if !BUILDFLAG(IS_CHROMEOS)
  if (prefs->GetBoolean(prefs::kOpenPdfDownloadInSystemReader)) {
    return true;
  }
#endif
  for (std::string_view extension : base::SplitStringPiece(
           prefs->GetString(prefs::kDownloadExtensionsToOpen), ":",
           base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    if (!extension.starts_with('.')) {
      return true;
    }
  }
  return false;
}

}  // namespace

DownloadsSection::DownloadsSection(SettingsSearchRegistry* registry,
                                   Profile* profile)
    : SettingsSection(registry), profile_(profile) {
  CHECK(profile_);
  RegisterSearchItems();
}

DownloadsSection::~DownloadsSection() = default;

void DownloadsSection::RegisterSearchItems() {
  // Mirrors page_visibility.ts: guests don't get the General page on any
  // platform (including ChromeOS).
  if (settings_utils::IsGuest(profile_)) {
    return;
  }

  Page(registry(), chrome::kGeneralSubPage, /*breadcrumb_ids=*/{})
      .Add(SettingId::kGeneral, IDS_SETTINGS_GENERAL, IDS_SETTINGS_TAG_GENERAL);

  Page general(registry(), chrome::kGeneralSubPage, kGeneralBreadcrumbs);
  general.Add(SettingId::kDownloadLocation, IDS_SETTINGS_DOWNLOAD_LOCATION,
              IDS_SETTINGS_TAG_DOWNLOAD_LOCATION);
  general.Add(SettingId::kPromptForDownload, IDS_SETTINGS_PROMPT_FOR_DOWNLOAD,
              IDS_SETTINGS_TAG_PROMPT_FOR_DOWNLOAD);
#if !BUILDFLAG(IS_CHROMEOS)
  // Mirrors loadTimeData "downloadBubblePartialViewControlledByPref".
  general.Add(SettingId::kShowDownloadsWhenFinished,
              IDS_SETTINGS_DOWNLOADS_SHOW_WHEN_FINISHED,
              IDS_SETTINGS_TAG_SHOW_DOWNLOADS_WHEN_FINISHED);
#endif

  // Mirrors DownloadsHandler::SendAutoOpenDownloadsToJavascript() and
  // DownloadPrefs::IsAutoOpenByUserUsed().
  pref_change_registrar_.Init(profile_->GetPrefs());
  pref_change_registrar_.Add(
      prefs::kDownloadExtensionsToOpen,
      base::BindRepeating(&DownloadsSection::UpdateAutoOpenFileTypesItem,
                          base::Unretained(this)));
#if !BUILDFLAG(IS_CHROMEOS)
  pref_change_registrar_.Add(
      prefs::kOpenPdfDownloadInSystemReader,
      base::BindRepeating(&DownloadsSection::UpdateAutoOpenFileTypesItem,
                          base::Unretained(this)));
#endif
  UpdateAutoOpenFileTypesItem();
}

void DownloadsSection::UpdateAutoOpenFileTypesItem() {
  const bool shown = HasAutoOpenFileTypes(profile_->GetPrefs());
  if (shown == auto_open_file_types_shown_) {
    return;
  }
  auto_open_file_types_shown_ = shown;
  if (!shown) {
    registry()->RemoveItem(SettingId::kAutoOpenFileTypes);
    return;
  }
  Page general(registry(), chrome::kGeneralSubPage, kGeneralBreadcrumbs);
  general.Add(SettingId::kAutoOpenFileTypes,
              IDS_SETTINGS_OPEN_FILE_TYPES_AUTOMATICALLY);
}

}  // namespace settings_search
