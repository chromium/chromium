// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/personal_context/core/personal_context_eligibility_service_impl.h"

#include <memory>
#include <string>
#include <utility>

#include "base/containers/fixed_flat_set.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/i18n/language_tag.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "components/account_settings/account_setting_service.h"
#include "components/optimization_guide/core/feature_registry/enterprise_policy_registry.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/personal_context/core/personal_context_debug_features.h"
#include "components/personal_context/core/personal_context_features.h"
#include "components/personal_context/core/personal_context_prefs.h"
#include "components/personal_context/core/personal_context_types.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"

namespace personal_context {
namespace {

// Returns the forced enablement state as set via the feature parameter iff
// it corresponds to a valid enum entry and `std::nullopt` otherwise.
std::optional<PersonalContextEligibilityState> GetForcedEligibilityState() {
  const auto unsafe_type = static_cast<PersonalContextEligibilityState>(
      features::debug::kPersonalContextForceEnablementStateParam.Get());
  switch (unsafe_type) {
    case PersonalContextEligibilityState::kDisabledNotEligible:
    case PersonalContextEligibilityState::kEligible:
      return unsafe_type;
  }
  return std::nullopt;
}

// Helper function for debugging why a permissions check failed.
void MaybeOutputReason(std::string* out, std::string_view message) {
  if (out) {
    *out = std::string(message);
  }
}

void MaybeLogPersonalContextNonEligibility(
    std::optional<PersonalContextNonEligibilityReason> non_eligibility_reason) {
  if (!non_eligibility_reason) {
    return;
  }
  base::UmaHistogramEnumeration("Autofill.PersonalContext.NonEligibilityReason",
                                *non_eligibility_reason);
}

// Checks whether all requirements for `IdentityManager` state are met.
[[nodiscard]] std::pair<bool,
                        std::optional<PersonalContextNonEligibilityReason>>
SatisfiesAccountRequirements(const signin::IdentityManager* identity_manager,
                             std::string* debug_message = nullptr) {
  // The user is signed out.
  if (!identity_manager ||
      !identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    MaybeOutputReason(debug_message, "User not signed into Chrome.");
    return std::pair{false, PersonalContextNonEligibilityReason::kNotSignedIn};
  }

  if (identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
          identity_manager->GetPrimaryAccountId(
              signin::ConsentLevel::kSignin))) {
    MaybeOutputReason(debug_message,
                      "User's sign-in is in a persistent error state.");
    return std::pair{false, PersonalContextNonEligibilityReason::kNotSignedIn};
  }

  const AccountInfo extended_account_info =
      identity_manager->FindExtendedAccountInfo(
          identity_manager->GetPrimaryAccountInfo(
              signin::ConsentLevel::kSignin));

  // Consumer account checks.
  if (extended_account_info.IsManaged() == signin::Tribool::kTrue) {
    MaybeOutputReason(debug_message, "The account is not a consumer account");
    return std::pair{false,
                     PersonalContextNonEligibilityReason::kNotConsumerAccount};
  }

  // TODO(crbug.com/494149753): This `can_use_model_execution_features()`
  // check is a very hacky way to check whether the user is underaged.
  // Consider defining a separate capability or syncing a separate setting
  // through ACCOUNT_SETTING instead.
  if (extended_account_info.GetAccountCapabilities()
          .can_use_model_execution_features() != signin::Tribool::kTrue) {
    MaybeOutputReason(debug_message, "User is underaged.");
    return std::pair{false,
                     PersonalContextNonEligibilityReason::kNotAgeEligible};
  }

