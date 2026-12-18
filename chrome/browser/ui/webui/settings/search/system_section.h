// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_SYSTEM_SECTION_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_SYSTEM_SECTION_H_

#include "chrome/browser/ui/webui/settings/search/settings_section.h"

class Profile;

namespace settings_search {

// Searchable settings for the System card on chrome://settings/general (only
// built off ChromeOS). On macOS, `SettingId::kWarnBeforeQuitting` temporarily
// routes to chrome://settings/appearance until `browser.confirm_to_quit` moves
// to system_page.html.ts. Each item is registered under the same conditions
// that show its control on the page.
class SystemSection : public SettingsSection {
 public:
  SystemSection(SettingsSearchRegistry* registry, Profile* profile);
  SystemSection(const SystemSection&) = delete;
  SystemSection& operator=(const SystemSection&) = delete;
  ~SystemSection() override;

 private:
  void RegisterSearchItems(Profile* profile);
};

}  // namespace settings_search

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_SYSTEM_SECTION_H_
