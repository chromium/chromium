// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_DEFAULT_BROWSER_SECTION_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_DEFAULT_BROWSER_SECTION_H_

#include "chrome/browser/ui/webui/settings/search/settings_section.h"

class Profile;

namespace settings_search {

// Searchable settings for Default browser (rendered on the Home page outside
// ChromeOS). Each item is registered under the same conditions that show its
// control on the page.
class DefaultBrowserSection : public SettingsSection {
 public:
  // `registry` must be non-null and outlive this; `profile` must be non-null
  // and is only used during construction.
  DefaultBrowserSection(SettingsSearchRegistry* registry, Profile* profile);
  DefaultBrowserSection(const DefaultBrowserSection&) = delete;
  DefaultBrowserSection& operator=(const DefaultBrowserSection&) = delete;
  ~DefaultBrowserSection() override;

 private:
  void RegisterSearchItems(Profile* profile);
};

}  // namespace settings_search

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_DEFAULT_BROWSER_SECTION_H_
