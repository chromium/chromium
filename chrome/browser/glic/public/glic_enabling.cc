// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/glic_enabling.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>

#include "base/byte_size.h"
#include "base/command_line.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/system/sys_info.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/browser_management/browser_management_service.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/glic/actor/glic_actor_policy_checker.h"
#include "chrome/browser/glic/experimental_triggering/glic_experimental_triggering_types.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_pref_names_internal.h"
#include "chrome/browser/glic/glic_user_status_code.h"
#include "chrome/browser/glic/glic_user_status_fetcher.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_client_data_storage.h"
#include "chrome/browser/glic/host/glic_features.mojom-features.h"
#include "chrome/browser/glic/host/glic_synthetic_trial_manager.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_fre_store.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_change.h"
#include "chrome/browser/glic/public/glic_provider_latch_factory.h"
#include "chrome/browser/glic/public/glic_provider_metrics.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/glic_provider_switch_notice.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/metrics/chrome_metrics_service_accessor.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/startup_data.h"
#include "chrome/browser/subscription_eligibility/subscription_eligibility_service_factory.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/actor/core/task_id.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/policy/core/common/policy_service.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_capabilities.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/subscription_eligibility/subscription_eligibility_service.h"
#include "components/variations/pref_names.h"
#include "components/variations/service/variations_service.h"
#include "components/variations/service/variations_service_utils.h"
#include "components/variations/synthetic_trials.h"
#include "content/public/common/content_switches.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "ui/base/device_form_factor.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"  // nogncheck
#include "chromeos/ash/components/browser_context_helper/browser_context_types.h"  // nogncheck
#include "chromeos/constants/chromeos_features.h"
#include "components/user_manager/user.h"       // nogncheck
#include "components/user_manager/user_type.h"  // nogncheck
#endif

#if BUILDFLAG(IS_ANDROID)
#include "base/android/android_info.h"
#include "base/android/device_info.h"
#include "chrome/browser/android/metrics/variations_session.h"
#include "chrome/browser/glic/android/background_actuation_capability.h"
#endif

namespace glic {

// Feature flag kGlicLocaleFiltering controls whether locale filtering is
// applied client side. Two finch params are used to control this, both are a
// comma separated string.
// disabled_locales:
//   - Optional, default to empty.
//   - The locale must not be in this list to be enabled.
// enabled_locales:
//   - Optional, default to kDefaultEnabledLocales.
//   - If the size is 1 and the string is "*", then all locales are enabled.
//   - Otherwise, the locale must be in this list to be enabled.

// Comma separated list of locales to enable Glic, by default, if locale
// filtering is enabled.
constexpr char kDefaultEnabledLocales[] =
#if BUILDFLAG(IS_ANDROID)
    "en-GB,en-US"
#else
    "af,am,bg,bn,ca,cs,da,de,el,es,es-419,et,fi,fil,fr,gu,hi,hr,hu,id,it,ja,kn,"
    "ko,lt,lv,ml,mr,ms,nl,no,pl,pt-BR,pt-PT,ro,ru,sk,sl,sr,sv,sw,ta,te,th,tr,"
    "uk,vi,zh-CN,zh-TW,en-GB,en-US"
#if BUILDFLAG(IS_CHROMEOS)
    ",eu,gl,is,zu"
#endif  // BUILDFLAG(IS_CHROMEOS)
#endif  // BUILDFLAG(IS_ANDROID)
    ;

bool IsAnyEntryPointEnabled(Profile* profile) {
  bool is_button_enabled =
      profile->GetPrefs()->GetBoolean(glic::prefs::kGlicPinnedToTabstrip);
  bool is_shortcut_enabled = g_browser_process->local_state()->GetBoolean(
      glic::prefs::kGlicLauncherEnabled);
  return is_button_enabled || is_shortcut_enabled;
}

void SetAnyEntryPointEnabledForTesting(Profile* profile, bool is_enabled) {
  profile->GetPrefs()->SetBoolean(glic::prefs::kGlicPinnedToTabstrip,
                                  is_enabled);
  g_browser_process->local_state()->SetBoolean(
      glic::prefs::kGlicLauncherEnabled, is_enabled);
}

namespace {

// The store for the FRE `profile`'s provider uses.
const GlicFreStore& GetFreStore(Profile* profile) {
  return GetGlicProviderSpec(profile).GetFreStore();
}

// Whether `profile` has completed `provider_spec`'s FRE.
bool HasCompletedFre(const GlicProviderSpec& provider_spec, Profile* profile) {
  return provider_spec.GetFreStore().GetStatus(profile) ==
         prefs::FreStatus::kCompleted;
}

// Whether the entry point can be anchored, given whether the profile has
// `consented`: only onboarded profiles of providers that support anchoring are.
bool IsAnchorable(const GlicProviderSpec& provider_spec, bool consented) {
  return consented && provider_spec.SupportsAnchoredEntryPoint();
}

std::string_view ToString(
    syncer::DeviceInfo::GlicExperimentalTriggeringState state) {
  switch (state) {
    case syncer::DeviceInfo::GlicExperimentalTriggeringState::kUnavailable:
      return "kUnavailable";
    case syncer::DeviceInfo::GlicExperimentalTriggeringState::kNeedsOptIn:
      return "kNeedsOptIn";
    case syncer::DeviceInfo::GlicExperimentalTriggeringState::kReady:
      return "kReady";
  }
}

std::string_view ToString(ExperimentalTriggeringNotReadyReason reason) {
  switch (reason) {
    case ExperimentalTriggeringNotReadyReason::kNone:
      return "kNone";
    case ExperimentalTriggeringNotReadyReason::kGlicNotEnabled:
      return "kGlicNotEnabled";
    case ExperimentalTriggeringNotReadyReason::kFeatureDisabled:
      return "kFeatureDisabled";
    case ExperimentalTriggeringNotReadyReason::kDisabledBySparkPolicy:
      return "kDisabledBySparkPolicy";
    case ExperimentalTriggeringNotReadyReason::kCannotActOnWeb:
      return "kCannotActOnWeb";
    case ExperimentalTriggeringNotReadyReason::kMissingGlicOptIn:
      return "kMissingGlicOptIn";
    case ExperimentalTriggeringNotReadyReason::kMissingActuationOptIn:
      return "kMissingActuationOptIn";
    case ExperimentalTriggeringNotReadyReason::kMissingExperimentalOptIn:
      return "kMissingExperimentalOptIn";
  }
}

std::vector<std::string> GetFieldTrialParamAsSplitString(
    const base::Feature& feature,
    const std::string& param_name,
    const std::string& default_value) {
  std::string string_list = base::GetFieldTrialParamByFeatureAsString(
      feature, param_name, default_value);
  return base::SplitString(string_list, ", \t\n'\"", base::TRIM_WHITESPACE,
                           base::SPLIT_WANT_NONEMPTY);
}

constexpr std::string_view kCountryFilteringResultAdultHistogram =
    "Glic.CountryFilteringResult2.Adult";
constexpr std::string_view kCountryFilteringResultMinorHistogram =
    "Glic.CountryFilteringResult2.Minor";

variations::VariationsService* GetVariationsService() {
  return g_browser_process ? g_browser_process->variations_service() : nullptr;
}

// Lowercase permanent country code from the variations service.
std::string GetVariationsPermanentCountryCode() {
  return base::ToLowerASCII(
      variations::GetCurrentCountryCode(GetVariationsService()));
}

// Lowercase session country code, or empty if unavailable.
std::string GetVariationsSessionCountryCode() {
  variations::VariationsService* variations_service = GetVariationsService();
  return variations_service
             ? base::ToLowerASCII(variations_service->GetLatestCountry())
             : std::string();
}

enum class CountryMatchStrategy {
  // Either the permanent or session country matches (feature gating).
  kAnyMatch,
  // Session country if known, else permanent country (localized content).
  kSessionPrecedence,
};

// Returns whether `country_list` contains the country chosen by `strategy`.
bool IsCountryInList(
    base::span<const std::string> country_list,
    std::string_view permanent_country_code,
    std::string_view session_country_code,
    CountryMatchStrategy strategy = CountryMatchStrategy::kAnyMatch) {
  if (strategy == CountryMatchStrategy::kSessionPrecedence) {
    const std::string_view country = !session_country_code.empty()
                                         ? session_country_code
                                         : permanent_country_code;
    return std::ranges::any_of(country_list, [&](const std::string& c) {
      return base::EqualsCaseInsensitiveASCII(c, country);
    });
  }
  return std::ranges::any_of(country_list, [&](const std::string& c) {
    return base::EqualsCaseInsensitiveASCII(c, permanent_country_code) ||
           base::EqualsCaseInsensitiveASCII(c, session_country_code);
  });
}

// Evaluates the enabled/disabled country lists configured via the params of
// `feature`. Assumes that `feature` is enabled. The result is recorded to
// `histogram_name`.
bool EvaluateCountryLists(const base::Feature& feature,
                          const char* default_enabled_countries,
                          std::string_view histogram_name,
                          std::string_view permanent_country_code,
                          std::string_view session_country_code) {
  CHECK(base::FeatureList::IsEnabled(feature));
  const std::vector<std::string> enabled_countries =
      GetFieldTrialParamAsSplitString(feature, "enabled_countries",
                                      default_enabled_countries);

  const std::vector<std::string> disabled_countries =
      GetFieldTrialParamAsSplitString(feature, "disabled_countries", "");

  if (IsCountryInList(disabled_countries, permanent_country_code,
                      session_country_code)) {
    base::UmaHistogramEnumeration(histogram_name,
                                  GlicFilteringResult::kBlockedInExclusionList);
    return false;
  }

  if (enabled_countries.size() == 1 && enabled_countries[0] == "*") {
    base::UmaHistogramEnumeration(
        histogram_name, GlicFilteringResult::kAllowedWildcardInclusion);
    return true;
  }

  if (IsCountryInList(enabled_countries, permanent_country_code,
                      session_country_code)) {
    base::UmaHistogramEnumeration(histogram_name,
                                  GlicFilteringResult::kAllowedInInclusionList);
    return true;
  }

  base::UmaHistogramEnumeration(
      histogram_name, GlicFilteringResult::kBlockedNotInInclusionList);
  return false;
}

bool EvaluateCountryEnablement(std::string_view permanent_country_code,
                               std::string_view session_country_code) {
  if (!base::FeatureList::IsEnabled(features::kGlicCountryFiltering)) {
    base::UmaHistogramEnumeration(
        kCountryFilteringResultAdultHistogram,
        GlicFilteringResult::kAllowedFilteringDisabled);
    return true;
  }
  return EvaluateCountryLists(features::kGlicCountryFiltering,
                              kDefaultEnabledCountries,
                              kCountryFilteringResultAdultHistogram,
                              permanent_country_code, session_country_code);
}

// Country filtering for users who cannot use adult features (e.g. minors).
bool EvaluateCountryEnablementMinor(std::string_view permanent_country_code,
                                    std::string_view session_country_code) {
  if (!base::FeatureList::IsEnabled(features::kGlicMinorCountryFiltering)) {
    // Unlike the adult filter, minor access is only granted in countries that
    // are explicitly enabled.
    base::UmaHistogramEnumeration(
        kCountryFilteringResultMinorHistogram,
        GlicFilteringResult::kBlockedNotInInclusionList);
    return false;
  }
  return EvaluateCountryLists(features::kGlicMinorCountryFiltering,
                              kDefaultEnabledCountriesMinor,
                              kCountryFilteringResultMinorHistogram,
                              permanent_country_code, session_country_code);
}

bool GetLocaleEnablement(const GlicEnablingDelegate& delegate) {
  if (!base::FeatureList::IsEnabled(features::kGlicLocaleFiltering)) {
    base::UmaHistogramEnumeration(
        "Glic.LocaleFilteringResult",
        GlicFilteringResult::kAllowedFilteringDisabled);
    return true;
  }
  auto normalize_locale = [&](const std::string& locale) {
    std::string out;
    base::ReplaceChars(locale, "_", "-", &out);
    return base::ToLowerASCII(out);
  };

  std::vector<std::string> disabled_locales = GetFieldTrialParamAsSplitString(
      features::kGlicLocaleFiltering, "disabled_locales", "");

  std::vector<std::string> enabled_locales = GetFieldTrialParamAsSplitString(
      features::kGlicLocaleFiltering, "enabled_locales",
      kDefaultEnabledLocales);

  std::string locale = normalize_locale(delegate.GetLocale());
  auto matches_locale = [&](const std::string& a) {
    return normalize_locale(a) == locale;
  };

  if (std::ranges::any_of(disabled_locales, matches_locale)) {
    base::UmaHistogramEnumeration("Glic.LocaleFilteringResult",
                                  GlicFilteringResult::kBlockedInExclusionList);
    return false;
  }

  if (enabled_locales.size() == 1 && enabled_locales[0] == "*") {
    base::UmaHistogramEnumeration(
        "Glic.LocaleFilteringResult",
        GlicFilteringResult::kAllowedWildcardInclusion);
    return true;
  }

  if (std::ranges::any_of(enabled_locales, matches_locale)) {
    base::UmaHistogramEnumeration("Glic.LocaleFilteringResult",
                                  GlicFilteringResult::kAllowedInInclusionList);
    return true;
  }

  base::UmaHistogramEnumeration(
      "Glic.LocaleFilteringResult",
      GlicFilteringResult::kBlockedNotInInclusionList);
  return false;
}

bool g_bypass_enablement_checks_for_testing = false;
std::optional<bool> g_system_requirement_met_for_testing = std::nullopt;

using DisabledReason = GlicEnabling::ProfileEnablement::DisabledReason;
using FeatureDisabledReason =
    GlicEnabling::ProfileEnablement::FeatureDisabledReason;
using AnchoredDespiteEligibilityReason =
    GlicEnabling::ProfileEnablement::AnchoredDespiteEligibilityReason;

void RecordDisabledReasonsWith(
    const GlicEnabling::ProfileEnablement& enablement,
    const GlicMetricReporter& reporter,
    std::string_view suffix) {
  const std::string histogram_name =
      base::StrCat({"ProfileEnablement.DisabledReason.", suffix});
  if (!enablement.feature_enabled) {
    reporter.RecordEnumeration(histogram_name,
                               DisabledReason::kFeatureDisabled);
  }
  if (!enablement.is_regular_profile) {
    reporter.RecordEnumeration(histogram_name,
                               DisabledReason::kNotRegularProfile);
  }
  if (!enablement.is_rolled_out) {
    reporter.RecordEnumeration(histogram_name, DisabledReason::kNotRolledOut);
  }
  if (!enablement.primary_account_is_capable) {
    reporter.RecordEnumeration(histogram_name,
                               DisabledReason::kPrimaryAccountNotCapable);
  }
  if (!enablement.allowed_by_chrome_policy) {
    reporter.RecordEnumeration(histogram_name,
                               DisabledReason::kDisallowedByChromePolicy);
  }
  if (!enablement.allowed_by_remote_admin) {
    reporter.RecordEnumeration(histogram_name,
                               DisabledReason::kDisallowedByRemoteAdmin);
  }
  if (!enablement.allowed_by_remote_other) {
    reporter.RecordEnumeration(histogram_name,
                               DisabledReason::kDisallowedByRemoteOther);
  }
}

void RecordFeatureDisabledReasonsWith(
    const GlicEnabling::ProfileEnablement& enablement,
    const GlicMetricReporter& reporter,
    std::string_view suffix) {
  const std::string histogram_name =
      base::StrCat({"GlobalEnabling.FeatureDisabledReason.", suffix});
  if (!enablement.feature_flag_enabled) {
    reporter.RecordEnumeration(histogram_name,
                               FeatureDisabledReason::kFeatureFlagDisabled);
  }
  if (!enablement.allowed_by_country_filter) {
    reporter.RecordEnumeration(histogram_name,
                               FeatureDisabledReason::kCountryDisabled);
  }
  if (!enablement.allowed_by_locale_filter) {
    reporter.RecordEnumeration(histogram_name,
                               FeatureDisabledReason::kLocaleDisabled);
  }
  if (!enablement.system_requirement_met) {
    reporter.RecordEnumeration(histogram_name,
                               FeatureDisabledReason::kSystemRequirementNotMet);
  }
  if (!enablement.os_version_supported) {
    reporter.RecordEnumeration(histogram_name,
                               FeatureDisabledReason::kOsVersionNotSupported);
  }
}

void RecordAnchoredDespiteEligibilityReasonsWith(
    const GlicEnabling::ProfileEnablement& enablement,
    const GlicMetricReporter& reporter,
    std::string_view suffix) {
  const std::string histogram_name = base::StrCat(
      {"ProfileEnablement.AnchoredDespiteEligibilityReason.", suffix});
  if (!enablement.feature_flag_enabled) {
    reporter.RecordEnumeration(
        histogram_name, AnchoredDespiteEligibilityReason::kFeatureFlagDisabled);
  }
  if (!enablement.allowed_by_country_filter) {
    reporter.RecordEnumeration(
        histogram_name, AnchoredDespiteEligibilityReason::kCountryDisabled);
  }
  if (!enablement.allowed_by_locale_filter) {
    reporter.RecordEnumeration(
        histogram_name, AnchoredDespiteEligibilityReason::kLocaleDisabled);
  }
  if (!enablement.system_requirement_met) {
    reporter.RecordEnumeration(
        histogram_name,
        AnchoredDespiteEligibilityReason::kSystemRequirementNotMet);
  }
  if (!enablement.os_version_supported) {
    reporter.RecordEnumeration(
        histogram_name,
        AnchoredDespiteEligibilityReason::kOsVersionNotSupported);
  }
  if (!enablement.primary_account_is_capable) {
    reporter.RecordEnumeration(
        histogram_name,
        AnchoredDespiteEligibilityReason::kPrimaryAccountNotCapable);
  }
  if (!enablement.allowed_by_chrome_policy) {
    reporter.RecordEnumeration(
        histogram_name,
        AnchoredDespiteEligibilityReason::kDisallowedByChromePolicy);
  }
  if (!enablement.allowed_by_remote_admin) {
    reporter.RecordEnumeration(
        histogram_name,
        AnchoredDespiteEligibilityReason::kDisallowedByRemoteAdmin);
  }
  if (!enablement.allowed_by_remote_other) {
    reporter.RecordEnumeration(
        histogram_name,
        AnchoredDespiteEligibilityReason::kDisallowedByRemoteOther);
  }
  if (!enablement.is_regular_profile) {
    reporter.RecordEnumeration(
        histogram_name, AnchoredDespiteEligibilityReason::kNotRegularProfile);
  }
  if (!enablement.is_rolled_out) {
    reporter.RecordEnumeration(histogram_name,
                               AnchoredDespiteEligibilityReason::kNotRolledOut);
  }
}

mojom::ProfileReadyState GetSanitizedProfileReadyState(int state_val) {
  if (state_val >= 0 &&
      state_val <= static_cast<int>(mojom::ProfileReadyState::kMaxValue)) {
    return static_cast<mojom::ProfileReadyState>(state_val);
  }
  return mojom::ProfileReadyState::kUnknownError;
}

// Decides to still show the entry point if the user has previously onboarded,
// but is missing an overridable requirement (account capability or country).
void MaybeAnchorForOverridableRequirements(
    const GlicProviderSpec& provider_spec,
    GlicEnabling::ProfileEnablement& result) {
  const bool overridable_requirements_met =
      result.primary_account_is_capable && result.allowed_by_country_filter;
  if (!overridable_requirements_met &&
      IsAnchorable(provider_spec, result.fre_is_consented) &&
      base::FeatureList::IsEnabled(
          features::kGlicAnchorEntryPointForOnboardedUsers)) {
    result.anchor_entrypoint_override_active = true;
  }
}

void ApplyGeminiAccountEligibility(
    Profile* profile,
    const GlicProviderSpec& provider_spec,
    std::optional<std::string_view> session_country_override,
    const AccountInfo* account_info_override,
    GlicEnabling::ProfileEnablement& result) {
  // Certain checks are bypassed if --glic-dev is passed.
  auto* command_line = base::CommandLine::ForCurrentProcess();
  if (!command_line->HasSwitch(::switches::kGlicDev)) {
    if (!base::FeatureList::IsEnabled(features::kGlicRollout) &&
        !GlicEnabling::IsEligibleForGlicTieredRollout(profile)) {
      result.is_rolled_out = false;
    }

    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile);
    CHECK(identity_manager);
    AccountInfo primary_account;
    if (account_info_override) {
      primary_account = *account_info_override;
    } else {
      primary_account = identity_manager->FindExtendedAccountInfoByAccountId(
          identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin));
    }

