// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_PEOPLE_SECTION_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_PEOPLE_SECTION_H_

#include <optional>
#include <string_view>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom-forward.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_service_observer.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include <string>

#include "chrome/browser/profiles/profile_attributes_storage.h"
#endif

class Profile;

namespace settings_search {

// Searchable settings on the People (You and Google / Home) page and its
// subpages (Account, Sync and Google services, Google services, Customize
// profile, Import bookmarks and settings, and Device tab visibility). Each item
// is registered under the same conditions that show its control on the page.
// Sync data-type toggles and sync-only subpage controls are added in a
// follow-up CL.
class PeopleSection : public SettingsSection,
                      public signin::IdentityManager::Observer,
                      public syncer::SyncServiceObserver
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
  struct SignInSyncState;

  void RegisterSearchItems();
  void UpdateSignInAndSyncItems();
  SignInSyncState ComputeSignInSyncState() const;
  void RegisterHomeSignInItems(const SignInSyncState& state);
  void RegisterAccountItems(const SignInSyncState& state);
  void RegisterGoogleServicesItems(const SignInSyncState& state);
  void AddTrackedItem(Page& page,
                      mojom::SettingId id,
                      int title_id,
                      std::optional<int> synonyms_id = std::nullopt);
  void AddTrackedLink(Page& page,
                      mojom::SettingId id,
                      std::string_view sub_page,
                      int title_id,
                      std::optional<int> synonyms_id = std::nullopt);
  // Returns a Page targeting `/syncSetup` while syncing and `/googleServices`
  // otherwise.
  Page GoogleServicesPage();

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override;
  void OnRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info) override;
  void OnRefreshTokenRemovedForAccount(
      const CoreAccountId& account_id) override;
  void OnAccountsInCookieUpdated(
      const signin::AccountsInCookieJarInfo& accounts_in_cookie_jar_info,
      const GoogleServiceAuthError& error) override;
  void OnErrorStateOfRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info,
      const GoogleServiceAuthError& error,
      signin_metrics::SourceForRefreshTokenOperation token_operation_source)
      override;
  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override;

  // syncer::SyncServiceObserver:
  void OnStateChanged(syncer::SyncService* sync) override;
  void OnSyncShutdown(syncer::SyncService* sync) override;

#if !BUILDFLAG(IS_CHROMEOS)
  // ProfileAttributesStorage::Observer:
  void OnProfileAdded(const base::FilePath& profile_path) override;
  void OnProfileWasRemoved(const base::FilePath& profile_path,
                           const std::u16string& profile_name) override;
  void OnProfileUserManagementAcceptanceChanged(
      const base::FilePath& profile_path) override;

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
  PrefChangeRegistrar pref_change_registrar_;
#if !BUILDFLAG(IS_CHROMEOS)
  base::ScopedObservation<ProfileAttributesStorage,
                          ProfileAttributesStorage::Observer>
      profile_attributes_observation_{this};
  bool create_profile_shortcut_shown_ = false;
#endif
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  bool enhanced_spell_check_shown_ = false;
#endif
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
  base::ScopedObservation<syncer::SyncService, syncer::SyncServiceObserver>
      sync_service_observation_{this};
  std::vector<mojom::SettingId> signin_sync_item_ids_;
  bool is_syncing_ = false;
};

}  // namespace settings_search

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_PEOPLE_SECTION_H_