  return std::pair{true, std::nullopt};
}

// Checks whether all requirements for `AccountSettingService` state are met.
[[nodiscard]] std::pair<bool,
                        std::optional<PersonalContextNonEligibilityReason>>
SatisfiesAccountSettingRequirements(
    account_settings::AccountSettingService* account_settings,
    bool is_workspace_enabled,
    bool is_photos_enabled,
    std::string* debug_message = nullptr) {
  if (!account_settings) {
    MaybeOutputReason(debug_message, "Account settings service not available.");
    return std::pair{false, std::nullopt};
  }

  if (!is_workspace_enabled && !is_photos_enabled) {
    MaybeOutputReason(debug_message, "No context sources are enabled.");
    return std::pair{
        false,
        PersonalContextNonEligibilityReason::kNotPhotosAndWorkspaceAvailable};
  }
  return std::pair{true, std::nullopt};
}

// Checks whether all requirements for PrefService and Gemini consent state are
// met.
[[nodiscard]] std::pair<bool,
                        std::optional<PersonalContextNonEligibilityReason>>
SatisfiesPrefsRequirements(const PrefService* pref_service,
                           const GeminiConsentProvider* gemini_consent_provider,
                           std::string* debug_message = nullptr) {
  if (!pref_service || !gemini_consent_provider) {
    MaybeOutputReason(debug_message,
                      "Pref service or Gemini consent provider not available.");
    return std::pair{false, std::nullopt};
  }

  if (!gemini_consent_provider->HasGeminiConsent()) {
    MaybeOutputReason(debug_message, "Gemini consent not granted.");
    return std::pair{false,
                     PersonalContextNonEligibilityReason::kNotGlicFirstRun};
  }

  const int policy_value = pref_service->GetInteger(
      optimization_guide::prefs::kFindAndFillWithGeminiSettings);
  if (policy_value ==
      std::to_underlying(optimization_guide::EnterprisePolicyValue::kDisable)) {
    MaybeOutputReason(
        debug_message,
        "Disallowed by FindAndFillWithGeminiSettings enterprise policy.");
    return std::pair{false, PersonalContextNonEligibilityReason::
                                kFindAndFillWithGeminiSettingsDisabled};
  }

  return std::pair{true, std::nullopt};
}

// Checks whether miscellaneous "other" requirements (e.g. Geo-IP, locale)
// are satisfied.
[[nodiscard]] std::pair<bool,
                        std::optional<PersonalContextNonEligibilityReason>>
SatisfiesMiscellaneousRequirements(GeoIpCountryCode country_code,
                                   const base::i18n::LanguageTag& locale,
                                   std::string* debug_message = nullptr) {
  if (country_code != GeoIpCountryCode("US")) {
    MaybeOutputReason(debug_message, "Unsupported GeoIp.");
    return std::pair{false, PersonalContextNonEligibilityReason::kNotGeoIpUS};
  }

  static constexpr auto kSupportedLocales =
      base::MakeFixedFlatSet<base::i18n::LanguageTag>({
          base::i18n::GetKnownLanguageTag("en"),
          base::i18n::GetKnownLanguageTag("en-AU"),
          base::i18n::GetKnownLanguageTag("en-CA"),
          base::i18n::GetKnownLanguageTag("en-GB"),
          base::i18n::GetKnownLanguageTag("en-IN"),
          base::i18n::GetKnownLanguageTag("en-US"),
      });
  if (!kSupportedLocales.contains(locale)) {
    MaybeOutputReason(debug_message, "Unsupported locale.");
    return std::pair{false,
                     PersonalContextNonEligibilityReason::kNotLocaleEnUS};
  }

  return std::pair{true, std::nullopt};
}
}  // namespace

PersonalContextEligibilityServiceImpl::PersonalContextEligibilityServiceImpl(
    account_settings::AccountSettingService* account_settings_service,
    signin::IdentityManager* identity_manager,
    PrefService* pref_service,
    GeoIpCountryCode country_code,
    base::i18n::LanguageTag locale,
    std::unique_ptr<GeminiConsentProvider> gemini_consent_provider,
    bool is_supported_glic_provider)
    : account_settings_service_(account_settings_service),
      identity_manager_(identity_manager),
      pref_service_(pref_service),
      country_code_(std::move(country_code)),
      locale_(std::move(locale)),
      gemini_consent_provider_(std::move(gemini_consent_provider)),
      is_supported_glic_provider_(is_supported_glic_provider) {
  if (account_settings_service_) {
    account_settings_observation_.Observe(account_settings_service_);
    UpdateContextSourcesState();
  }
  if (identity_manager) {
    identity_manager_observer_.Observe(identity_manager);
  }
  if (gemini_consent_provider_) {
    gemini_consent_provider_observation_.Observe(
        gemini_consent_provider_.get());
  }
  if (pref_service_) {
    if (pref_service_->GetInitializationStatus() ==
        PrefService::INITIALIZATION_STATUS_WAITING) {
      pref_service_->AddPrefInitObserver(base::BindOnce(
          &PersonalContextEligibilityServiceImpl::OnPrefsInitialized,
          weak_ptr_factory_.GetWeakPtr()));
    }
    pref_registrar_.Init(pref_service_);
    pref_registrar_.Add(
        optimization_guide::prefs::kFindAndFillWithGeminiSettings,
        base::BindRepeating(
            &PersonalContextEligibilityServiceImpl::UpdateEligibilityState,
            base::Unretained(this)));
    if (base::FeatureList::IsEnabled(
            features::kPersonalContextRequireSettingsToggleForEncryption)) {
      pref_registrar_.Add(
          prefs::kPersonalContextInAutofillSettingsToggleStatus,
          base::BindRepeating(
              &PersonalContextEligibilityServiceImpl::UpdateEligibilityState,
              base::Unretained(this)));
    }
  }
  UpdateEligibilityState();
}

