// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PERSONAL_CONTEXT_CORE_PERSONAL_CONTEXT_ELIGIBILITY_SERVICE_IMPL_H_
#define COMPONENTS_PERSONAL_CONTEXT_CORE_PERSONAL_CONTEXT_ELIGIBILITY_SERVICE_IMPL_H_

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/callback.h"
#include "base/i18n/language_tag.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/scoped_observation.h"
#include "components/account_settings/account_setting_service.h"
#include "components/personal_context/core/country_type.h"
#include "components/personal_context/core/gemini_consent_provider.h"
#include "components/personal_context/core/personal_context_eligibility_service.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/signin/public/identity_manager/identity_manager.h"

class PrefService;

namespace personal_context {

class PersonalContextEligibilityServiceImpl
    : public PersonalContextEligibilityService,
      public signin::IdentityManager::Observer,
      public account_settings::AccountSettingService::Observer,
      public GeminiConsentProvider::Observer {
 public:
  // `is_supported_glic_provider` is true if the profile's Gemini in Chrome
  // provider supports Personal Context (false for Gemini Enterprise). When
  // false, the profile is ineligible (`kUnsupportedGlicProvider`). The provider
  // is fixed for the lifetime of the profile.
  PersonalContextEligibilityServiceImpl(
      account_settings::AccountSettingService* account_settings_service,
      signin::IdentityManager* identity_manager,
      PrefService* pref_service,
      GeoIpCountryCode country_code,
      base::i18n::LanguageTag locale,
      std::unique_ptr<GeminiConsentProvider> gemini_consent_provider,
      bool is_supported_glic_provider = true);
  PersonalContextEligibilityServiceImpl(
      const PersonalContextEligibilityServiceImpl&) = delete;
  PersonalContextEligibilityServiceImpl& operator=(
      const PersonalContextEligibilityServiceImpl&) = delete;
  ~PersonalContextEligibilityServiceImpl() override;

  // PersonalContextEligibilityService:
  void AddObserver(
      PersonalContextEligibilityService::Observer* observer) override;
  void RemoveObserver(
      PersonalContextEligibilityService::Observer* observer) override;
  bool IsInitialized() const override;
  PersonalContextEligibilityState GetEligibilityState() override;
  bool IsEligibleForEncryption() const override;
  std::optional<PersonalContextNonEligibilityReason> GetNonEligibilityReason()
      const override;

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override;
  void OnRefreshTokensLoaded() override;
  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override;
  void OnExtendedAccountInfoUpdated(const AccountInfo& info) override;

  // account_settings::AccountSettingService::Observer:
  void OnAccountSettingDataUpdated(const std::string& setting_name) override;
  void OnAccountSettingsLoaded() override;

  // GeminiConsentProvider::Observer:
  void OnGeminiConsentChanged() override;

 private:
  friend class PersonalContextEligibilityServiceImplTestApi;

  bool AreDependentServicesInitialized() const;
  void OnPrefsInitialized(bool success);
  std::pair<PersonalContextEligibilityState,
            std::optional<PersonalContextNonEligibilityReason>>
  ComputeEligibilityState();
  bool ComputeEligibilityForEncryption() const;
  void UpdateEligibilityState();
  void UpdateContextSourcesState();

  const raw_ptr<account_settings::AccountSettingService>
      account_settings_service_;
  const raw_ptr<signin::IdentityManager> identity_manager_;
  const raw_ptr<PrefService> pref_service_;
  const GeoIpCountryCode country_code_;
  const base::i18n::LanguageTag locale_;
  const std::unique_ptr<GeminiConsentProvider> gemini_consent_provider_;
  const bool is_supported_glic_provider_;
  base::ObserverList<PersonalContextEligibilityService::Observer> observers_;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observer_{this};
  base::ScopedObservation<account_settings::AccountSettingService,
                          account_settings::AccountSettingService::Observer>
      account_settings_observation_{this};
  base::ScopedObservation<GeminiConsentProvider,
                          GeminiConsentProvider::Observer>
      gemini_consent_provider_observation_{this};
  PrefChangeRegistrar pref_registrar_;
  bool is_initialized_ = false;
  // Cached last eligibility state.
  PersonalContextEligibilityState eligibility_state_ =
      PersonalContextEligibilityState::kDisabledNotEligible;
  bool is_eligible_for_encryption_ = false;
  bool is_workspace_enabled_ = false;
  bool is_photos_enabled_ = false;
  // Cached last non-eligibility reason for logging.
  std::optional<PersonalContextNonEligibilityReason>
      last_non_eligibility_reason_;

  base::WeakPtrFactory<PersonalContextEligibilityServiceImpl> weak_ptr_factory_{
      this};
};

}  // namespace personal_context

#endif  // COMPONENTS_PERSONAL_CONTEXT_CORE_PERSONAL_CONTEXT_ELIGIBILITY_SERVICE_IMPL_H_
