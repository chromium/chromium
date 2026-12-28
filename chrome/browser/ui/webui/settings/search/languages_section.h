// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_LANGUAGES_SECTION_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_LANGUAGES_SECTION_H_

#include "chrome/browser/ui/webui/settings/search/settings_section.h"

class Profile;

namespace settings_search {

// Searchable settings on chrome://settings/languages. Each item is registered
// under the same conditions that show its control on the page.
class LanguagesSection : public SettingsSection {
 public:
  LanguagesSection(SettingsSearchRegistry* registry, Profile* profile);
  LanguagesSection(const LanguagesSection&) = delete;
  LanguagesSection& operator=(const LanguagesSection&) = delete;
  ~LanguagesSection() override;

 private:
  void RegisterSearchItems(Profile* profile);
};

}  // namespace settings_search

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_LANGUAGES_SECTION_H_