    if (primary_account.IsEmpty()) {
      if (base::FeatureList::IsEnabled(features::kGlicShowForSignedOut) &&
          !GlicEnabling::WasPreviouslyNotAllowed(profile)) {
        result.primary_account_needs_signed_in = true;
      } else {
        result.primary_account_is_capable = false;
      }
      result.live_allowed = false;
      result.share_image_allowed = false;
    } else {
      if (identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
              primary_account.GetAccountId())) {
        result.primary_account_is_fully_signed_in = false;
      }

      // Check account capabilities.
      //
      // In countries enabled for minor users, CanUseGeminiInChrome (which
      // covers both adults and minors) determines capability. Elsewhere, only
      // adults are capable, so minor users outside minor-enabled countries are
      // reported as not capable (rather than blocked by the country filter,
      // which always reflects the adult country list).
      GlicGlobalEnabling& global_enabling =
          g_browser_process->GetFeatures()->glic_global_enabling();
      const bool allowed_by_minor_country_filter =
          session_country_override.has_value()
              ? GlicEnabling::IsRetailDemoModeDesktop() ||
                    EvaluateCountryEnablementMinor(
                        /*permanent_country_code=*/std::string_view(),
                        *session_country_override)
              : global_enabling.IsCountryEnabledForMinorAccounts();
      if (allowed_by_minor_country_filter) {
        result.primary_account_is_capable =
            primary_account.GetAccountCapabilities()
                .can_use_gemini_in_chrome() == signin::Tribool::kTrue;
      } else {
        result.primary_account_is_capable = GlicEnabling::CanUseAdultFeatures(
            primary_account.GetAccountCapabilities());
      }

      MaybeAnchorForOverridableRequirements(provider_spec, result);

      result.live_allowed = GlicEnabling::CanUseAdultFeatures(
          primary_account.GetAccountCapabilities());

      result.share_image_allowed = GlicEnabling::CanUseAdultFeatures(
          primary_account.GetAccountCapabilities());
    }
  }

  if (profile->GetPrefs()->GetInteger(
          optimization_guide::prefs::kGeminiSettings) !=
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled)) {
    result.allowed_by_chrome_policy = false;
  }

  if (base::FeatureList::IsEnabled(features::kGlicUserStatusCheck)) {
    if (auto cached_user_status =
            GlicUserStatusFetcher::GetCachedUserStatus(profile);
        cached_user_status.has_value()) {
      switch (cached_user_status->user_status_code) {
        case UserStatusCode::DISABLED_BY_ADMIN:
          result.allowed_by_remote_admin = false;
          break;
        case UserStatusCode::DISABLED_OTHER:
          result.allowed_by_remote_other = false;
          break;
        case UserStatusCode::ENABLED:
          break;
        case UserStatusCode::SERVER_UNAVAILABLE:
          // We never cache SERVER_UNAVAILABLE.
          NOTREACHED();
      }
    }
  }
}

// Computes enablement for `profile` as if it were latched to `provider_spec`.
GlicEnabling::ProfileEnablement ComputeProfileEnablement(
    Profile* profile,
    const GlicProviderSpec& provider_spec,
    std::optional<std::string_view> session_country_override,
    const AccountInfo* account_info_override) {
  GlicEnabling::ProfileEnablement result;

  if (g_bypass_enablement_checks_for_testing) {
    return result;
  }

  GlicGlobalEnabling& global_enabling =
      g_browser_process->GetFeatures()->glic_global_enabling();

  result.feature_flag_enabled = base::FeatureList::IsEnabled(features::kGlic);
  if (session_country_override.has_value()) {
    result.allowed_by_country_filter =
        GlicEnabling::IsRetailDemoModeDesktop() ||
        EvaluateCountryEnablement(
            /*permanent_country_code=*/std::string_view(),
            *session_country_override);
  } else {
    result.allowed_by_country_filter = global_enabling.IsCountryEnabled();
  }
  result.allowed_by_locale_filter = global_enabling.IsLocaleEnabled();
  result.system_requirement_met = global_enabling.IsSystemRequirementMet();
  result.os_version_supported = global_enabling.IsOsVersionSupported();

  // The global criteria are shared by all providers. There is no
  // `features::kGeic` check for Gemini Enterprise here: a profile is only
  // latched to Gemini Enterprise if kGeic is enabled when the provider is
  // latched (see GlicProviderLatchFactory), and features don't change at
  // runtime.
  bool global_criteria_met = global_enabling.IsEnabledByGlobalCriteria();

  if (!profile || !profile->IsRegularProfile()) {
    result.is_regular_profile = false;
    result.fre_is_consented = false;
    if (!global_criteria_met) {
      result.feature_enabled = false;
    }
    return result;
  }

  result.fre_is_consented = HasCompletedFre(provider_spec, profile);
  if (!global_criteria_met) {
    result.anchor_entrypoint_override_active =
        result.feature_flag_enabled &&
        GlicEnabling::IsAnchoredButIneligible(
            global_criteria_met,
            IsAnchorable(provider_spec, result.fre_is_consented));
    if (!result.anchor_entrypoint_override_active) {
      result.feature_enabled = false;
      return result;
    }
  }

  // Gemini account eligibility (whether the consumer Google account may use
  // Gemini) doesn't apply to providers whose access is decided when the
  // provider is latched (Gemini Enterprise); see
  // GlicProviderSpec::RequiresGeminiAccountEligibility(). They skip the
  // rollout, the primary account's sign-in state and capabilities
  // (`account_info_override` is ignored), the GeminiSettings policy and the
  // server-side user status checks below. Those fields keep their default
  // (allowed) values, and the checks above still apply.
  if (provider_spec.RequiresGeminiAccountEligibility()) {
    ApplyGeminiAccountEligibility(profile, provider_spec,
                                  session_country_override,
                                  account_info_override, result);
  } else {
    // These providers keep the default (capable) account state, so only the
    // country filter can fail here.
    MaybeAnchorForOverridableRequirements(provider_spec, result);
  }

  result.live_allowed =
      result.live_allowed && provider_spec.SupportsFeature(GlicFeature::kLive);
  result.share_image_allowed =
      result.share_image_allowed &&
      provider_spec.SupportsFeature(GlicFeature::kShareImage);

  return result;
}

}  // namespace

