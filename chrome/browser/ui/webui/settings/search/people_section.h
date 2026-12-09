// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_PEOPLE_SECTION_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_PEOPLE_SECTION_H_

#include "base/memory/raw_ptr.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include <string>

#include "base/scoped_observation.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#endif

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "components/prefs/pref_change_registrar.h"
#endif

class Profile;

namespace settings_search {

// Searchable settings on the People (You and Google / Home) page and its
// subpages (Customize profile, Import bookmarks and settings, and Google
// services). Each item is registered under the same conditions that show its
// control on the page. Runtime-dependent items for sign-in/sync state are added
// in follow-up CLs.
class PeopleSection : public SettingsSection
#if !BUILDFLAG(IS_CHROMEOS)
    ,
                      public ProfileAttributesStorage::Observer
#endif
{
 public:
  // `registry` and `profile` must be non-null and outlive this.
  PeopleSection(SettingsSearchRegistry* registry, Profile* profile);
  PeopleSection(const PeopleSection&) = delete;
  PeopleSection& operator=(const PeopleSection&) = delete;
  ~PeopleSection() override;

 private:
  void RegisterSearchItems();
#if !BUILDFLAG(IS_CHROMEOS)
  // ProfileAttributesStorage::Observer:
  void OnProfileAdded(const base::FilePath& profile_path) override;
  void OnProfileWasRemoved(const base::FilePath& profile_path,
                           const std::u16string& profile_name) override;

  // "Create desktop shortcut" is only shown when there is more than one profile
  // and shortcuts can be created for `profile_`.
  void UpdateCreateProfileShortcutItem();
#endif
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  // Enhanced spell check is only shown when at least one spell check
  // dictionary is configured.
  void UpdateEnhancedSpellCheckItem();
#endif

  const raw_ptr<Profile> profile_;
#if !BUILDFLAG(IS_CHROMEOS)
  base::ScopedObservation<ProfileAttributesStorage,
                          ProfileAttributesStorage::Observer>
      profile_attributes_observation_{this};
  bool create_profile_shortcut_shown_ = false;
#endif
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  PrefChangeRegistrar pref_change_registrar_;
  bool enhanced_spell_check_shown_ = false;
#endif
};

}  // namespace settings_search

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_PEOPLE_SECTION_H_
