// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_PEOPLE_SECTION_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_PEOPLE_SECTION_H_

#include "base/memory/raw_ptr.h"
#include "build/branding_buildflags.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "components/prefs/pref_change_registrar.h"
#endif

class Profile;

namespace settings_search {

// Searchable settings on the People (You and Google / Home) page and its
// subpages (Customize profile, Import bookmarks and settings, and Google
// services). Each item is registered under the same conditions that show its
// control on the page. Runtime-dependent items for sign-in/sync state and
// profile shortcut are added in follow-up CLs.
class PeopleSection : public SettingsSection {
 public:
  // `registry` and `profile` must be non-null and outlive this.
  PeopleSection(SettingsSearchRegistry* registry, Profile* profile);
  PeopleSection(const PeopleSection&) = delete;
  PeopleSection& operator=(const PeopleSection&) = delete;
  ~PeopleSection() override;

 private:
  void RegisterSearchItems();
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  // Enhanced spell check is only shown when at least one spell check
  // dictionary is configured.
  void UpdateEnhancedSpellCheckItem();
#endif

  const raw_ptr<Profile> profile_;
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  PrefChangeRegistrar pref_change_registrar_;
  bool enhanced_spell_check_shown_ = false;
#endif
};

}  // namespace settings_search

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_PEOPLE_SECTION_H_