GlicEnabling::ScopedBypassEnablementChecksForTesting::
    ScopedBypassEnablementChecksForTesting()
    : auto_reset_(&g_bypass_enablement_checks_for_testing, true) {}

GlicEnabling::ScopedBypassEnablementChecksForTesting::
    ~ScopedBypassEnablementChecksForTesting() = default;

// static
void GlicEnabling::SetSystemRequirementMetForTesting(std::optional<bool> met) {
  g_system_requirement_met_for_testing = met;
}

// static
bool GlicEnabling::IsRetailDemoModeDesktop() {
#if BUILDFLAG(IS_ANDROID)
  return ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_DESKTOP &&
         base::android::device_info::is_retail_demo_mode();
#else
  return false;
#endif
}

// static
bool GlicEnablingDelegate::GetCountryEnablement(
    std::string_view permanent_country_code,
    std::string_view session_country_code) {
  return EvaluateCountryEnablement(permanent_country_code,
                                   session_country_code);
}

// static
bool GlicEnablingDelegate::GetCountryEnablementForMinorAccounts(
    std::string_view permanent_country_code,
    std::string_view session_country_code) {
  return EvaluateCountryEnablementMinor(permanent_country_code,
                                        session_country_code);
}

std::string GlicEnablingDelegate::GetPermanentCountryCode() const {
  return GetVariationsPermanentCountryCode();
}

std::string GlicEnablingDelegate::GetSessionCountryCode() const {
  return GetVariationsSessionCountryCode();
}

std::string GlicEnablingDelegate::GetLocale() const {
  // Allow null startup_data for tests.
  auto* startup_data = g_browser_process->startup_data();
  if (!startup_data) {
    return std::string();
  }
  return base::ToLowerASCII(startup_data->actual_locale());
}

GlicEnabling::ProfileEnablement::ProfileEnablement() = default;
GlicEnabling::ProfileEnablement::ProfileEnablement(ProfileEnablement&&) =
    default;
GlicEnabling::ProfileEnablement::~ProfileEnablement() = default;

// static
void GlicEnabling::RecordProfileEnablementMetrics(
    Profile* profile,
    EnablementMetricsPhase phase,
    const ProfileEnablement& enablement) {
  std::string_view suffix =
      phase == EnablementMetricsPhase::kStartup ? "Startup" : "SteadyState";
  GlicMetricReporter reporter(profile);
  bool is_enabled = enablement.IsEnabled();
  reporter.RecordBoolean(base::StrCat({"ProfileEnablement.IsEnabled.", suffix}),
                         is_enabled);

  RecordDisabledReasonsWith(enablement, reporter, suffix);
  if (!enablement.feature_enabled) {
    RecordFeatureDisabledReasonsWith(enablement, reporter, suffix);
  }

  if (is_enabled) {
    reporter.RecordBoolean(
        base::StrCat({"ProfileEnablement.IsConsented.", suffix}),
        enablement.fre_is_consented);
  }
  reporter.RecordBoolean(
      base::StrCat({"ProfileEnablement.EligibleForLive.", suffix}),
      enablement.EligibleForLive());
  reporter.RecordBoolean(
      base::StrCat(
          {"ProfileEnablement.IsPrimaryAccountFullySignedIn.", suffix}),
      enablement.primary_account_is_fully_signed_in);
  if (enablement.ShouldShowAnchoredGlicButton()) {
    RecordAnchoredDespiteEligibilityReasonsWith(enablement, reporter, suffix);
  }

  reporter.RecordBoolean(
      base::StrCat(
          {"ProfileEnablement.IsPrimaryAccountNeedsSignedIn.", suffix}),
      enablement.primary_account_needs_signed_in);
}

bool GlicEnabling::ProfileEnablement::IsProfileEligible() const {
  return feature_enabled && is_regular_profile;
}

bool GlicEnabling::ProfileEnablement::IsEnabled() const {
  bool base_checks = IsProfileEligible() && is_rolled_out &&
                     primary_account_is_capable && !DisallowedByAdmin() &&
                     allowed_by_remote_other;

  if (!base_checks) {
    return false;
  }

  return allowed_by_country_filter && allowed_by_locale_filter;
}

bool GlicEnabling::ProfileEnablement::IsEnabledAndConsented() const {
  return IsEnabled() && fre_is_consented;
}

bool GlicEnabling::ProfileEnablement::ShouldShowSettingsPage() const {
  const bool show_ai_settings_for_testing = base::FeatureList::IsEnabled(
      optimization_guide::features::kAiSettingsPageForceAvailable);

  // If the feature is disabled by enterprise policy, the settings page
  // should be shown (it will be shown in a policy-disabled state) only if
  // all other non-enterprise conditions are met: the account has all
  // appropriate permissions and has previously completed the FRE before the
  // policy went into effect. The settings page should also be shown if the
  // settings testing flag is enabled.
  return show_ai_settings_for_testing ||
         (IsProfileEligible() && is_rolled_out && primary_account_is_capable &&
          allowed_by_remote_other && fre_is_consented);
}

bool GlicEnabling::ProfileEnablement::ShouldShowGlicButton() const {
  if (!feature_flag_enabled || !is_regular_profile) {
    return false;
  }
  if (IsEnabled()) {
    return true;
  }
  if (anchor_entrypoint_override_active) {
    return !DisallowedByAdmin() && is_rolled_out;
  }
  return false;
}

bool GlicEnabling::ProfileEnablement::ShouldShowAnchoredGlicButton() const {
  return anchor_entrypoint_override_active && ShouldShowGlicButton();
}

bool GlicEnabling::ProfileEnablement::EligibleForLive() const {
  return IsProfileEligible() && live_allowed;
}

bool GlicEnabling::ProfileEnablement::EligibleForShareImage() const {
  return IsProfileEligible() && share_image_allowed;
}

bool GlicEnabling::ProfileEnablement::DisallowedByAdmin() const {
  return !allowed_by_chrome_policy || !allowed_by_remote_admin;
}

// static
GlicEnabling::ProfileEnablement GlicEnabling::EnablementForProfile(
    Profile* profile) {
  return ComputeProfileEnablement(profile, GetGlicProviderSpec(profile),
                                  /*session_country_override=*/std::nullopt,
                                  /*account_info_override=*/nullptr);
}

GlicGlobalEnabling::GlicGlobalEnabling(
    std::unique_ptr<GlicEnablingDelegate> delegate)
    : delegate_(std::move(delegate)) {
  locale_enablement_ = GetLocaleEnablement(*delegate_);
}

GlicGlobalEnabling::~GlicGlobalEnabling() = default;

bool GlicGlobalEnabling::IsSystemRequirementMet() const {
  if (g_system_requirement_met_for_testing.has_value()) {
    return *g_system_requirement_met_for_testing;
  }
  static const bool supported_system_requirements = [] {
    if (!base::CommandLine::ForCurrentProcess()->HasSwitch(
            switches::kTestType)) {
      if (base::SysInfo::AmountOfTotalPhysicalMemory() <
          base::MiB(base::saturated_cast<uint64_t>(
              features::kGlicMinRequiredRamMb.Get()))) {
        return false;
      }
    }

#if BUILDFLAG(IS_ANDROID)
    if (!base::CommandLine::ForCurrentProcess()->HasSwitch(
            switches::kTestType)) {
      if (!IsAndroidFormFactorAllowed(
              ui::GetDeviceFormFactor(),
              base::android::device_info::is_foldable())) {
        return false;
      }
    }
#endif
#if BUILDFLAG(IS_CHROMEOS)
    constexpr base::ByteSize kMinimumMemoryThreshold = base::GiB(7);
    const bool bypass_cbx_requirement =
        GlicEnabling::IsLikelyDogfoodClient() &&
        base::SysInfo::AmountOfTotalPhysicalMemory() >= kMinimumMemoryThreshold;

    return (bypass_cbx_requirement ||
            base::FeatureList::IsEnabled(
                chromeos::features::kFeatureManagementGlic));
#else
    return true;
#endif  // BUILDFLAG(IS_CHROMEOS)
  }();

  return supported_system_requirements;
}

#if BUILDFLAG(IS_ANDROID)
// static
bool GlicGlobalEnabling::IsAndroidFormFactorAllowed(
    ui::DeviceFormFactor form_factor,
    bool is_foldable) {
  return form_factor == ui::DEVICE_FORM_FACTOR_PHONE ||
         form_factor == ui::DEVICE_FORM_FACTOR_FOLDABLE || is_foldable ||
         form_factor == ui::DEVICE_FORM_FACTOR_DESKTOP ||
         (form_factor == ui::DEVICE_FORM_FACTOR_TABLET &&
          base::FeatureList::IsEnabled(features::kGlicAndroidTablet));
}

// static
bool GlicGlobalEnabling::IsAndroidSidePanelFormFactor(
    ui::DeviceFormFactor form_factor,
    bool is_foldable) {
  if (is_foldable) {
    return false;
  }
  return form_factor == ui::DEVICE_FORM_FACTOR_DESKTOP ||
         (form_factor == ui::DEVICE_FORM_FACTOR_TABLET &&
          base::FeatureList::IsEnabled(features::kGlicAndroidTablet));
}

// static
bool GlicGlobalEnabling::IsGlicVoiceEnabledForFormFactor(
    ui::DeviceFormFactor form_factor) {
  switch (form_factor) {
    case ui::DEVICE_FORM_FACTOR_PHONE:
    case ui::DEVICE_FORM_FACTOR_FOLDABLE:
    case ui::DEVICE_FORM_FACTOR_TABLET:
      // Check the feature only here, so other form factors never activate a
      // GlicVoice study.
      return base::FeatureList::IsEnabled(features::kGlicVoice);
    case ui::DEVICE_FORM_FACTOR_DESKTOP:
    case ui::DEVICE_FORM_FACTOR_TV:
    case ui::DEVICE_FORM_FACTOR_AUTOMOTIVE:
    case ui::DEVICE_FORM_FACTOR_XR:
      return false;
  }
  NOTREACHED();
}

// static
bool GlicGlobalEnabling::IsGlicVoiceEnabled() {
  return IsGlicVoiceEnabledForFormFactor(ui::GetDeviceFormFactor());
}
#endif  // BUILDFLAG(IS_ANDROID)

bool GlicGlobalEnabling::IsOsVersionSupported() {
#if BUILDFLAG(IS_ANDROID)
  // Glic requires Foreground Services (FGS) to run, which has strict
  // requirements starting from Android S (see b/515767943).
  return base::android::android_info::sdk_int() >=
         base::android::android_info::SDK_VERSION_S;
#else
  return true;
#endif
}

bool GlicGlobalEnabling::IsEnabledByGlobalCriteria() const {
  if (g_bypass_enablement_checks_for_testing) {
    return true;
  }
  // It is important that this value not change at runtime in production. Any
  // future updates to this function must maintain that property.
  bool is_enabled = base::FeatureList::IsEnabled(features::kGlic) &&
                    locale_enablement_.value_or(true);

  return is_enabled && IsOsVersionSupported() && IsSystemRequirementMet();
}

bool GlicEnabling::IsOsVersionSupported() {
  return GlicGlobalEnabling::IsOsVersionSupported();
}

bool GlicGlobalEnabling::IsCountryEnabled() {
  return IsCountryEnabledImpl(&GlicEnablingDelegate::GetCountryEnablement,
                              is_country_enabled_, last_checked_countries_);
}