PersonalContextEligibilityServiceImpl::
    ~PersonalContextEligibilityServiceImpl() = default;

void PersonalContextEligibilityServiceImpl::AddObserver(
    PersonalContextEligibilityService::Observer* observer) {
  observers_.AddObserver(observer);
}

void PersonalContextEligibilityServiceImpl::RemoveObserver(
    PersonalContextEligibilityService::Observer* observer) {
  observers_.RemoveObserver(observer);
}

bool PersonalContextEligibilityServiceImpl::IsInitialized() const {
  return is_initialized_;
}

PersonalContextEligibilityState
PersonalContextEligibilityServiceImpl::GetEligibilityState() {
  return eligibility_state_;
}

bool PersonalContextEligibilityServiceImpl::IsEligibleForEncryption() const {
  return is_eligible_for_encryption_;
}

std::optional<PersonalContextNonEligibilityReason>
PersonalContextEligibilityServiceImpl::GetNonEligibilityReason() const {
  return last_non_eligibility_reason_;
}

bool PersonalContextEligibilityServiceImpl::AreDependentServicesInitialized()
    const {
  if (!gemini_consent_provider_) {
    return false;
  }
  if (!pref_service_ || pref_service_->GetInitializationStatus() ==
                            PrefService::INITIALIZATION_STATUS_WAITING) {
    return false;
  }
  if (!identity_manager_ || !identity_manager_->AreRefreshTokensLoaded()) {
    return false;
  }
  if (!account_settings_service_ || !account_settings_service_->IsLoaded()) {
    return false;
  }
  return true;
}

std::pair<PersonalContextEligibilityState,
          std::optional<PersonalContextNonEligibilityReason>>
PersonalContextEligibilityServiceImpl::ComputeEligibilityState() {
  using enum PersonalContextEligibilityState;
  // Personal Context is a consumer feature. Gemini Enterprise doesn't support
  // it, so this is checked before everything else, including the debug
  // overrides, and doesn't depend on which FRE the profile completed: consent
  // given to consumer Gemini in Chrome (`kGlicCompletedFre`) doesn't carry
  // over to Gemini Enterprise.
  if (!is_supported_glic_provider_) {
    return std::pair{
        kDisabledNotEligible,
        PersonalContextNonEligibilityReason::kUnsupportedGlicProvider};
  }

  if (auto [satisfied, reason] =
          SatisfiesAccountRequirements(identity_manager_.get());
      !satisfied) {
    return std::pair{kDisabledNotEligible, reason};
  }

  if (base::FeatureList::IsEnabled(
          features::debug::kPersonalContextForceEnablementState)) {
    std::optional<PersonalContextEligibilityState> state =
        GetForcedEligibilityState();
    if (state) {
      return std::pair{state.value(),
                       PersonalContextNonEligibilityReason::kEligible};
    }
  }

  if (base::FeatureList::IsEnabled(
          features::debug::kAutofillAmbientAutofillSkipEligibilityChecks)) {
    return std::pair{kEligible, PersonalContextNonEligibilityReason::kEligible};
  }

  if (auto [satisfied, reason] =
          SatisfiesMiscellaneousRequirements(country_code_, locale_);
      !satisfied) {
    return std::pair{kDisabledNotEligible, reason};
  }

  if (!account_settings_service_) {
    return std::pair{kDisabledNotEligible, std::nullopt};
  }

  if (auto [satisfied, reason] = SatisfiesAccountSettingRequirements(
          account_settings_service_.get(), is_workspace_enabled_,
          is_photos_enabled_);
      !satisfied) {
    return std::pair{kDisabledNotEligible, reason};
  }

  if (auto [satisfied, reason] = SatisfiesPrefsRequirements(
          pref_service_.get(), gemini_consent_provider_.get());
      !satisfied) {
    return std::pair{kDisabledNotEligible, reason};
  }

  return std::pair{kEligible, PersonalContextNonEligibilityReason::kEligible};
}

