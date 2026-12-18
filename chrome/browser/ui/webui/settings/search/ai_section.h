// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_AI_SECTION_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_AI_SECTION_H_

#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"

class Profile;

namespace settings_search {

// Searchable settings on the AI page and its subpages. Each item is registered
// under the same conditions that show its control on the page.
class AiSection : public SettingsSection {
 public:
  AiSection(SettingsSearchRegistry* registry, Profile* profile);
  AiSection(const AiSection&) = delete;
  AiSection& operator=(const AiSection&) = delete;
  ~AiSection() override;

 private:
  void RegisterSearchItems();

  const raw_ptr<Profile> profile_;
};

}  // namespace settings_search

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_AI_SECTION_H_