bool GlicGlobalEnabling::IsCountryEnabledForMinorAccounts() {
  return IsCountryEnabledImpl(
      &GlicEnablingDelegate::GetCountryEnablementForMinorAccounts,
      is_country_enabled_for_minor_accounts_,
      last_checked_countries_for_minor_accounts_);
}

bool GlicGlobalEnabling::ShouldUseWebActuationDisclosureCountryVariant() const {
  if (!base::FeatureList::IsEnabled(
          features::kGlicWebActuationDisclosureCountryVariant)) {
    return false;
  }
  const std::vector<std::string> enabled_countries =
      GetFieldTrialParamAsSplitString(
          features::kGlicWebActuationDisclosureCountryVariant,
          "enabled_countries", "gb,au,nz");
  return IsCountryInList(enabled_countries,
                         delegate_->GetPermanentCountryCode(),
                         delegate_->GetSessionCountryCode(),
                         CountryMatchStrategy::kSessionPrecedence);
}

bool GlicGlobalEnabling::IsCountryEnabledImpl(
    CountryEvaluator evaluate,
    bool& is_enabled,
    std::optional<LastCheckedCountries>& last_checked_countries) {
  if (is_enabled) {
    return true;
  }
  if (GlicEnabling::IsRetailDemoModeDesktop()) {
    is_enabled = true;
    return true;
  }
  LastCheckedCountries current_countries{delegate_->GetPermanentCountryCode(),
                                         delegate_->GetSessionCountryCode()};
  if (last_checked_countries.has_value() &&
      *last_checked_countries == current_countries) {
    return false;
  }
  last_checked_countries = current_countries;

  is_enabled = evaluate(current_countries.permanent_country,
                        current_countries.session_country);
  return is_enabled;
}

void GlicGlobalEnabling::UpdateStateForTesting(
    std::unique_ptr<GlicEnablingDelegate> new_delegate) {
  delegate_ = std::move(new_delegate);
  locale_enablement_ = GetLocaleEnablement(*delegate_);
  is_country_enabled_ = false;
  last_checked_countries_.reset();
  is_country_enabled_for_minor_accounts_ = false;
  last_checked_countries_for_minor_accounts_.reset();
}

// static
bool GlicEnabling::IsSystemRequirementMet() {
  return g_browser_process->GetFeatures()
      ->glic_global_enabling()
      .IsSystemRequirementMet();
}

// static
bool GlicEnabling::IsEnabledByGlobalCriteria() {
  return g_browser_process->GetFeatures()
      ->glic_global_enabling()
      .IsEnabledByGlobalCriteria();
}

// static
bool GlicEnabling::IsLikelyDogfoodClient() {
  if (base::FeatureList::IsEnabled(features::kGlicIgnoreDogfoodClient)) {
    return false;
  }
  variations::VariationsService* variations_service =
      g_browser_process->variations_service();
  return variations_service && variations_service->IsLikelyDogfoodClient();
}