bool PersonalContextEligibilityServiceImpl::ComputeEligibilityForEncryption()
    const {
  if (!is_initialized_ ||
      eligibility_state_ != PersonalContextEligibilityState::kEligible) {
    return false;
  }

  if (base::FeatureList::IsEnabled(
          features::kPersonalContextRequireSettingsToggleForEncryption) &&
      (!pref_service_ ||
       !pref_service_->GetBoolean(
           prefs::kPersonalContextInAutofillSettingsToggleStatus))) {
    return false;
  }

  return true;
}

void PersonalContextEligibilityServiceImpl::UpdateEligibilityState() {
  const auto [new_eligibility_state, non_eligibility_reason] =
      ComputeEligibilityState();
  const bool eligibility_state_changed =
      new_eligibility_state != eligibility_state_;
  eligibility_state_ = new_eligibility_state;

  if (non_eligibility_reason != last_non_eligibility_reason_) {
    last_non_eligibility_reason_ = non_eligibility_reason;
    if (base::FeatureList::IsEnabled(
            personal_context::features::kPersonalContextLogNonEligibilityUma)) {
      MaybeLogPersonalContextNonEligibility(non_eligibility_reason);
    }
  }

  const bool was_initialized = is_initialized_;
  if (!is_initialized_) {
    is_initialized_ = AreDependentServicesInitialized();
  }

  const bool new_eligible_for_encryption = ComputeEligibilityForEncryption();
  const bool encryption_eligibility_changed =
      new_eligible_for_encryption != is_eligible_for_encryption_;
  is_eligible_for_encryption_ = new_eligible_for_encryption;

  if (eligibility_state_changed) {
    observers_.Notify(
        &PersonalContextEligibilityService::Observer::OnEligibilityStateChanged,
        eligibility_state_);
  }

  if (is_initialized_ && (!was_initialized || encryption_eligibility_changed)) {
    observers_.Notify(&PersonalContextEligibilityService::Observer::
                          OnEncryptionEligibilityChanged,
                      is_eligible_for_encryption_);
  }
}

void PersonalContextEligibilityServiceImpl::UpdateContextSourcesState() {
  if (!account_settings_service_) {
    return;
  }
  is_workspace_enabled_ =
      account_settings_service_
          ->GetBoolean(account_settings::kAccountSettingContextWorkspace)
          .value_or(false);
  is_photos_enabled_ =
      account_settings_service_
          ->GetBoolean(account_settings::kAccountSettingContextPhotos)
          .value_or(false);
}

void PersonalContextEligibilityServiceImpl::OnPrefsInitialized(bool success) {
  UpdateEligibilityState();
}

void PersonalContextEligibilityServiceImpl::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  UpdateEligibilityState();
}

void PersonalContextEligibilityServiceImpl::OnRefreshTokensLoaded() {
  UpdateEligibilityState();
}

void PersonalContextEligibilityServiceImpl::OnIdentityManagerShutdown(
    signin::IdentityManager* identity_manager) {
  identity_manager_observer_.Reset();
}

void PersonalContextEligibilityServiceImpl::OnExtendedAccountInfoUpdated(
    const AccountInfo& info) {
  UpdateEligibilityState();
}

void PersonalContextEligibilityServiceImpl::OnAccountSettingDataUpdated(
    const std::string& setting_name) {
  if (!account_settings_service_) {
    return;
  }

  bool notify_workspace_disabled = false;
  if (setting_name == account_settings::kAccountSettingContextWorkspace.name) {
    const bool new_workspace_enabled =
        account_settings_service_
            ->GetBoolean(account_settings::kAccountSettingContextWorkspace)
            .value_or(false);
    notify_workspace_disabled = is_workspace_enabled_ && !new_workspace_enabled;
    is_workspace_enabled_ = new_workspace_enabled;
  }

  bool notify_photos_disabled = false;
  if (setting_name == account_settings::kAccountSettingContextPhotos.name) {
    const bool new_photos_enabled =
        account_settings_service_
            ->GetBoolean(account_settings::kAccountSettingContextPhotos)
            .value_or(false);
    notify_photos_disabled = is_photos_enabled_ && !new_photos_enabled;
    is_photos_enabled_ = new_photos_enabled;
  }

  UpdateEligibilityState();

  if (notify_workspace_disabled || notify_photos_disabled) {
    observers_.Notify(
        &PersonalContextEligibilityService::Observer::OnContextSourceDisabled);
  }
}

void PersonalContextEligibilityServiceImpl::OnAccountSettingsLoaded() {
  UpdateContextSourcesState();
  UpdateEligibilityState();
}

void PersonalContextEligibilityServiceImpl::OnGeminiConsentChanged() {
  UpdateEligibilityState();
}

}  // namespace personal_context
