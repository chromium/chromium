// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_RESET_SECTION_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_RESET_SECTION_H_

#include "chrome/browser/ui/webui/settings/search/settings_section.h"

class Profile;

namespace settings_search {

// Searchable settings for the Reset control on chrome://settings/general. Each
// item is registered under the same conditions that show its control on the
// page.
class ResetSection : public SettingsSection {
 public:
  ResetSection(SettingsSearchRegistry* registry, Profile* profile);
  ResetSection(const ResetSection&) = delete;
  ResetSection& operator=(const ResetSection&) = delete;
  ~ResetSection() override;

 private:
  void RegisterSearchItems(Profile* profile);
};

}  // namespace settings_search

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_RESET_SECTION_H_