// static
bool GlicEnabling::IsProfileEligible(Profile* profile) {
  // Glic is supported only in regular profiles (i.e. disabled in incognito,
  // guest, system profile, etc.).
  if (!profile || !profile->IsRegularProfile()) {
    return false;
  }

  if (g_bypass_enablement_checks_for_testing) {
    return true;
  }

#if BUILDFLAG(IS_CHROMEOS)
  if (!IsChromeOSProfileEligible(profile)) {
    return false;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  bool global_criteria = IsEnabledByGlobalCriteria();
  bool consented = HasConsentedForProfile(profile);

  // A profile is eligible if global criteria are met OR if the user previously
  // onboarded and the anchor override is active (to keep the entry point
  // visible for error states).
  return global_criteria ||
         IsAnchoredButIneligible(
             global_criteria,
             IsAnchorable(GetGlicProviderSpec(profile), consented));
}

// static
bool GlicEnabling::IsAnchoredButIneligible(bool global_criteria_met,
                                           bool consented) {
  return !global_criteria_met && consented && IsSystemRequirementMet() &&
         base::FeatureList::IsEnabled(features::kGlic) &&
         base::FeatureList::IsEnabled(
             features::kGlicAnchorEntryPointForOnboardedUsers);
}

// static
void GlicEnabling::RecordProfileIneligibilityMetricsAtStartup(
    Profile* profile) {
  if (g_bypass_enablement_checks_for_testing) {
    return;
  }

  // Only record related metrics if the profile is ineligible.
  if (IsProfileEligible(profile)) {
    return;
  }

  GlicMetricReporter reporter(profile);
  reporter.RecordBoolean("ProfileEnablement.IsEnabled.Startup", false);

  // Log specific causes of ineligibility.
  if (!IsEnabledByGlobalCriteria()) {
    reporter.RecordEnumeration("ProfileEnablement.DisabledReason.Startup",
                               DisabledReason::kFeatureDisabled);
  }
  // Aside from flag enablement, `profile` can also be ineligible if it is not
  // a regular profile, or it fails ChromeOS-specific checks in
  // `IsProfileEligible`.
  bool not_regular_profile = false;
  if (!profile || !(profile->IsRegularProfile())) {
    not_regular_profile = true;
  }
#if BUILDFLAG(IS_CHROMEOS)
  if (!IsChromeOSProfileEligible(profile)) {
    not_regular_profile = true;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  if (not_regular_profile) {
    reporter.RecordEnumeration("ProfileEnablement.DisabledReason.Startup",
                               DisabledReason::kNotRegularProfile);
  }
}

// static
bool GlicEnabling::IsEnabledForProfile(Profile* profile) {
  return EnablementForProfile(profile).IsEnabled();
}

// static
bool GlicEnabling::IsEnabledForFirstRunProfile(
    Profile* profile,
    std::string_view session_country,
    const AccountInfo& account_info) {
  // Gemini Enterprise doesn't use the consumer First Run Gemini step.
  if (!GetGlicProviderSpec(profile).RequiresGeminiAccountEligibility()) {
    return false;
  }
  // Chrome First Run dedicated checks should go first before 'general' GiC
  // eligibility checks.
  if (!CanUseAdultFeatures(account_info.GetAccountCapabilities())) {
    return false;
  }
  // On first run, the permanent consistency country is not available yet (and
  // is meant to stay empty until the next launch), so evaluate eligibility
  // using `session_country` only.
  return ComputeProfileEnablement(profile, GetGlicProviderSpec(profile),
                                  session_country, &account_info)
      .IsEnabled();
}

// static
bool GlicEnabling::IsEnabledForProvider(Profile* profile,
                                        GlicProvider provider) {
  // Only the provider's static properties are used, so the spec doesn't need
  // the options (such as the guest URL) of a real latch.
  const std::unique_ptr<const GlicProviderSpec> provider_spec =
      CreateGlicProviderSpec(provider, /*geic_options=*/{});
  return ComputeProfileEnablement(profile, *provider_spec,
                                  /*session_country_override=*/std::nullopt,
                                  /*account_info_override=*/nullptr)
      .IsEnabled();
}

// static
bool GlicEnabling::CanSwitchToEligibleProvider(Profile* profile) {
  if (!profile || profile->IsOffTheRecord()) {
    return false;
  }
  const GlicProviderSpec& spec = GetGlicProviderSpec(profile);
  for (int i = 0; i <= std::to_underlying(GlicProvider::kMaxValue); ++i) {
    const auto provider = static_cast<GlicProvider>(i);
    // `CanSwitchToProvider()` is checked first since it's cheap and false for
    // the current provider.
    if (spec.CanSwitchToProvider(*profile, provider) &&
        IsEnabledForProvider(profile, provider)) {
      return true;
    }
  }
  return false;
}

// static
bool GlicEnabling::ShouldShowProviderSwitcherInSettings(Profile* profile) {
  return GetGlicProviderSpec(profile).CanSwitchBetweenGeminiProviders() &&
         CanSwitchToEligibleProvider(profile);
}

// static
bool GlicEnabling::WasPreviouslyNotAllowed(Profile* profile) {
  return profile &&
         profile->GetPrefs()->GetBoolean(prefs::kGlicPreviouslyNotAllowed);
}

// static
bool GlicEnabling::HasConsentedForProfile(Profile* profile) {
  return profile && HasCompletedFre(GetGlicProviderSpec(profile), profile);
}

// static
void GlicEnabling::RegisterDefaultHotkeyScopeSyntheticTrial(Profile* profile) {
#if BUILDFLAG(IS_ANDROID)
  // Hotkeys are only supported on desktop platforms.
  return;
#else
  if (!base::FeatureList::IsEnabled(features::kGlicHotkeyLocalScope) ||
      !g_browser_process || !g_browser_process->local_state()) {
    return;
  }

  if (!HasConsentedForProfile(profile)) {
    return;
  }

  const int default_scope = g_browser_process->local_state()->GetInteger(
      prefs::kGlicDefaultHotkeyScope);
  std::string_view group_name;
  if (default_scope == std::to_underlying(prefs::DefaultHotkeyScope::kLocal)) {
    group_name = kGlicHotkeyDefaultLocalScopeGroupName;
  } else if (default_scope ==
             std::to_underlying(prefs::DefaultHotkeyScope::kGlobal)) {
    group_name = kGlicHotkeyDefaultGlobalScopeGroupName;
  } else {
    // Intentionally ignore kNotMigrated or any unexpected values.
    return;
  }

  ChromeMetricsServiceAccessor::RegisterSyntheticFieldTrial(
      kGlicHotkeyDefaultScopeTrialName, group_name,
      variations::SyntheticTrialAnnotationMode::kCurrentLog);
#endif
}

// static
bool GlicEnabling::IsEnabledAndConsentForProfile(Profile* profile) {
  return EnablementForProfile(profile).IsEnabledAndConsented();
}

// static
bool GlicEnabling::DidDismissForProfile(Profile* profile) {
  return profile && GetCompletedFre(profile) == prefs::FreStatus::kIncomplete;
}

// static
bool GlicEnabling::IsReadyForProfile(Profile* profile) {
  return profile &&
         GetProfileReadyState(profile) == mojom::ProfileReadyState::kReady;
}

namespace {

mojom::ProfileReadyState GetProfileReadyStateFromEnablement(
    const GlicEnabling::ProfileEnablement& enablement) {
  // The order of these checks is important. Higher priority states (like admin
  // disablement or sign-in requirements) should be returned first.
  if (enablement.DisallowedByAdmin()) {
    return mojom::ProfileReadyState::kDisabledByAdmin;
  }

  if (!enablement.primary_account_is_fully_signed_in ||
      enablement.primary_account_needs_signed_in) {
    return mojom::ProfileReadyState::kSignInRequired;
  }

  // If the account is not capable, we only want to return a specific error
  // state if the entry point is "anchored" (i.e. the user has onboarded
  // previously and we want to show the button in an error state instead of
  // hiding it).
  if (!enablement.primary_account_is_capable) {
    if (enablement.anchor_entrypoint_override_active) {
      return mojom::ProfileReadyState::kIneligibleAccount;
    } else {
      return mojom::ProfileReadyState::kIneligible;
    }
  }

  // Similar to account capability, for country filtering we only show a
  // specific mismatch error if the entry point is anchored.
  if (!enablement.allowed_by_country_filter) {
    if (enablement.anchor_entrypoint_override_active) {
      return mojom::ProfileReadyState::kLocationMismatch;
    } else {
      return mojom::ProfileReadyState::kIneligible;
    }
  }

  // If the account is anchored but we haven't identified a more specific
  // reason for ineligibility above (like country or account capability),
  // return a general ineligible account state. This prevents an anchored
  // button from ever showing a 'Ready' state.
  if (enablement.anchor_entrypoint_override_active) {
    return mojom::ProfileReadyState::kIneligibleAccount;
  }

  // Fallthrough for any other reason the profile might not be enabled.
  if (!enablement.IsEnabled()) {
    return mojom::ProfileReadyState::kIneligible;
  }

  return mojom::ProfileReadyState::kReady;
}

}  // namespace

// static
mojom::ProfileReadyState GlicEnabling::GetProfileReadyState(Profile* profile) {
  auto* command_line = base::CommandLine::ForCurrentProcess();
  if (command_line->HasSwitch(::switches::kGlicAutomation)) {
    return mojom::ProfileReadyState::kReady;
  }

  return GetProfileReadyStateFromEnablement(EnablementForProfile(profile));
}

// static
GlicProviderChange GlicEnabling::GetPendingProviderChange(Profile* profile) {
  // GEiC being disabled (`kGeic` or its `enabled` param) needs no check here:
  // `geic::ResolveGeicGuestUrl()` then resolves to Gemini, as it did when the
  // provider was latched, so the result is `kNone`.
  if (!profile ||
      !base::FeatureList::IsEnabled(features::kGeicProviderChangePrompt)) {
    return GlicProviderChange::kNone;
  }
  return GlicProviderLatchFactory::GetPendingProviderChange(
      base::PassKey<GlicEnabling>(), profile);
}

// static
bool GlicEnabling::IsEligibleForGlicTieredRollout(Profile* profile) {
  if (base::FeatureList::IsEnabled(features::kGlicTieredRollout) &&
      profile->GetPrefs()->GetBoolean(prefs::kGlicRolloutEligibility)) {
    return true;
  }

  subscription_eligibility::SubscriptionEligibilityService*
      subscription_eligibility_service = subscription_eligibility::
          SubscriptionEligibilityServiceFactory::GetForProfile(profile);
  if (!subscription_eligibility_service) {
    return false;
  }
  // When `kGlicSubscriptionBenefitsEligibility` is enabled, rollout eligibility
  // is determined by the synced subscription benefits priority pref instead of
  // the AI subscription tier.
  if (base::FeatureList::IsEnabled(
          features::kGlicSubscriptionBenefitsEligibility)) {
    return features::HasAnyEligibleGlicBenefit(
        subscription_eligibility_service->GetSubscriptionBenefits(),
        features::GetGlicEligibleBenefits());
  }
  return base::FeatureList::IsEnabled(features::kGlicTieredRolloutV2) &&
         features::GetGlicTieredRolloutV2EligibleTiers().contains(
             subscription_eligibility_service->GetAiSubscriptionTier());
}

// static
bool GlicEnabling::IsInternalsWebUIEnabled(Profile* profile) {
  return base::FeatureList::IsEnabled(features::kGlic) &&
         profile->IsRegularProfile();
}

// static
bool GlicEnabling::ShouldShowSettingsPage(Profile* profile) {
  return EnablementForProfile(profile).ShouldShowSettingsPage();
}

bool GlicEnabling::ShouldShowWebActuationToggle() const {
  auto* command_line = base::CommandLine::ForCurrentProcess();
  if (command_line->HasSwitch(::switches::kGlicAlwaysShowWebActuationToggle)) {
    return true;
  }
  if (!base::FeatureList::IsEnabled(features::kGlicWebActuationSetting)) {
    return false;
  }

  // If the account is ineligible, hide the toggle.
  auto* glic_service =
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile_);
  if (!glic_service) {
    return false;
  }
  if (!glic_service->HasActorPolicyChecker()) {
    return false;
  }
  if (!provider_spec_->IsActuationSupported()) {
    return false;
  }
  if (glic_service->actor_policy_checker().CannotActOnWebReason() ==
      glic::GlicActorPolicyChecker::CannotActReason::
          kAccountCapabilityIneligible) {
    return false;
  }

  bool is_managed = IsBrowserManaged(profile_);
  bool is_enterprise_account = IsEnterpriseAccount(profile_);

  // Enterprise Case: Align toggle visibility with GlicActorPolicyChecker.
  if (is_managed || is_enterprise_account) {
    return glic_service->actor_policy_checker().CanActOnWeb();
  }

  // Google one User
  // If not managed, we check consumer subscription eligibility.
  const bool use_subscription_benefits = base::FeatureList::IsEnabled(
      features::kGlicSubscriptionBenefitsEligibility);
  const base::flat_set<int32_t>& allowed_tiers =
      glic::GlicActorPolicyChecker::GetActorEligibleTiers();
  base::flat_set<std::string> allowed_benefits;
  if (use_subscription_benefits) {
    allowed_benefits = features::GetGlicActorEligibleBenefits();
  }
  // If nothing is configured as eligible, the toggle should never be shown.
  if (use_subscription_benefits ? allowed_benefits.empty()
                                : allowed_tiers.empty()) {
    return false;
  }

  // Keep the toggle visible once a non-default preference is stored.
  if (!IsUserEnabledActuationOnWebDefault()) {
    return true;
  }

  // When enabled, also show the toggle to eligible subscribers.
  if (base::FeatureList::IsEnabled(features::kGlicWebActuationSettingsToggle)) {
    // Always show the toggle for internal dogfooders, mirroring the bypass in
    // GlicActorPolicyChecker.
    if (glic::GlicEnabling::IsLikelyDogfoodClient()) {
      return true;
    }
    // Strict subscription check for external users.
    auto* subscription_service = subscription_eligibility::
        SubscriptionEligibilityServiceFactory::GetForProfile(profile_);
    CHECK(subscription_service);
    if (use_subscription_benefits) {
      return features::HasAnyEligibleGlicBenefit(
          subscription_service->GetSubscriptionBenefits(), allowed_benefits);
    }
    return allowed_tiers.contains(
        subscription_service->GetAiSubscriptionTier());
  }
  return false;
}

// static
bool GlicEnabling::ShouldUseWebActuationDisclosureCountryVariant() {
  return g_browser_process->GetFeatures()
      ->glic_global_enabling()
      .ShouldUseWebActuationDisclosureCountryVariant();
}

bool GlicEnabling::ShouldShowGlicButton(Profile* profile) {
  return EnablementForProfile(profile).ShouldShowGlicButton();
}

void GlicEnabling::OnGlicSettingsPolicyChanged() {
  // Update the overall enabled status as the policy has changed.
  UpdateEnabledStatus();
}

#if BUILDFLAG(IS_CHROMEOS)
// static
bool GlicEnabling::IsChromeOSProfileEligible(Profile* profile) {
  if (!ash::IsUserBrowserContext(profile)) {
    // We only allow regular user session profiles.
    // E.g. disallowed on login screen.
    return false;
  }
  auto* user =
      ash::BrowserContextHelper::Get()->GetUserByBrowserContext(profile);
  if (user == nullptr) {
    // When there is no signed in user on ChromeOS, assume that the profile is
    // not eligible.
    return false;
  }
  switch (user->GetType()) {
    case user_manager::UserType::kRegular:
    case user_manager::UserType::kChild:
      // These are ok to use Glic.
      break;
    case user_manager::UserType::kGuest:
    case user_manager::UserType::kPublicAccount:
    case user_manager::UserType::kKioskChromeApp:
    case user_manager::UserType::kKioskWebApp:
    case user_manager::UserType::kKioskIWA:
    case user_manager::UserType::kKioskArcvmApp:
      // Disallows guest session, and device local account sessions.
      return false;
  }
  return true;
}
#endif  // BUILDFLAG(IS_CHROMEOS)

// static
bool GlicEnabling::IsPdfSummarizeEnabled(Profile* profile) {
  return IsEnabledForProfile(profile) &&
         GetGlicProviderSpec(profile).SupportsFeature(
             GlicFeature::kPdfSummarize);
}

// static
bool GlicEnabling::IsTextSelectionContextMenuEnabled(Profile* profile) {
  return IsEnabledForProfile(profile) &&
         GetGlicProviderSpec(profile).SupportsFeature(
             GlicFeature::kTextSelectionContextMenu);
}

// static
bool GlicEnabling::IsContextualMenuItemEnabled(
    Profile* profile,
    const std::u16string& selection_text) {
  const bool text_selection_menu_enabled =
      IsTextSelectionContextMenuEnabled(profile) &&
      !base::TrimWhitespace(std::u16string_view(selection_text), base::TRIM_ALL)
           .empty();
  const bool enabled = IsEnabledForProfile(profile) &&
                       (GetGlicProviderSpec(profile).SupportsFeature(
                            GlicFeature::kContextMenu) ||
                        text_selection_menu_enabled);
  GlicMetricReporter(profile).RecordBoolean("WebContentContextMenu.Enabled",
                                            enabled);
  return enabled;
}

// static
bool GlicEnabling::IsInlineCueEnabledForProfile(Profile* profile) {
  return IsEnabledForProfile(profile) &&
         GetGlicProviderSpec(profile).SupportsFeature(
             GlicFeature::kSelectionInlineCue);
}

// static
bool GlicEnabling::IsLiveAndFloatyEnabledForProfile(Profile* profile) {
  return GetGlicProviderSpec(profile).SupportsFeature(GlicFeature::kLive);
}

// static
bool GlicEnabling::IsShareImageEnabledForProfile(Profile* profile) {
  auto enablement = EnablementForProfile(profile);
  return enablement.IsEnabled() && enablement.EligibleForShareImage() &&
         GetGlicProviderSpec(profile).SupportsFeature(GlicFeature::kShareImage);
}

// static
bool GlicEnabling::IsOsEntryPointEnabledForProfile(Profile* profile) {
  return GetGlicProviderSpec(profile).SupportsFeature(
             GlicFeature::kOsEntryPoints) &&
         IsEnabledAndConsentForProfile(profile);
}

// static
std::unique_ptr<GlicEnabling> GlicEnabling::CreateForTesting(  // IN-TEST
    Profile* profile,
    ProfileAttributesStorage* profile_attributes_storage) {
  return std::make_unique<GlicEnabling>(base::PassKey<GlicEnabling>(), profile,
                                        profile_attributes_storage,
                                        /*actor_policy_checker=*/nullptr);
}

class GlicEnabling::StartupSignalObserver final
    : public variations::VariationsService::Observer,
      public policy::PolicyService::Observer {
 public:
  StartupSignalObserver(Profile* profile,
                        base::RepeatingClosure on_enabled_status_changed,
                        base::RepeatingClosure on_policy_changed)
      : on_enabled_status_changed_(std::move(on_enabled_status_changed)),
        on_policy_changed_(std::move(on_policy_changed)) {
    if (g_browser_process) {
      if (variations::VariationsService* variations_service =
              g_browser_process->variations_service()) {
        variations_service_observation_.Observe(variations_service);
      }
      if (PrefService* local_state = g_browser_process->local_state()) {
        local_state_pref_registrar_.Init(local_state);
        auto observe_if_registered = [&](const char* pref_name) {
          if (local_state->FindPreference(pref_name)) {
            local_state_pref_registrar_.Add(pref_name,
                                            on_enabled_status_changed_);
          }
        };
#if !BUILDFLAG(IS_ANDROID)
        observe_if_registered(variations::prefs::kVariationsRestrictParameter);
#endif
#if BUILDFLAG(IS_WIN)
        observe_if_registered(
            policy::policy_prefs::kAzureActiveDirectoryManagement);
        observe_if_registered(
            policy::policy_prefs::kAzureActiveDirectoryDeviceManagement);
        observe_if_registered(
            policy::policy_prefs::kEnterpriseMDMManagementWindows);
#elif BUILDFLAG(IS_MAC)
        observe_if_registered(
            policy::policy_prefs::kEnterpriseMDMManagementMac);
#elif BUILDFLAG(IS_ANDROID)
        observe_if_registered(
            policy::policy_prefs::kEnterpriseMDMManagementAndroid);
#endif
      }
    }
#if BUILDFLAG(IS_ANDROID)
    variations_session_started_subscription_ =
        chrome::android::RegisterVariationsSessionStartedCallback(
            on_enabled_status_changed_);
#endif
    if (policy::ProfilePolicyConnector* policy_connector =
            profile->GetProfilePolicyConnector()) {
      if (policy::PolicyService* policy_service =
              policy_connector->policy_service()) {
        if (!policy_service->IsInitializationComplete(
                policy::POLICY_DOMAIN_CHROME)) {
          observed_policy_service_ = policy_service;
          observed_policy_service_->AddObserver(policy::POLICY_DOMAIN_CHROME,
                                                this);
        }
      }
    }
  }

  ~StartupSignalObserver() override {
    if (observed_policy_service_) {
      observed_policy_service_->RemoveObserver(policy::POLICY_DOMAIN_CHROME,
                                               this);
      observed_policy_service_ = nullptr;
    }
  }

  // variations::VariationsService::Observer:
  void OnCountryOrAdminAreaChanged() override {
    on_enabled_status_changed_.Run();
  }
  void OnVariationsServiceDestroyed() override {
    variations_service_observation_.Reset();
  }

  // policy::PolicyService::Observer:
  void OnPolicyServiceInitialized(policy::PolicyDomain domain) override {
    if (domain == policy::POLICY_DOMAIN_CHROME) {
      if (observed_policy_service_) {
        observed_policy_service_->RemoveObserver(policy::POLICY_DOMAIN_CHROME,
                                                 this);
        observed_policy_service_ = nullptr;
      }
      on_policy_changed_.Run();
    }
  }

 private:
  base::RepeatingClosure on_enabled_status_changed_;
  base::RepeatingClosure on_policy_changed_;
  PrefChangeRegistrar local_state_pref_registrar_;
#if BUILDFLAG(IS_ANDROID)
  base::CallbackListSubscription variations_session_started_subscription_;
#endif
  base::ScopedObservation<variations::VariationsService,
                          variations::VariationsService::Observer>
      variations_service_observation_{this};
  raw_ptr<policy::PolicyService> observed_policy_service_ = nullptr;
};

GlicEnabling::GlicEnabling(
    base::PassKey<GlicKeyedService, GlicEnabling> pass_key,
    Profile* profile,
    ProfileAttributesStorage* profile_attributes_storage,
    GlicActorPolicyChecker* actor_policy_checker)
    : provider_spec_(GetGlicProviderSpec(profile)),
      profile_(profile),
      profile_attributes_storage_(profile_attributes_storage),
      actor_policy_checker_(actor_policy_checker) {
  pref_registrar_.Init(profile_->GetPrefs());
  // Only the active provider's FRE pref is observed, so that changes to the
  // other provider's FRE don't notify consent observers.
  pref_registrar_.Add(provider_spec_->GetFreStore().GetStatusPrefName(),
                      base::BindRepeating(&GlicEnabling::UpdateConsentStatus,
                                          base::Unretained(this)));
  pref_registrar_.Add(
      prefs::kGlicUserEnabledActuationOnWeb,
      base::BindRepeating(&GlicEnabling::OnUserEnabledActuationOnWebChanged,
                          base::Unretained(this)));
  pref_registrar_.Add(
      prefs::kGlicExperimentalTriggeringEnabled,
      base::BindRepeating(&GlicEnabling::OnExperimentalTriggeringEnabledChanged,
                          base::Unretained(this)));
  pref_registrar_.Add(
      prefs::kGlicSparkPolicySettings,
      base::BindRepeating(
          &GlicEnabling::MaybeNotifyExperimentalTriggeringStateChanged,
          base::Unretained(this)));

  startup_signal_observer_ = std::make_unique<StartupSignalObserver>(
      profile_,
      base::BindRepeating(&GlicEnabling::UpdateEnabledStatus,
                          base::Unretained(this)),
      base::BindRepeating(
          &GlicEnabling::MaybeNotifyExperimentalTriggeringStateChanged,
          base::Unretained(this)));

  // The provider is latched before GlicEnabling is created, so it doesn't
  // change for the lifetime of this object. Consumer Gemini account eligibility
  // and policy checks (rollout, primary account identity and capabilities,
  // GeminiSettings policy, server-side user status, and AI subscription tier)
  // don't apply to providers that skip those checks (Gemini Enterprise).
  // Profiles that can switch providers still watch them, since they decide
  // whether the switch is offered.
  const bool requires_gemini_account_eligibility =
      provider_spec_->RequiresGeminiAccountEligibility();
  if (requires_gemini_account_eligibility ||
      provider_spec_->CanSwitchBetweenGeminiProviders()) {
    pref_registrar_.Add(
        optimization_guide::prefs::kGeminiSettings,
        base::BindRepeating(&GlicEnabling::OnGlicSettingsPolicyChanged,
                            base::Unretained(this)));

    if (!base::FeatureList::IsEnabled(features::kGlicRollout) &&
        base::FeatureList::IsEnabled(features::kGlicTieredRollout)) {
      pref_registrar_.Add(
          prefs::kGlicRolloutEligibility,
          base::BindRepeating(&GlicEnabling::OnTieredRolloutStatusMaybeChanged,
                              base::Unretained(this)));
    }

    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile);
    CHECK(identity_manager);
    identity_manager_observation_.Observe(identity_manager);

    if (base::FeatureList::IsEnabled(features::kGlicUserStatusCheck)) {
      glic_user_status_fetcher_ = std::make_unique<GlicUserStatusFetcher>(
          profile_, base::BindRepeating(&GlicEnabling::UpdateEnabledStatus,
                                        base::Unretained(this)));
    }

    subscription_eligibility::SubscriptionEligibilityService*
        subscription_eligibility_service = subscription_eligibility::
            SubscriptionEligibilityServiceFactory::GetForProfile(profile);
    if (subscription_eligibility_service) {
      subscription_eligibility_service_observation_.Observe(
          subscription_eligibility_service);
    }
  }

  if (actor_policy_checker_) {
    act_on_web_capability_subscription_ =
        actor_policy_checker_->AddActOnWebCapabilityChangedCallback(
            base::BindRepeating(&GlicEnabling::OnActOnWebCapabilityChanged,
                                base::Unretained(this)));
  }

  static_assert(std::is_final_v<GlicEnabling>,
                "If you want to inherit from GlicEnabling, ensure this "
                "function call does not violate the 'no virtual functions in "
                "constructors' style guide rule. Consider a 2-phase setup");
#if BUILDFLAG(IS_ANDROID)
  if (provider_spec_->SupportsFeature(GlicFeature::kExperimentalTriggering) &&
      base::FeatureList::IsEnabled(features::kGlicBackgroundActuation)) {
    background_actuation_capability_ =
        std::make_unique<BackgroundActuationCapability>(
            profile_->GetPrefs(),
            IdentityManagerFactory::GetForProfile(profile_),
            base::BindRepeating(
                &GlicEnabling::MaybeNotifyExperimentalTriggeringStateChanged,
                base::Unretained(this)));
  }
#endif  // BUILDFLAG(IS_ANDROID)
  if (signin::IdentityManager* identity_manager =
          IdentityManagerFactory::GetForProfile(profile_)) {
    last_primary_account_id_ =
        identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  }
  MaybeNotifyExperimentalTriggeringStateChanged();
  int pref_state =
      profile_->GetPrefs()->GetInteger(prefs::kGlicLastProfileReadyState);
  last_profile_ready_state_ = GetSanitizedProfileReadyState(pref_state);
  MaybeNotifyProfileReadyStateChanged();
}
GlicEnabling::~GlicEnabling() = default;

