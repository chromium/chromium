// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_PEOPLE_SECTION_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_PEOPLE_SECTION_H_

#include "chrome/browser/ui/webui/settings/search/settings_section.h"

class Profile;

namespace settings_search {

// Searchable settings on the People (You and Google / Home) page and its
// subpages (Customize profile, Import bookmarks and settings, and Google
// services). Each item is registered under the same conditions that show its
// control on the page. Runtime-dependent items (sign-in/sync state, spell
// check dictionaries, profile shortcut) are added in follow-up CLs.
class PeopleSection : public SettingsSection {
 public:
  // `registry` must be non-null and outlive this; `profile` must be non-null
  // and is only used during construction.
  PeopleSection(SettingsSearchRegistry* registry, Profile* profile);
  PeopleSection(const PeopleSection&) = delete;
  PeopleSection& operator=(const PeopleSection&) = delete;
  ~PeopleSection() override;

 private:
  void RegisterSearchItems(Profile* profile);
};

}  // namespace settings_search

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_PEOPLE_SECTION_H_
