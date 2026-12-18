// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_DOWNLOADS_SECTION_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_DOWNLOADS_SECTION_H_

#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "components/prefs/pref_change_registrar.h"

class Profile;

namespace settings_search {

// Searchable settings for the General page entry and the Downloads card on
// chrome://settings/general. Hosts the page-level `SettingId::kGeneral` item
// because Downloads is compiled on every desktop platform (including ChromeOS).
// Each item is registered under the same conditions that show its control on
// the page.
class DownloadsSection : public SettingsSection {
 public:
  DownloadsSection(SettingsSearchRegistry* registry, Profile* profile);
  DownloadsSection(const DownloadsSection&) = delete;
  DownloadsSection& operator=(const DownloadsSection&) = delete;
  ~DownloadsSection() override;

 private:
  void RegisterSearchItems();
  // The "Open certain file types automatically after downloading" row only
  // appears while the user has auto-open file types configured.
  void UpdateAutoOpenFileTypesItem();

  const raw_ptr<Profile> profile_;
  PrefChangeRegistrar pref_change_registrar_;
  bool auto_open_file_types_shown_ = false;
};

}  // namespace settings_search

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_DOWNLOADS_SECTION_H_