bool GlicEnabling::IsAllowed() {
  return IsEnabledForProfile(profile_);
}

bool GlicEnabling::HasConsented() const {
  return GetCompletedFre() == prefs::FreStatus::kCompleted;
}

// static
prefs::FreStatus GlicEnabling::GetCompletedFre(Profile* profile) {
  return GetFreStore(profile).GetStatus(profile);
}

prefs::FreStatus GlicEnabling::GetCompletedFre() const {
  return provider_spec_->GetFreStore().GetStatus(profile_);
}

void GlicEnabling::SetCompletedFre(prefs::FreStatus status) {
  provider_spec_->GetFreStore().SetStatus(profile_, status);
}

bool GlicEnabling::GetUserEnabledActuationOnWeb() const {
  if (base::FeatureList::IsEnabled(
          features::kGlicExperimentalTriggeringOptInBypass)) {
    return true;
  }
  return profile_->GetPrefs()->GetBoolean(
      prefs::kGlicUserEnabledActuationOnWeb);
}

bool GlicEnabling::IsUserEnabledActuationOnWebDefault() const {
  const PrefService::Preference* pref = profile_->GetPrefs()->FindPreference(
      prefs::kGlicUserEnabledActuationOnWeb);
  return pref && pref->IsDefaultValue();
}

bool GlicEnabling::IsExperimentalTriggeringEnabledDefault() const {
  const PrefService::Preference* pref = profile_->GetPrefs()->FindPreference(
      prefs::kGlicExperimentalTriggeringEnabled);
  return pref && pref->IsDefaultValue();
}

bool GlicEnabling::IsExperimentalTriggeringUserControlled() const {
  const PrefService::Preference* pref = profile_->GetPrefs()->FindPreference(
      prefs::kGlicExperimentalTriggeringEnabled);
  return pref && !pref->IsManaged();
}

bool GlicEnabling::ShouldShowExperimentalTriggeringToggle() const {
  if (!provider_spec_->SupportsFeature(GlicFeature::kExperimentalTriggering)) {
    return false;
  }
  if (!ShouldShowWebActuationToggle()) {
    return false;
  }
  if (!IsExperimentalTriggeringUserControlled()) {
    return false;
  }
  return !IsExperimentalTriggeringEnabledDefault();
}

void GlicEnabling::SetUserEnabledActuationOnWeb(bool enabled) {
  profile_->GetPrefs()->SetBoolean(prefs::kGlicUserEnabledActuationOnWeb,
                                   enabled);
}

bool GlicEnabling::GetExperimentalTriggeringEnabled() const {
  if (base::FeatureList::IsEnabled(
          features::kGlicExperimentalTriggeringOptInBypass)) {
    return true;
  }
  return profile_->GetPrefs()->GetBoolean(
      prefs::kGlicExperimentalTriggeringEnabled);
}

// static
bool GlicEnabling::IsBrowserManaged(Profile* profile) {
  if (!profile) {
    return false;
  }
  auto* management_service_factory =
      policy::ManagementServiceFactory::GetInstance();
  auto* browser_management_service =
      management_service_factory->GetForProfile(profile);
  return browser_management_service && browser_management_service->IsManaged();
}

// static
bool GlicEnabling::IsDeviceManaged() {
  auto* management_service_factory =
      policy::ManagementServiceFactory::GetInstance();
  auto* platform_management_service =
      management_service_factory->GetForPlatform();
  return platform_management_service &&
         platform_management_service->IsManaged();
}

// static
bool GlicEnabling::IsAccountDataProtected(Profile* profile) {
  if (!profile) {
    return false;
  }

  bool is_enterprise_account_data_protected = false;
  // Ensure that assumptions about when we do or do not update the cached user
  // status are not broken.
  // LINT.IfChange(GlicCachedUserStatusScope)
  if (base::FeatureList::IsEnabled(features::kGlicUserStatusCheck)) {
    std::optional<glic::CachedUserStatus> cached_user_status =
        glic::GlicUserStatusFetcher::GetCachedUserStatus(profile);
    if (cached_user_status.has_value()) {
      is_enterprise_account_data_protected =
          cached_user_status->is_enterprise_account_data_protected;
    } else {
      // NOTE: Do not return false as a fail-closed here. CachedUserStatus is
      // only fetched when `is_managed` of
      // GlicUserStatusFetcher::UpdateUserStatus is true. Returning false means
      // gating all the non-enterprise accounts from actuation.
    }
  }
  // LINT.ThenChange(//chrome/browser/glic/glic_user_status_fetcher.cc:GlicCachedUserStatusScope)

  return is_enterprise_account_data_protected;
}

// static
signin::Tribool GlicEnabling::IsAccountManaged(Profile* profile) {
  if (!profile) {
    return signin::Tribool::kUnknown;
  }

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  if (!identity_manager) {
    return signin::Tribool::kUnknown;
  }

  // `account_info` is empty if the user has not signed in.
  const CoreAccountInfo account_info =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  const AccountInfo extended_account_info =
      identity_manager->FindExtendedAccountInfoByAccountId(
          account_info.account_id);
  return extended_account_info.IsManaged();
}

// static
bool GlicEnabling::IsEnterpriseAccount(Profile* profile) {
  // Note: `IsAccountDataProtected()` and `IsAccountManaged()` check for
  // Workspace accounts. They are backed by two different Google API endpoints.
  return IsAccountDataProtected(profile) ||
         (IsAccountManaged(profile) == signin::Tribool::kTrue);
}

// static
bool GlicEnabling::CanUseAdultFeatures(
    const AccountCapabilities& capabilities) {
  return capabilities.can_use_model_execution_features() ==
         signin::Tribool::kTrue;
}

// static
GlicEnabling::NativeFreProfileEligibility
GlicEnabling::GetNativeFreProfileEligibility(Profile* profile) {
#if !BUILDFLAG(IS_ANDROID)
  return NativeFreProfileEligibility::kIneligibleOrDisabled;
#else
  if (!profile || !profile->IsRegularProfile()) {
    return NativeFreProfileEligibility::kIneligibleOrDisabled;
  }

  if (!base::CommandLine::ForCurrentProcess()->HasSwitch(
          ::switches::kGlicAutomation)) {
    const ProfileEnablement enablement = EnablementForProfile(profile);
    const mojom::ProfileReadyState ready_state =
        GetProfileReadyStateFromEnablement(enablement);
    if (ready_state == mojom::ProfileReadyState::kSignInRequired) {
      return enablement.primary_account_needs_signed_in
                 ? NativeFreProfileEligibility::kSignedOut
                 : NativeFreProfileEligibility::kSignInError;
    }
    if (ready_state != mojom::ProfileReadyState::kReady) {
      return NativeFreProfileEligibility::kNotReadyOther;
    }
  }

  // Exclude Gemini Enterprise (GEiC); Workspace accounts on Glic stay eligible.
  if (!GetGlicProviderSpec(profile).RequiresGeminiAccountEligibility()) {
    return NativeFreProfileEligibility::kIneligibleOrDisabled;
  }

  if (!base::CommandLine::ForCurrentProcess()->HasSwitch(
          ::switches::kGlicDev)) {
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile);
    if (!identity_manager) {
      return NativeFreProfileEligibility::kIneligibleOrDisabled;
    }
    AccountInfo primary_account =
        identity_manager->FindExtendedAccountInfoByAccountId(
            identity_manager->GetPrimaryAccountId(
                signin::ConsentLevel::kSignin));
    // 18+ only. kReady is not enough: in minor-enabled countries, minors are
    // Glic-capable via can_use_gemini_in_chrome.
    if (!CanUseAdultFeatures(primary_account.GetAccountCapabilities())) {
      return NativeFreProfileEligibility::kIneligibleOrDisabled;
    }
  }

  // Query last: this activates the Finch study.
  return base::FeatureList::IsEnabled(features::kGlicNativeFreAndroid)
             ? NativeFreProfileEligibility::kEligible
             : NativeFreProfileEligibility::kIneligibleOrDisabled;
