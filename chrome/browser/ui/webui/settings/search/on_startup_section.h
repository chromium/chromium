// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_ON_STARTUP_SECTION_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_ON_STARTUP_SECTION_H_

#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "components/prefs/pref_change_registrar.h"

class Profile;

namespace settings_search {

// Searchable settings for the On startup card (rendered on the General page).
// Each item is registered under the same conditions that show its control on
// the page.
class OnStartupSection : public SettingsSection {
 public:
  // `registry` and `profile` must be non-null and outlive this.
  OnStartupSection(SettingsSearchRegistry* registry, Profile* profile);
  OnStartupSection(const OnStartupSection&) = delete;
  OnStartupSection& operator=(const OnStartupSection&) = delete;
  ~OnStartupSection() override;

 private:
  void RegisterSearchItems(Profile* profile);
  // "Add a new page" and "Use current pages" are shown only while startup is
  // configured to open specific pages and the URL list pref is user-modifiable.
  void UpdateStartupUrlActionItems();

  PrefChangeRegistrar pref_change_registrar_;
  bool startup_url_actions_shown_ = false;
};

}  // namespace settings_search

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_ON_STARTUP_SECTION_H_