#endif  // !BUILDFLAG(IS_ANDROID)
}

bool GlicEnabling::IsProfileEligibleForNativeFre(Profile* profile) {
  return GetNativeFreProfileEligibility(profile) ==
         NativeFreProfileEligibility::kEligible;
}

syncer::DeviceInfo::GlicExperimentalTriggeringState
GlicEnabling::GetExperimentalTriggeringState() const {
  return ComputeExperimentalTriggeringState().first;
}

ExperimentalTriggeringNotReadyReason
GlicEnabling::GetExperimentalTriggeringNotReadyReason() const {
  return ComputeExperimentalTriggeringState().second;
}

std::pair<syncer::DeviceInfo::GlicExperimentalTriggeringState,
          ExperimentalTriggeringNotReadyReason>
GlicEnabling::ComputeExperimentalTriggeringState() const {
  using State = syncer::DeviceInfo::GlicExperimentalTriggeringState;
  using Reason = ExperimentalTriggeringNotReadyReason;

  if (!IsEnabledForProfile(profile_)) {
    return {State::kUnavailable, Reason::kGlicNotEnabled};
  }

  if (!provider_spec_->SupportsFeature(GlicFeature::kExperimentalTriggering)) {
    return {State::kUnavailable, Reason::kFeatureDisabled};
  }

  bool is_managed = IsBrowserManaged(profile_) || IsDeviceManaged() ||
                    IsEnterpriseAccount(profile_);

  // Apply policy if managed, unless it's a dogfood client or exempt from
  // policy control.
  if (is_managed && !IsLikelyDogfoodClient() &&
      !base::FeatureList::IsEnabled(
          features::kExperimentalTriggeringPolicyControlExemption)) {
    // Check policy
    auto* pref_service = profile_->GetPrefs();
    auto policy_state = static_cast<glic::prefs::GlicSparkPolicyState>(
        pref_service->GetInteger(glic::prefs::kGlicSparkPolicySettings));
    if (policy_state != glic::prefs::GlicSparkPolicyState::kEnabled) {
      return {State::kUnavailable, Reason::kDisabledBySparkPolicy};
    }
  }

  // Experimental triggering exists to let the server start actuation on this
  // device, so don't advertise it if the profile cannot act on the web (e.g.
  // due to enterprise policy or account eligibility). Otherwise the server
  // may route requests here that can never succeed. Note that a policy URL
  // allowlist leaves CanActOnWeb() true, deferring to per-URL evaluation.
  if (!actor_policy_checker_ || !actor_policy_checker_->CanActOnWeb()) {
    return {State::kUnavailable, Reason::kCannotActOnWeb};
  }

  switch (GetRequiredExperimentalOptIn()) {
    case RequiredExperimentalOptIn::kGlic:
      return {State::kNeedsOptIn, Reason::kMissingGlicOptIn};
    case RequiredExperimentalOptIn::kActuation:
      return {State::kNeedsOptIn, Reason::kMissingActuationOptIn};
    case RequiredExperimentalOptIn::kExperimental:
      return {State::kNeedsOptIn, Reason::kMissingExperimentalOptIn};
    case RequiredExperimentalOptIn::kNotNeeded:
      return {State::kReady, Reason::kNone};
  }
}

std::optional<int> GlicEnabling::GetExperimentalTriggeringVersion() const {
  if (GetExperimentalTriggeringState() ==
      syncer::DeviceInfo::GlicExperimentalTriggeringState::kUnavailable) {
    return std::nullopt;
  }
  return kExperimentalTriggeringProtocolVersion;
}

namespace {

bool IsChromePolicyInitialized(Profile* profile) {
  policy::ProfilePolicyConnector* connector =
      profile->GetProfilePolicyConnector();
  return !connector || !connector->policy_service() ||
         connector->policy_service()->IsInitializationComplete(
             policy::POLICY_DOMAIN_CHROME);
}

bool IsVariationsSessionInitialized(Profile* profile,
                                    bool require_google_internal_account) {
#if BUILDFLAG(IS_ANDROID)
  if (!g_browser_process || !g_browser_process->variations_service() ||
      base::FeatureList::IsEnabled(features::kGlicIgnoreDogfoodClient)) {
    return true;
  }
  if (require_google_internal_account) {
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile);
    if (!identity_manager ||
        !gaia::IsGoogleInternalAccountEmail(
            identity_manager
                ->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
                .email)) {
      return true;
    }
  }
  return chrome::android::IsVariationsSessionStarted();
#else
  return true;
#endif
}

bool HasConfirmedNegativeCapability(signin::IdentityManager* identity_manager) {
  if (!identity_manager) {
    return false;
  }
  const CoreAccountId primary_id =
      identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  if (primary_id.empty()) {
    return false;
  }
  const AccountCapabilities capabilities =
      identity_manager->FindExtendedAccountInfoByAccountId(primary_id)
          .GetAccountCapabilities();
  return capabilities.can_use_model_execution_features() ==
             signin::Tribool::kFalse ||
         capabilities.can_use_gemini_in_chrome() == signin::Tribool::kFalse;
}

bool HasConfirmedNegativeModelExecutionCapability(
    signin::IdentityManager* identity_manager) {
  if (!identity_manager) {
    return false;
  }
  const CoreAccountId primary_id =
      identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  if (primary_id.empty()) {
    return false;
  }
  const AccountCapabilities capabilities =
      identity_manager->FindExtendedAccountInfoByAccountId(primary_id)
          .GetAccountCapabilities();
  return capabilities.can_use_model_execution_features() ==
         signin::Tribool::kFalse;
}

std::optional<ExperimentalTriggeringStateTransition>
GetExperimentalTriggeringStateTransition(
    syncer::DeviceInfo::GlicExperimentalTriggeringState prev,
    syncer::DeviceInfo::GlicExperimentalTriggeringState next) {
  using State = syncer::DeviceInfo::GlicExperimentalTriggeringState;
  using Transition = ExperimentalTriggeringStateTransition;
  switch (prev) {
    case State::kUnavailable:
      switch (next) {
        case State::kUnavailable:
          return std::nullopt;
        case State::kNeedsOptIn:
          return Transition::kUnavailableToNeedsOptIn;
        case State::kReady:
          return Transition::kUnavailableToReady;
      }
    case State::kNeedsOptIn:
      switch (next) {
        case State::kUnavailable:
          return Transition::kNeedsOptInToUnavailable;
        case State::kNeedsOptIn:
          return std::nullopt;
        case State::kReady:
          return Transition::kNeedsOptInToReady;
      }
    case State::kReady:
      switch (next) {
        case State::kUnavailable:
          return Transition::kReadyToUnavailable;
        case State::kNeedsOptIn:
          return Transition::kReadyToNeedsOptIn;
        case State::kReady:
          return std::nullopt;
      }
  }
}

}  // namespace

bool GlicEnabling::IsExperimentalTriggeringUnavailableAuthoritative(
    ExperimentalTriggeringNotReadyReason reason) const {
  using Reason = ExperimentalTriggeringNotReadyReason;
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile_);
  if (identity_manager &&
      !identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    return true;
  }

  switch (reason) {
    case Reason::kNone:
    case Reason::kMissingGlicOptIn:
    case Reason::kMissingActuationOptIn:
    case Reason::kMissingExperimentalOptIn:
      return false;
    case Reason::kFeatureDisabled:
      return true;
    case Reason::kGlicNotEnabled: {
      const ProfileEnablement enablement = EnablementForProfile(profile_);
      if (!enablement.allowed_by_remote_admin ||
          !enablement.allowed_by_remote_other) {
        return true;
      }
      if (!enablement.primary_account_is_capable &&
          HasConfirmedNegativeCapability(identity_manager)) {
        return true;
      }
      if (!enablement.feature_enabled || !enablement.is_rolled_out ||
          !enablement.allowed_by_locale_filter) {
        return true;
      }
      if (!enablement.allowed_by_country_filter &&
          (!GetVariationsPermanentCountryCode().empty() ||
           !GetVariationsSessionCountryCode().empty())) {
        return true;
      }
      if (!enablement.allowed_by_chrome_policy &&
          IsChromePolicyInitialized(profile_)) {
        return true;
      }
      return false;
    }
    case Reason::kDisabledBySparkPolicy:
      return IsChromePolicyInitialized(profile_) &&
             IsVariationsSessionInitialized(
                 profile_, /*require_google_internal_account=*/false);
    case Reason::kCannotActOnWeb: {
      if (!actor_policy_checker_) {
        return true;
      }
      switch (actor_policy_checker_->CannotActOnWebReason()) {
        case CannotActReason::kProviderUnsupported:
          return true;
        case CannotActReason::kAccountCapabilityIneligible:
          return HasConfirmedNegativeModelExecutionCapability(identity_manager);
        case CannotActReason::kDisabledByPolicy:
        case CannotActReason::kEnterpriseWithoutManagement:
        case CannotActReason::kAccountMissingChromeBenefits:
          return IsChromePolicyInitialized(profile_) &&
                 IsVariationsSessionInitialized(
                     profile_, /*require_google_internal_account=*/true);
        case CannotActReason::kNone:
          return false;
      }
    }
  }
}

syncer::DeviceInfo::GlicExperimentalTriggeringInfo::StatusOrInfo
GlicEnabling::GetExperimentalTriggeringSyncInfo() const {
  using State = syncer::DeviceInfo::GlicExperimentalTriggeringState;
  using Info = syncer::DeviceInfo::GlicExperimentalTriggeringInfo;
  const auto [state, reason] = ComputeExperimentalTriggeringState();
  if (state != State::kUnavailable) {
    return Info(state, kExperimentalTriggeringProtocolVersion,
                GetExperimentalTriggeringCapabilities());
  }
  if (!base::FeatureList::IsEnabled(
          features::kGlicLatchExperimentalTriggeringSyncInfo) ||
      IsExperimentalTriggeringUnavailableAuthoritative(reason)) {
    return Info();
  }
  return Info::NotReady();
}

base::flat_set<std::string>
GlicEnabling::GetExperimentalTriggeringCapabilities() const {
  if (GetExperimentalTriggeringState() ==
      syncer::DeviceInfo::GlicExperimentalTriggeringState::kUnavailable) {
    return {};
  }
  base::flat_set<std::string> capabilities = {kGlicCapabilityStructuredYields,
                                              kGlicCapabilityPaymentMetadata};
  if (provider_spec_->SupportsFeature(
          GlicFeature::kExperimentalTriggeringScreenshot)) {
    capabilities.insert(kGlicCapabilityScreenshot);
  }
#if BUILDFLAG(IS_ANDROID)
  if (background_actuation_capability_ &&
      background_actuation_capability_->can_actuate_in_background()) {
    capabilities.insert(kGlicCapabilityBackgroundActuation);
    // The opt-in notification can only be shown if Actor notifications are
    // allowed, which `can_actuate_in_background()` also requires.
    if (base::FeatureList::IsEnabled(
            features::kGlicExperimentalTriggeringBackgroundOptInNotification)) {
      capabilities.insert(kGlicCapabilityBackgroundOptIn);
    }
  }
#endif  // BUILDFLAG(IS_ANDROID)
  return capabilities;
}

RequiredExperimentalOptIn GlicEnabling::GetRequiredExperimentalOptIn() const {
  if (!HasConsented()) {
    return RequiredExperimentalOptIn::kGlic;
  }
  if (!GetUserEnabledActuationOnWeb()) {
    return RequiredExperimentalOptIn::kActuation;
  }
  if (!GetExperimentalTriggeringEnabled()) {
    return RequiredExperimentalOptIn::kExperimental;
  }
  return RequiredExperimentalOptIn::kNotNeeded;
}

void GlicEnabling::SetExperimentalTriggeringEnabled(bool enabled) {
  profile_->GetPrefs()->SetBoolean(prefs::kGlicExperimentalTriggeringEnabled,
                                   enabled);
}

void GlicEnabling::MaybeRecordStartupMetrics() {
  if (recorded_startup_metrics_) {
    return;
  }

  recorded_startup_metrics_ = true;
  RecordProfileEnablementMetrics(profile_, EnablementMetricsPhase::kStartup,
                                 EnablementForProfile(profile_));
}

// static
void GlicEnabling::RecordSteadyStateMetrics(
    Profile* profile,
    const ProfileEnablement& enablement) {
  RecordProfileEnablementMetrics(profile, EnablementMetricsPhase::kSteadyState,
                                 enablement);
  if (GlicKeyedService* service = GlicKeyedService::Get(profile)) {
    GlicMetricReporter(profile).RecordEnumeration(
        "ExperimentalTriggering.NotReadyReason.SteadyState",
        service->enabling().GetExperimentalTriggeringNotReadyReason());
  }
}

// static
void GlicEnabling::RecordProfileEnablementMetricsForTesting(
    Profile* profile,
    EnablementMetricsPhase phase,
    const ProfileEnablement& enablement) {
  RecordProfileEnablementMetrics(profile, phase, enablement);
}

base::CallbackListSubscription GlicEnabling::RegisterAllowedChanged(
    EnableChangedCallback callback) {
  return enable_changed_callback_list_.Add(std::move(callback));
}

base::CallbackListSubscription GlicEnabling::RegisterOnConsentChanged(
    ConsentChangedCallback callback) {
  return consent_changed_callback_list_.Add(std::move(callback));
}

base::CallbackListSubscription
GlicEnabling::RegisterOnUserEnabledActuationOnWebChanged(
    UserEnabledActuationOnWebChangedCallback callback) {
  return user_enabled_actuation_on_web_changed_callback_list_.Add(
      std::move(callback));
}

void GlicEnabling::OnUserEnabledActuationOnWebChanged() {
  user_enabled_actuation_on_web_changed_callback_list_.Notify();
  MaybeNotifyExperimentalTriggeringStateChanged();
}

base::CallbackListSubscription
GlicEnabling::RegisterOnExperimentalTriggeringEnabledChanged(
    ExperimentalTriggeringEnabledChangedCallback callback) {
  return experimental_triggering_enabled_changed_callback_list_.Add(
      std::move(callback));
}

void GlicEnabling::OnExperimentalTriggeringEnabledChanged() {
  experimental_triggering_enabled_changed_callback_list_.Notify();
  MaybeNotifyExperimentalTriggeringStateChanged();
}

void GlicEnabling::OnActOnWebCapabilityChanged(bool can_act_on_web) {
  MaybeNotifyExperimentalTriggeringStateChanged();
}

base::CallbackListSubscription
GlicEnabling::RegisterOnExperimentalTriggeringStateChanged(
    ExperimentalTriggeringStateChangedCallback callback) {
  return experimental_triggering_state_changed_callback_list_.Add(
      std::move(callback));
}

base::CallbackListSubscription GlicEnabling::RegisterOnShowSettingsPageChanged(
    ShowSettingsPageChangedCallback callback) {
  return show_settings_page_changed_callback_list_.Add(std::move(callback));
}

base::CallbackListSubscription GlicEnabling::RegisterProfileReadyStateChanged(
    ProfileReadyStateChangedCallback callback) {
  return profile_ready_state_changed_callback_list_.Add(std::move(callback));
}

void GlicEnabling::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  if (event_details.GetEventTypeFor(signin::ConsentLevel::kSignin) ==
      signin::PrimaryAccountChangeEvent::Type::kCleared) {
    if (auto* service = GlicKeyedService::Get(profile_)) {
      service->client_data_storage().ClearAll();
    } else {
      profile_->GetPrefs()->ClearPref(prefs::kGlicClientDataStorage);
    }
#if BUILDFLAG(IS_ANDROID)
    provider_spec_->GetFreStore().OnPrimaryAccountCleared(profile_);
    profile_->GetPrefs()->ClearPref(prefs::kGlicUserEnabledActuationOnWeb);
    profile_->GetPrefs()->ClearPref(prefs::kGlicGeolocationEnabled);
    profile_->GetPrefs()->ClearPref(prefs::kGlicCameraEnabled);
    profile_->GetPrefs()->ClearPref(prefs::kGlicCameraPermissionDialogDeclined);
#endif
  }
  UpdateEnabledStatus();
}

void GlicEnabling::OnIdentityManagerShutdown(
    signin::IdentityManager* identity_manager) {
  identity_manager_observation_.Reset();
  subscription_eligibility_service_observation_.Reset();
  startup_signal_observer_.reset();
  pref_registrar_.RemoveAll();
  glic_user_status_fetcher_.reset();
}

void GlicEnabling::OnExtendedAccountInfoUpdated(const AccountInfo& info) {
  UpdateEnabledStatus();
}

void GlicEnabling::OnExtendedAccountInfoRemoved(const AccountInfo& info) {
  UpdateEnabledStatus();
}

void GlicEnabling::OnRefreshTokensLoaded() {
  UpdateEnabledStatus();
}

void GlicEnabling::OnRefreshTokenRemovedForAccount(
    const CoreAccountId& account_id) {
  UpdateEnabledStatus();
}

void GlicEnabling::OnTieredRolloutStatusMaybeChanged() {
  UpdateEnabledStatus();
}

void GlicEnabling::OnAiSubscriptionTierUpdated(int32_t new_subscription_tier) {
  UpdateEnabledStatus();
}

void GlicEnabling::OnSubscriptionBenefitsUpdated(
    const base::flat_set<std::string>& subscription_benefits) {
  UpdateEnabledStatus();
}

void GlicEnabling::OnErrorStateOfRefreshTokenUpdatedForAccount(
    const CoreAccountInfo& account_info,
    const GoogleServiceAuthError& error,
    signin_metrics::SourceForRefreshTokenOperation token_operation_source) {
  // Check that the account info here is the same as the primary account, and
  // ignore all events that are not about the primary account.
  if (identity_manager_observation_.GetSource()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin) != account_info) {
    return;
  }
  UpdateEnabledStatus();
}

void GlicEnabling::UpdateEnabledStatus() {
  if (provider_spec_->RequiresGeminiAccountEligibility()) {
    if (IsAllowed()) {
      profile_->GetPrefs()->SetBoolean(prefs::kGlicPreviouslyNotAllowed, false);
    } else {
      signin::IdentityManager* identity_manager =
          IdentityManagerFactory::GetForProfile(profile_);
      if (identity_manager &&
          identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
        profile_->GetPrefs()->SetBoolean(prefs::kGlicPreviouslyNotAllowed,
                                         true);
      }
    }
  }
  if (profile_attributes_storage_) {
    if (ProfileAttributesEntry* entry =
            profile_attributes_storage_->GetProfileAttributesWithPath(
                profile_->GetPath())) {
      entry->SetIsGlicEligible(IsAllowed());
    }
  }
  enable_changed_callback_list_.Notify();
  show_settings_page_changed_callback_list_.Notify();
  MaybeNotifyProfileReadyStateChanged();
  MaybeNotifyExperimentalTriggeringStateChanged();
}

void GlicEnabling::UpdateConsentStatus() {
  OnLatchedProviderFreStatusChanged(*profile_);
  RegisterDefaultHotkeyScopeSyntheticTrial(profile_);
  consent_changed_callback_list_.Notify();
  show_settings_page_changed_callback_list_.Notify();
  MaybeNotifyProfileReadyStateChanged();
  MaybeNotifyExperimentalTriggeringStateChanged();
}

void GlicEnabling::MaybeNotifyExperimentalTriggeringStateChanged() {
  using State = syncer::DeviceInfo::GlicExperimentalTriggeringState;
  // Detect sign-out or account switches before reading the transition-tracking
  // pref so `GlicActorPolicyChecker::OnPrimaryAccountChanged()` (which fires
  // before `GlicEnabling::OnPrimaryAccountChanged()` due to construction order)
  // does not log a pre-clear downgrade transition.
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile_);
  if (identity_manager) {
    const CoreAccountId current_account_id =
        identity_manager->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
    if (current_account_id != last_primary_account_id_) {
      if (!last_primary_account_id_.empty()) {
        profile_->GetPrefs()->ClearPref(
            prefs::kGlicLastExperimentalTriggeringState);
      }
      last_primary_account_id_ = current_account_id;
    }
  }
  const auto [state, reason] = ComputeExperimentalTriggeringState();
  if (last_experimental_triggering_state_ != std::pair(state, reason)) {
    if (auto* actor_service = actor::ActorKeyedService::Get(profile_)) {
      actor_service->GetJournal().Log(
          GURL(), actor::TaskId(),
          "GlicEnabling::ExperimentalTriggeringStateChanged",
          actor::JournalDetailsBuilder()
              .Add("outcome", ToString(state))
              .Add("reasons", ToString(reason))
              .Build());
    }
  }

  // Update the persisted last-state pref and record transitions for all
  // authoritative states.
  const bool is_authoritative =
      state != State::kUnavailable ||
      !base::FeatureList::IsEnabled(
          features::kGlicLatchExperimentalTriggeringSyncInfo) ||
      IsExperimentalTriggeringUnavailableAuthoritative(reason);
  const bool has_primary_account =
      !identity_manager ||
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin);
  if (!has_primary_account) {
    profile_->GetPrefs()->ClearPref(
        prefs::kGlicLastExperimentalTriggeringState);
  } else if (is_authoritative) {
    const int raw_prev = profile_->GetPrefs()->GetInteger(
        prefs::kGlicLastExperimentalTriggeringState);
    const bool has_prev = raw_prev >= static_cast<int>(State::kUnavailable) &&
                          raw_prev <= static_cast<int>(State::kMaxValue);
    if (!has_prev) {
      // Initial seeding (first run after upgrade, or first evaluation after
      // sign-in / account switch): persist without recording a transition.
      profile_->GetPrefs()->SetInteger(
          prefs::kGlicLastExperimentalTriggeringState, static_cast<int>(state));
    } else if (const State prev_state = static_cast<State>(raw_prev);
               prev_state != state) {
      profile_->GetPrefs()->SetInteger(
          prefs::kGlicLastExperimentalTriggeringState, static_cast<int>(state));
      if (std::optional<ExperimentalTriggeringStateTransition> transition =
              GetExperimentalTriggeringStateTransition(prev_state, state)) {
        GlicMetricReporter(profile_).RecordEnumeration(
            "ExperimentalTriggering.StateTransition", *transition);
      }
      if (prev_state != State::kUnavailable && state == State::kUnavailable) {
        GlicMetricReporter(profile_).RecordEnumeration(
            "ExperimentalTriggering.NotReadyReason.DowngradeTransition",
            reason);
      }
    }
  }

  // Only notify observers (e.g. Sync DeviceInfo refresh) when publishing an
  // authoritative state whose `(state, capabilities)` changed or when
  // transitioning out of `NotReady` to an authoritative state. Transitioning
  // into `NotReady` is a no-op for `LocalDeviceInfoProviderImpl`.
  base::flat_set<std::string> capabilities =
      GetExperimentalTriggeringCapabilities();
  const bool was_not_ready = last_experimental_triggering_state_.has_value() &&
                             !last_experimental_triggering_is_authoritative_;
  const bool changed =
      is_authoritative &&
      (!last_experimental_triggering_state_ || was_not_ready ||
       last_experimental_triggering_state_->first != state ||
       capabilities != last_experimental_triggering_capabilities_);
  last_experimental_triggering_state_.emplace(state, reason);
  last_experimental_triggering_is_authoritative_ = is_authoritative;
  last_experimental_triggering_capabilities_ = std::move(capabilities);
  if (changed) {
    experimental_triggering_state_changed_callback_list_.Notify();
  }
}

void GlicEnabling::MaybeNotifyProfileReadyStateChanged() {
  mojom::ProfileReadyState new_state = GetProfileReadyState(profile_);
  if (new_state != last_profile_ready_state_) {
    last_profile_ready_state_ = new_state;
    // Only update the persisted pref if Glic is NOT in a ready state.
    // This allows the pref to hold onto the last observed unhealthy state
    // until it's cleared on user interaction.
    if (new_state != mojom::ProfileReadyState::kReady) {
      profile_->GetPrefs()->SetInteger(prefs::kGlicLastProfileReadyState,
                                       static_cast<int>(new_state));
    }
  }

  profile_ready_state_changed_callback_list_.Notify();
}

void GlicEnabling::MaybeRecordRecoveryOnInteraction() {
  mojom::ProfileReadyState current_state = GetProfileReadyState(profile_);
  if (current_state != mojom::ProfileReadyState::kReady) {
    return;
  }

  int last_state_val =
      profile_->GetPrefs()->GetInteger(prefs::kGlicLastProfileReadyState);
  mojom::ProfileReadyState last_state =
      GetSanitizedProfileReadyState(last_state_val);

  if (last_state != mojom::ProfileReadyState::kReady) {
    GlicMetricReporter reporter(profile_);
    reporter.RecordEnumeration("ProfileEnablement.RecoveredFromState",
                               last_state);

    // Clear/reset the persisted preference so we don't log it again on next
    // clicks.
    profile_->GetPrefs()->SetInteger(
        prefs::kGlicLastProfileReadyState,
        static_cast<int>(mojom::ProfileReadyState::kReady));
  }
}

}  // namespace glic
