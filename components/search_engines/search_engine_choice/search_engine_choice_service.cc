// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/search_engines/search_engine_choice/search_engine_choice_service.h"

#include <inttypes.h>

#include <algorithm>
#include <memory>
#include <optional>

#include "base/callback_list.h"
#include "base/check_deref.h"
#include "base/check_is_test.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/json/json_reader.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ref.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/no_destructor.h"
#include "base/not_fatal_until.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/version.h"
#include "base/version_info/version_info.h"
#include "components/country_codes/country_codes.h"
#include "components/metrics/profile_metrics_service.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/policy_service.h"
#include "components/policy/policy_constants.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/regional_capabilities/access/country_access_reason.h"
#include "components/regional_capabilities/program_settings.h"
#include "components/regional_capabilities/regional_capabilities_country_id.h"
#include "components/regional_capabilities/regional_capabilities_metrics.h"
#include "components/regional_capabilities/regional_capabilities_service.h"
#include "components/regional_capabilities/regional_capabilities_switches.h"
#include "components/regional_capabilities/regional_capabilities_utils.h"
#include "components/search_engines/choice_made_location.h"
#include "components/search_engines/search_engine_choice/buildflags.h"
#include "components/search_engines/search_engine_choice/choice_completion_metadata_store.h"
#include "components/search_engines/search_engine_choice/search_engine_choice_metrics_service_accessor.h"
#include "components/search_engines/search_engine_choice/search_engine_choice_switches.h"
#include "components/search_engines/search_engine_choice/search_engine_choice_utils.h"
#include "components/search_engines/search_engine_type.h"
#include "components/search_engines/search_engines_pref_names.h"
#include "components/search_engines/search_engines_switches.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data_util.h"
#include "components/search_engines/template_url_prepopulate_data.h"
#include "components/search_engines/template_url_prepopulate_data_resolver.h"
#include "components/search_engines/template_url_service.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/version_info/version_info.h"
#include "third_party/search_engines_data/resources/definitions/prepopulated_engines.h"

#if !BUILDFLAG(IS_FUCHSIA)
#include "components/variations/service/variations_service.h"  // nogncheck
#endif

using ::country_codes::CountryId;
using ::regional_capabilities::SearchEngineChoiceScreenConditions;
using LocationCompatibility =
    ::regional_capabilities::RegionalCapabilitiesService::LocationCompatibility;

namespace search_engines {
namespace {

#if BUILDFLAG(CHOICE_SCREEN_IN_CHROME)
// The choice screen should be shown if the `DefaultSearchProviderEnabled`
// policy is not set, or set to true and the
// `DefaultSearchProviderSearchURL` policy is not set.
bool IsSearchEngineChoiceScreenAllowedByPolicy(
    const policy::PolicyService& policy_service) {
  const auto& policies = policy_service.GetPolicies(
      policy::PolicyNamespace(policy::POLICY_DOMAIN_CHROME, std::string()));

  const auto* default_search_provider_enabled = policies.GetValue(
      policy::key::kDefaultSearchProviderEnabled, base::Value::Type::BOOLEAN);
  // Policy is not set.
  if (!default_search_provider_enabled) {
    return true;
  }

  if (default_search_provider_enabled->GetBool()) {
    const auto* default_search_provider_search_url =
        policies.GetValue(policy::key::kDefaultSearchProviderSearchURL,
                          base::Value::Type::STRING);
    if (!default_search_provider_search_url) {
      return true;
    }
  }
  return false;
}
#endif

SearchEngineType GetDefaultSearchEngineType(
    TemplateURLService& template_url_service) {
  const TemplateURL* default_search_engine =
      template_url_service.GetDefaultSearchProvider();

  return default_search_engine ? default_search_engine->GetEngineType(
                                     template_url_service.search_terms_data())
                               : SEARCH_ENGINE_OTHER;
}

// Returns true if the version is valid and can be compared to the current
// Chrome version.
bool IsValidVersionFormat(const base::Version& version) {
  if (!version.IsValid()) {
    return false;
  }

  // The version should have the same number of components as the current Chrome
  // version.
  if (version.components().size() !=
      version_info::GetVersion().components().size()) {
    return false;
  }
  return true;
}

// Logs the outcome of a reprompt attempt for a specific key (either a specific
// country or the wildcard).
void LogSearchRepromptKeyHistograms(RepromptResult result, bool is_wildcard) {
  // `RepromptResult::kInvalidDictionary` and `RepromptResult::kNoReprompt` are
  // recorded separately.
  CHECK_NE(result, RepromptResult::kInvalidDictionary);
  CHECK_NE(result, RepromptResult::kNoReprompt);

  base::UmaHistogramEnumeration(kSearchEngineChoiceRepromptHistogram, result);
  if (is_wildcard) {
    base::UmaHistogramEnumeration(kSearchEngineChoiceRepromptWildcardHistogram,
                                  result);
  } else {
    base::UmaHistogramEnumeration(
        kSearchEngineChoiceRepromptSpecificCountryHistogram, result);
  }
}

bool ShouldRepromptFromFeatureParams(
    const base::Version& persisted_choice_version,
    const CountryId& profile_country_id) {
  // Check parameters from `switches::kSearchEngineChoiceTriggerRepromptParams`.
  const std::string reprompt_params =
      switches::kSearchEngineChoiceTriggerRepromptParams.Get();
  if (reprompt_params == switches::kSearchEngineChoiceNoRepromptString) {
    base::UmaHistogramEnumeration(kSearchEngineChoiceRepromptHistogram,
                                  RepromptResult::kNoReprompt);
    return false;
  }

  std::optional<base::DictValue> reprompt_params_json =
      base::JSONReader::ReadDict(reprompt_params,
                                 base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  // Not a valid JSON.
  if (!reprompt_params_json) {
    base::UmaHistogramEnumeration(kSearchEngineChoiceRepromptHistogram,
                                  RepromptResult::kInvalidDictionary);
    return false;
  }

  const base::Version& current_version = version_info::GetVersion();
  const std::string wildcard_string("*");
  // Explicit country key takes precedence over the wildcard.
  for (const std::string& key :
       {std::string(profile_country_id.CountryCode()), wildcard_string}) {
    bool is_wildcard = key == wildcard_string;
    const std::string* reprompt_version_string =
        reprompt_params_json->FindString(key);
    if (!reprompt_version_string) {
      // No version string for this country. Fallback to the wildcard.
      LogSearchRepromptKeyHistograms(RepromptResult::kNoDictionaryKey,
                                     is_wildcard);
      continue;
    }

    base::Version reprompt_version(*reprompt_version_string);
    if (!IsValidVersionFormat(reprompt_version)) {
      // The version is ill-formatted.
      LogSearchRepromptKeyHistograms(RepromptResult::kInvalidVersion,
                                     is_wildcard);
      break;
    }

    // Do not reprompt if the current version is too old, to avoid endless
    // reprompts.
    if (current_version < reprompt_version) {
      LogSearchRepromptKeyHistograms(RepromptResult::kChromeTooOld,
                                     is_wildcard);
      break;
    }

    if (persisted_choice_version >= reprompt_version) {
      // No need to reprompt, the choice is recent enough.
      LogSearchRepromptKeyHistograms(RepromptResult::kRecentChoice,
                                     is_wildcard);
      break;
    }

    // Wipe the choice to force a reprompt.
    LogSearchRepromptKeyHistograms(RepromptResult::kReprompt, is_wildcard);
    return true;
  }

  return false;
}

// Writes the histogram that tracks choice screen completion date in a specific
// format: YYYYMM (of type int).
void RecordChoiceScreenCompletionDate(
    const ChoiceCompletionMetadataStore& metadata_store,
    metrics::ProfileMetricsService& profile_metrics_service) {
  // TODO(crbug.com/519920699): Confirm whether we should also record a
  // `Search.ChoiceCompletedOnMonth.OnProfileLoad3` histogram scoped to the
  // active program.
  std::optional<base::Time> timestamp = metadata_store.GetCompletionTimestamp();
  if (!timestamp.has_value()) {
    return;
  }

  // Take year and month in local time.
  base::Time::Exploded exploded;
  timestamp->LocalExplode(&exploded);

  // For reporting purposes, we want to keep the date in the range [2022-01,
  // 2050-12]. Dates that are before 2022 are reported as `1000-01`, and dates
  // after 2050 are reported as `3000-01`.
  int year = exploded.year;
  int month = exploded.month;
  if (exploded.year < 2022) {
    year = 1000;
    month = 1;
  } else if (exploded.year > 2050) {
    year = 3000;
    month = 1;
  }

  // Expected value space is 12 samples / year.
  profile_metrics_service.UmaHistogramSparse(
      kSearchEngineChoiceCompletedOnMonthHistogram, year * 100 + month);
}

regional_capabilities::FunnelStage ToFunnelStage(
    SearchEngineChoiceScreenConditions condition) {
  switch (condition) {
    case SearchEngineChoiceScreenConditions::kEligible:
    case SearchEngineChoiceScreenConditions::kEligibleForRestore:
      return regional_capabilities::FunnelStage::kEligible;

    case SearchEngineChoiceScreenConditions::kNotInRegionalScope:
      return regional_capabilities::FunnelStage::kNotInRegionalScope;

    case SearchEngineChoiceScreenConditions::kAlreadyCompleted:
    case SearchEngineChoiceScreenConditions::kAlreadyCompletedImported:
      return regional_capabilities::FunnelStage::kAlreadyCompleted;

    // TODO(crbug.com/438717568): Do these 2 need to have a dedicated bucket?
    case SearchEngineChoiceScreenConditions::kFeatureSuppressed:
    case SearchEngineChoiceScreenConditions::kUnsupportedBrowserType:

    case SearchEngineChoiceScreenConditions::kHasCustomSearchEngine:
    case SearchEngineChoiceScreenConditions::kControlledByPolicy:
    case SearchEngineChoiceScreenConditions::kExtensionControlled:
    case SearchEngineChoiceScreenConditions::kSuppressedByOtherDialog:
    case SearchEngineChoiceScreenConditions::kBrowserWindowTooSmall:
    case SearchEngineChoiceScreenConditions::kHasDistributionCustomSearchEngine:
    case SearchEngineChoiceScreenConditions::
        kHasRemovedPrepopulatedSearchEngine:
    case SearchEngineChoiceScreenConditions::kHasNonGoogleSearchEngine:
    case SearchEngineChoiceScreenConditions::kAppStartedByExternalIntent:
    case SearchEngineChoiceScreenConditions::kAlreadyBeingShown:
    case SearchEngineChoiceScreenConditions::kUsingPersistedGuestSessionChoice:
    case SearchEngineChoiceScreenConditions::kIncompatibleCurrentLocation:
    case SearchEngineChoiceScreenConditions::kUnavailableCurrentLocation:
    case SearchEngineChoiceScreenConditions::kAccountNotEligible:
    case SearchEngineChoiceScreenConditions::kIneligibleSurface:
    case SearchEngineChoiceScreenConditions::kManaged:
    case SearchEngineChoiceScreenConditions::
        kHasNonHighlightablePrepopulatedSearchEngine:
      return regional_capabilities::FunnelStage::kNotEligible;
  }
  NOTREACHED();
}

void RecordLegacyStaticEligibilityInternal(
    search_engines::SearchEngineChoiceService::Client& client,
    metrics::ProfileMetricsService& profile_metrics_service,
    SearchEngineChoiceScreenConditions condition) {
  if (switches::
          IsInvalidateSearchEngineChoiceOnDeviceRestoreDetectionEnabled() &&
      client.IsDeviceRestoreDetectedInCurrentSession()) {
    base::UmaHistogramEnumeration(
        kChoiceScreenProfileInitConditionsPostRestoreHistogram, condition);
  }

  profile_metrics_service.UmaHistogramEnumeration(
      kSearchEngineChoiceScreenProfileInitConditionsHistogram, condition);
}

bool IsChoiceImported(const ChoiceCompletionMetadata& completion_metadata,
                      SearchEngineChoiceService::Client& client) {
  if (!switches::
          IsInvalidateSearchEngineChoiceOnDeviceRestoreDetectionEnabled()) {
    // Feature disabled, don't detect imported choices.
    return false;
  }

  // A choice made before the device restore was imported from the previous
  // device.
  return client.DoesChoicePredateDeviceRestore(completion_metadata);
}

bool ManagementStatusEligibleForChoiceScreen(
    const regional_capabilities::ChoiceScreenEligibilityConfig& config,
    policy::ManagementService& platform_management_service) {
  if (!base::FeatureList::IsEnabled(
          switches::kChoiceScreenEligibilityCheckManagementStatus)) {
    return true;
  }

  if (config.managed_users_can_be_eligible) {
    return true;
  }

  return !platform_management_service.IsManaged();
}

// Checks account properties against the eligibility config to determine if the
// account can make a choice.
bool AccountCanMakeChoiceScreenChoice(
    const regional_capabilities::ChoiceScreenEligibilityConfig& config,
    const signin::IdentityManager& identity_manager) {
  if (!base::FeatureList::IsEnabled(
          switches::kChoiceScreenEligibilityCheckAccountCapabilities)) {
    return true;
  }

#if BUILDFLAG(CHOICE_SCREEN_IN_CHROME)
  if (config.managed_users_can_be_eligible) {
    return true;
  }

  const auto core_account_info =
      identity_manager.GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  const AccountInfo account_info =
      identity_manager.FindExtendedAccountInfo(core_account_info);

  // Treat accounts with signin::Tribool::kUnknown (this covers signed-out
  // users, and signed-in users where the capability is not known yet) as able
  // to make a choice.
  return account_info.GetAccountCapabilities()
             .can_make_chrome_search_engine_choice_screen_choice() !=
         signin::Tribool::kFalse;
#else
  // TODO(crbug.com/444651029): Refactor this class and the tests to not build
  // on Android.
  CHECK_IS_TEST();
  return true;
#endif  // BUILDFLAG(CHOICE_SCREEN_IN_CHROME)
}

// Returns the index of the engine to highlight within `presented_engines`, if
// this is requested by the client and program configs.
//
// - `eligibility_config` indicates whether highlighting the
// current default is requested.
// - `presented_engines` are the entries that will be shown on the
// choice screen. The returned value will be a pointer to one of these.
// - `default_search_provider` is the current default search engine, if
// available.
//
// Returns `std::nullopt` if highlighting is not needed or if the current
// default is not found in the presented engines.
std::optional<int> MaybeGetCurrentDefaultToHighlight(
    const std::optional<regional_capabilities::ChoiceScreenEligibilityConfig>&
        eligibility_config,
    TemplateURLPrepopulateData::PrepopulatedEngineSpan presented_engines,
    const TemplateURL* default_search_provider) {
  if (!base::FeatureList::IsEnabled(
          switches::kCurrentDseHighlightOnChoiceScreenSupport)) {
    return std::nullopt;
  }

  if (!eligibility_config.has_value() ||
      !eligibility_config->highlight_current_default) {
    return std::nullopt;
  }

  if (!default_search_provider) {
    return std::nullopt;
  }

  for (size_t i = 0; i < presented_engines.size(); ++i) {
    if (presented_engines[i]->id == default_search_provider->prepopulate_id()) {
      return i;
    }
  }

  // TODO(crbug.com/484980000): Handle the case where the current default is not
  // in this region's choice screen list.
  return std::nullopt;
}

bool MaybeRecordChoiceScreenDisplayStateInternal(
    regional_capabilities::RegionalCapabilitiesService&
        regional_capabilities_service,
    const ChoiceScreenDisplayState& display_state,
    bool is_from_cached_state,
    metrics::ProfileMetricsService& profile_metrics_service) {
  if (display_state.selected_engine_index.has_value()) {
    if (!is_from_cached_state) {
      // Recorded at the choice moment as it's not part of the display state
      // that gets restricted in case of country mismatch. So don't record it
      // from the cache.
      RecordChoiceScreenSelectedIndex(
          display_state.selected_engine_index.value());
    }
  }

  if (!regional_capabilities_service.CanRecordDisplayStateForCountry(
          display_state.country_id)) {
    return false;
  }

  RecordChoiceScreenPositions(display_state.search_engines,
                              profile_metrics_service);
  return true;
}

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(PendingDisplayStateStatus)
enum class PendingDisplayStateStatus {
  kParseError = 0,
  kTimedOut = 1,
  kUploaded = 2,
  kStayPending = 3,
  kProgramMismatch = 4,
  kMaxValue = kProgramMismatch,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/search/enums.xml:PendingChoiceScreenDisplayStateStatus)

PendingDisplayStateStatus ProcessPendingChoiceScreenDisplayStateInternal(
    regional_capabilities::RegionalCapabilitiesService&
        regional_capabilities_service,
    const PrefService& profile_prefs,
    const ChoiceCompletionMetadataStore& metadata_store,
    metrics::ProfileMetricsService& profile_metrics_service) {
  const base::DictValue& dict = profile_prefs.GetDict(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState);
  std::optional<ChoiceScreenDisplayState> display_state =
      ChoiceScreenDisplayState::FromDict(dict);
  if (!display_state.has_value()) {
    return PendingDisplayStateStatus::kParseError;
  }

  // Check if the obtained display state is still valid.
  std::optional<base::Time> choice_completion_time =
      metadata_store.GetCompletionTimestamp();
  constexpr base::TimeDelta kDisplayStateMaxPendingDuration = base::Days(7);
  base::TimeDelta pending_duration =
      base::Time::Now() - choice_completion_time.value_or(base::Time::Min());
  if (pending_duration > kDisplayStateMaxPendingDuration) {
    return PendingDisplayStateStatus::kTimedOut;
  }

  return MaybeRecordChoiceScreenDisplayStateInternal(
             regional_capabilities_service, *display_state,
             /* is_from_cached_state= */ true, profile_metrics_service)
             ? PendingDisplayStateStatus::kUploaded
             : PendingDisplayStateStatus::kStayPending;
}

}  // namespace

// -- SearchEngineChoiceService::Client ---------------------------------------

SearchEngineChoiceService::Client::~Client() = default;

// static
CountryId SearchEngineChoiceService::Client::GetVariationsLatestCountry(
    variations::VariationsService* variations_service) {
#if BUILDFLAG(IS_FUCHSIA)
  // We can't add a dependency from Fuchsia to
  // `//components/variations/service`.
  return CountryId();
#else
  return variations_service ? CountryId(base::ToUpperASCII(
                                  variations_service->GetLatestCountry()))
                            : CountryId();
#endif
}

// -- SearchEngineChoiceService -----------------------------------------------

SearchEngineChoiceService::SearchEngineChoiceService(
    std::unique_ptr<Client> client,
    PrefService& profile_prefs,
    PrefService* local_state,
    regional_capabilities::RegionalCapabilitiesService& regional_capabilities,
    TemplateURLPrepopulateData::Resolver& prepopulate_data_resolver,
    signin::IdentityManager& identity_manager,
    policy::ManagementService& platform_management_service,
    metrics::ProfileMetricsService& profile_metrics_service)
    : client_(std::move(client)),
      profile_prefs_(profile_prefs),
      completion_metadata_store_(profile_prefs),
      local_state_(local_state),
      regional_capabilities_service_(regional_capabilities),
      prepopulate_data_resolver_(prepopulate_data_resolver),
      identity_manager_(identity_manager),
      platform_management_service_(platform_management_service),
      profile_metrics_service_(profile_metrics_service) {}

SearchEngineChoiceService::~SearchEngineChoiceService() = default;

void SearchEngineChoiceService::Init() {
  ProcessPendingChoiceScreenDisplayState();
  if (std::optional<SearchEngineChoiceWipeReason> maybe_wipe_reason =
          CheckPrefsForWipeReason();
      maybe_wipe_reason.has_value()) {
    WipeSearchEngineChoicePrefs(*profile_prefs_, maybe_wipe_reason.value());
  }

  RecordChoiceScreenCompletionDate(completion_metadata_store_,
                                   *profile_metrics_service_);
}

SearchEngineChoiceScreenConditions
SearchEngineChoiceService::GetStaticChoiceScreenConditions(
    const policy::PolicyService& policy_service,
    const TemplateURLService& template_url_service) const {
#if !BUILDFLAG(CHOICE_SCREEN_IN_CHROME)
  return SearchEngineChoiceScreenConditions::kUnsupportedBrowserType;
#else
  base::CommandLine* const command_line =
      base::CommandLine::ForCurrentProcess();
  // A command line argument with the option for disabling the choice screen for
  // testing and automation environments.
  if (command_line->HasSwitch(switches::kDisableSearchEngineChoiceScreen)) {
    return SearchEngineChoiceScreenConditions::kFeatureSuppressed;
  }

  if (!regional_capabilities_service_->IsInSearchEngineChoiceScreenRegion()) {
    return SearchEngineChoiceScreenConditions::kNotInRegionalScope;
  }

  ChoiceStatus status = EvaluateSearchProviderChoice(template_url_service);
  if (status == ChoiceStatus::kValid) {
    return SearchEngineChoiceScreenConditions::kAlreadyCompleted;
  }
  if (status == ChoiceStatus::kValidAndImported) {
    return SearchEngineChoiceScreenConditions::kAlreadyCompletedImported;
  }

  if (status == ChoiceStatus::kManaged) {
    return SearchEngineChoiceScreenConditions::kManaged;
  }

  if (!IsSearchEngineChoiceScreenAllowedByPolicy(policy_service) ||
      status == ChoiceStatus::kCurrentIsSetByPolicy) {
    return SearchEngineChoiceScreenConditions::kControlledByPolicy;
  }

  if (regional_capabilities_service_
          ->IsChoiceScreenCompatibleWithCurrentLocation() ==
      LocationCompatibility::kIncompatible) {
    // Only check for `kIncompatible` here, do not flag `kLocationUnknown`. The
    // latter will be handled as part of Dynamic checks, which may respond
    // differently according to the calling context.
    return SearchEngineChoiceScreenConditions::kIncompatibleCurrentLocation;
  }

  if (status == ChoiceStatus::kAccountNotEligible) {
    return SearchEngineChoiceScreenConditions::kAccountNotEligible;
  }

  if (status == ChoiceStatus::kFromRestoredDevice) {
    return SearchEngineChoiceScreenConditions::kEligibleForRestore;
  }

  if (status == ChoiceStatus::kNotMade) {
    return SearchEngineChoiceScreenConditions::kEligible;
  }

  // Continue as `kEligible`, other statuses will be re-checked at triggering
  // time.
  // TODO(crbug.com/437857100): To be revisited to consider whether the list of
  // status checked here should be expanded.
  base::UmaHistogramEnumeration(
      "Search.ChoiceDebug.UnhandledChoiceStatusAtLoadTime", status);
  return SearchEngineChoiceScreenConditions::kEligible;
#endif
}

SearchEngineChoiceScreenConditions
SearchEngineChoiceService::GetDynamicChoiceScreenConditions(
    const TemplateURLService& template_url_service,
    DynamicConditionsCheckContext context) const {
#if !BUILDFLAG(CHOICE_SCREEN_IN_CHROME)
  return SearchEngineChoiceScreenConditions::kUnsupportedBrowserType;
#else

  switch (regional_capabilities_service_
              ->IsChoiceScreenCompatibleWithCurrentLocation()) {
    case LocationCompatibility::kIncompatible:
      return SearchEngineChoiceScreenConditions::kIncompatibleCurrentLocation;
    case LocationCompatibility::kLocationUnknown:
      if (!context.allow_unknown_current_location) {
        return SearchEngineChoiceScreenConditions::kUnavailableCurrentLocation;
      }
      break;
    case LocationCompatibility::kCompatible:
      break;
  }

  switch (EvaluateSearchProviderChoice(template_url_service)) {
    case ChoiceStatus::kValid:
      return SearchEngineChoiceScreenConditions::kAlreadyCompleted;
    case ChoiceStatus::kValidAndImported:
      return SearchEngineChoiceScreenConditions::kAlreadyCompletedImported;
    case ChoiceStatus::kDefaultSearchDisabled:
    case ChoiceStatus::kCurrentIsSetByPolicy:
      // It is possible that between the static checks at service creation
      // (around the time the profile was loaded) and the moment a compatible
      // URL is loaded to show the search engine choice dialog, some new
      // policies come in and take control of the default search provider. If we
      // proceeded here, the choice screen could be shown and we might attempt
      // to set a DSE based on the user selection, but that would be ignored.
      return SearchEngineChoiceScreenConditions::kControlledByPolicy;
    case ChoiceStatus::kCurrentIsSetByExtension:
      return SearchEngineChoiceScreenConditions::kExtensionControlled;
    case ChoiceStatus::kCurrentIsDistributionCustom:
      return SearchEngineChoiceScreenConditions::
          kHasDistributionCustomSearchEngine;
    case ChoiceStatus::kCurrentIsUnknownPrepopulated:
      return SearchEngineChoiceScreenConditions::
          kHasRemovedPrepopulatedSearchEngine;
    case ChoiceStatus::kCurrentCannotBeHighlighted:
#if BUILDFLAG(IS_IOS)
      if (switches::IsSearchEngineChoiceScreenSnackbarEnabled()) {
        return SearchEngineChoiceScreenConditions::kEligible;
      }
#endif
      return SearchEngineChoiceScreenConditions::
          kHasNonHighlightablePrepopulatedSearchEngine;
    case ChoiceStatus::kCurrentIsNotPrepopulated:
      return SearchEngineChoiceScreenConditions::kHasCustomSearchEngine;
    case ChoiceStatus::kCurrentIsNonGooglePrepopulated:
      return SearchEngineChoiceScreenConditions::kHasNonGoogleSearchEngine;
    case ChoiceStatus::kNotMade:
      return SearchEngineChoiceScreenConditions::kEligible;
    case ChoiceStatus::kFromRestoredDevice:
      return SearchEngineChoiceScreenConditions::kEligibleForRestore;
    case ChoiceStatus::kAccountNotEligible:
      return SearchEngineChoiceScreenConditions::kAccountNotEligible;
    case ChoiceStatus::kManaged:
      return SearchEngineChoiceScreenConditions::kManaged;
  }
  NOTREACHED();
#endif
}

void SearchEngineChoiceService::RecordProfileLoadEligibility(
    SearchEngineChoiceScreenConditions condition) {
#if !BUILDFLAG(IS_IOS)
  // On iOS, this function is called directly.
  RecordLegacyStaticEligibilityInternal(*client_.get(),
                                        *profile_metrics_service_, condition);
#endif  // !BUILDFLAG(IS_IOS)

  regional_capabilities::RecordEligibilityFunnelStageDetails(
      condition, *profile_metrics_service_);
  if (!regional_capabilities::IsEligible(condition)) {
    // Being eligible at profile load is not a conclusive funnel state. We don't
    // record it here, we instead rely on trigger-time eligibility, which is
    // expected to be recorded shortly after, to record a funnel stage.
    regional_capabilities::RecordFunnelStage(ToFunnelStage(condition),
                                             *profile_metrics_service_);
  }

  CHECK(!recorded_profile_load_choice_screen_eligibility_.has_value());
  recorded_profile_load_choice_screen_eligibility_ = condition;
}

#if BUILDFLAG(IS_IOS)
void SearchEngineChoiceService::RecordLegacyStaticEligibility(
    SearchEngineChoiceScreenConditions condition) {
  RecordLegacyStaticEligibilityInternal(*client_.get(),
                                        *profile_metrics_service_, condition);
}

bool SearchEngineChoiceService::IsSurfaceEligible(
    bool is_first_run_experience_surface) const {
  if (!regional_capabilities_service_->GetChoiceScreenEligibilityConfig()
           .has_value()) {
    return false;
  }

  // Either the surface is FRE so the choice screen should be presented anyway,
  // or the restriction to FRE is not requested.
  return is_first_run_experience_surface ||
         !regional_capabilities_service_->GetChoiceScreenEligibilityConfig()
              ->restrict_surfaces_to_fre_only;
}
#endif  // BUILDFLAG(IS_IOS)

void SearchEngineChoiceService::RecordTriggeringEligibility(
    SearchEngineChoiceScreenConditions condition) {
  if (switches::
          IsInvalidateSearchEngineChoiceOnDeviceRestoreDetectionEnabled() &&
      client_->IsDeviceRestoreDetectedInCurrentSession()) {
    base::UmaHistogramEnumeration(
        kChoiceScreenNavigationConditionsPostRestoreHistogram, condition);
  }

  profile_metrics_service_->UmaHistogramEnumeration(
      kSearchEngineChoiceScreenNavigationConditionsHistogram, condition);

  regional_capabilities::RecordTriggeringFunnelStageDetails(
      condition, *profile_metrics_service_);
  regional_capabilities::RecordFunnelStage(ToFunnelStage(condition),
                                           *profile_metrics_service_);
}

void SearchEngineChoiceService::RecordChoiceScreenEvent(
    SearchEngineChoiceScreenEvents event) {
  if (switches::
          IsInvalidateSearchEngineChoiceOnDeviceRestoreDetectionEnabled() &&
      client_->IsDeviceRestoreDetectedInCurrentSession()) {
    base::UmaHistogramEnumeration(kChoiceScreenEventsPostRestoreHistogram,
                                  event);
  }

  profile_metrics_service_->UmaHistogramEnumeration(
      kSearchEngineChoiceScreenEventsHistogram, event);

  if (event == SearchEngineChoiceScreenEvents::kChoiceScreenWasDisplayed ||
      event == SearchEngineChoiceScreenEvents::kFreChoiceScreenWasDisplayed ||
      event == SearchEngineChoiceScreenEvents::
                   kProfileCreationChoiceScreenWasDisplayed) {
    base::RecordAction(
        base::UserMetricsAction("SearchEngineChoiceScreenShown"));
  }
}

std::unique_ptr<search_engines::ChoiceScreenData>
SearchEngineChoiceService::GetChoiceScreenData(
    const SearchTermsData& search_terms_data,
    const TemplateURL* default_search_provider) {
  CHECK(regional_capabilities_service_->IsInSearchEngineChoiceScreenRegion());
  // We call `GetPrepopulatedEngines` instead of
  // `GetSearchProvidersUsingLoadedEngines` because the latter will return the
  // list of search engines that might have been modified by the user (by
  // changing the engine's keyword in settings for example).
  // Changing this will cause issues in the icon generation behavior that's
  // handled by `generate_search_engine_icons.py`.
  TemplateURLPrepopulateData::PrepopulatedEngineVector engines =
      prepopulate_data_resolver_->GetPrepopulatedEngines();

  std::optional<int> engine_index_to_highlight =
      MaybeGetCurrentDefaultToHighlight(
          regional_capabilities_service_->GetChoiceScreenEligibilityConfig(),
          engines, default_search_provider);
  base::UmaHistogramBoolean(
      "RegionalCapabilities.Debug.DefaultHighlightingResult",
      engine_index_to_highlight.has_value());

  TemplateURLService::OwnedTemplateURLVector owned_template_urls;
  for (const TemplateURLPrepopulateData::PrepopulatedEngine* engine : engines) {
    owned_template_urls.push_back(std::make_unique<TemplateURL>(
        *TemplateURLDataFromPrepopulatedEngine(*engine)));
  }
  TemplateURL* current_default_to_highlight =
      engine_index_to_highlight.has_value()
          ? owned_template_urls[*engine_index_to_highlight].get()
          : nullptr;

  return std::make_unique<search_engines::ChoiceScreenData>(
      std::move(owned_template_urls), current_default_to_highlight,
      regional_capabilities_service_->GetCountryId().GetRestricted(
          regional_capabilities::CountryAccessKey(
              regional_capabilities::CountryAccessReason::
                  kSearchEngineChoiceServiceCacheChoiceScreenData)),
      search_terms_data);
}

void SearchEngineChoiceService::RecordChoiceMade(
    ChoiceMadeLocation choice_location,
    TemplateURLService* template_url_service) {
  CHECK_NE(choice_location, ChoiceMadeLocation::kOther);

  profile_metrics_service_->UmaHistogramEnumeration(
      kSearchEngineChoiceMadeLocationHistogram, choice_location);

  const std::optional<regional_capabilities::ChoiceScreenEligibilityConfig>&
      eligibility_config =
          regional_capabilities_service_->GetChoiceScreenEligibilityConfig();
  const bool is_in_choice_screen_region = eligibility_config.has_value();

  // TODO(https://crbug.com/435638443): Add regression test to check that
  // choices made after restore detection are properly recorded.
  const bool remember_other_regions = base::FeatureList::IsEnabled(
      switches::kRememberChoiceCompletionsInOtherRegions);
  bool should_keep_existing_choice_record = false;
  bool is_renewing_imported_choice = false;
  if (remember_other_regions) {
    if (!is_in_choice_screen_region) {
      return;
    }

    if (ChoiceCompletionMetadataOrError active_completion =
            completion_metadata_store_.GetMetadataForActiveProgram(
                *regional_capabilities_service_);
        active_completion.has_value()) {
      ChoiceRenewalReasons renewal_reasons =
          GetChoiceRenewalReasons(*eligibility_config, *active_completion);
      if (renewal_reasons.empty()) {
        should_keep_existing_choice_record = true;
      } else if (renewal_reasons.Has(ChoiceRenewalReason::kOutdated)) {
        is_renewing_imported_choice = true;
      }
    }
  } else if (ChoiceCompletionMetadataOrError completion_metadata =
                 completion_metadata_store_.GetLatestMetadata();
             completion_metadata.has_value()) {
    std::optional<SearchEngineChoiceWipeReason> record_wipe_reason =
        std::nullopt;
    // Match `GetChoiceRenewalReasons()`: don't renew imported choices when the
    // active program preserves them (e.g. Taiyaki).
    const bool should_preserve_imported_choice =
        eligibility_config.has_value() &&
        eligibility_config->should_preserve_imported_choice;
    // TODO(crbug.com/596904689): Review how imported choices are handled once
    // multiple completion records can be persisted across programs.
    if (!should_preserve_imported_choice &&
        IsChoiceImported(*completion_metadata, CHECK_DEREF(client_.get()))) {
      // Clear sentinel data associated with the previous choice being renewed.
      record_wipe_reason =
          SearchEngineChoiceWipeReason::kChoiceRemadeAfterImport;
    } else if (regional_capabilities_service_->GetSerializedActiveProgram() !=
                   completion_metadata->serialized_program &&
               // Don't wipe pre-existing choices outside of choice program
               // regions.
               is_in_choice_screen_region) {
      record_wipe_reason = SearchEngineChoiceWipeReason::kProgramChanged;
    }

    if (record_wipe_reason.has_value()) {
      WipeSearchEngineChoicePrefs(*profile_prefs_, *record_wipe_reason);
    } else {
      should_keep_existing_choice_record = true;
    }
  }

  if (should_keep_existing_choice_record) {
    // There is an existing record AND we should keep it. In this case, being
    // called from a choice screen is not expected.
    CHECK_NE(choice_location, ChoiceMadeLocation::kChoiceScreen,
             base::NotFatalUntil::M165);
    return;
  }

  if (!is_in_choice_screen_region) {
    return;
  }

  if ((choice_location == ChoiceMadeLocation::kSearchSettings ||
       choice_location == ChoiceMadeLocation::kSearchEngineSettings ||
       choice_location == ChoiceMadeLocation::kSearchSettingsMoreEngines) &&
      !regional_capabilities_service_
           ->ShouldRecordSearchEngineChoicesMadeFromSettings()) {
    regional_capabilities::RecordProgramSpecificExclusion(
        regional_capabilities::ProgramSpecificExclusion::
            kNotRecordingChoiceFromSettings);
    return;
  }

  if (remember_other_regions) {
    if (is_renewing_imported_choice) {
      base::UmaHistogramEnumeration(
          kSearchEngineChoiceWipeReasonHistogram,
          SearchEngineChoiceWipeReason::kChoiceRemadeAfterImport);
    }
    ClearSearchEngineChoiceTransientPrefs(*profile_prefs_);
  }

  RecordChoiceScreenDefaultSearchProviderType(
      GetDefaultSearchEngineType(CHECK_DEREF(template_url_service)),
      choice_location, profile_metrics_service_.get());
  completion_metadata_store_.SetMetadata(
      search_engines::CreateChoiceCompletionMetadataForCurrentState(
          *regional_capabilities_service_));
}

void SearchEngineChoiceService::MaybeRecordChoiceScreenDisplayState(
    const ChoiceScreenDisplayState& display_state) {
  if (!regional_capabilities_service_
           ->IsInCurrentSearchEngineChoiceScreenRegion(
               display_state.country_id)) {
    // The current choice screen declaring that it's for a different
    // country / region than the current one is not expected to happen.
    // Tests or command line can force this, but we want to avoid polluting the
    // histograms with unwanted country data or unnecessary crashes, so no-op.
    return;
  }

  // This block monitors the prevalence of some hard to reproduce case where
  // this method is called more than once per profile session with
  // `is_from_cached_state == true`, which seems to indicate a choice being made
  // more than once per profile during the same session. If this had been
  // actually triggered by a user flow, it could imply that they had to complete
  // the choice screen more than once, which is bad UX.
  // See crbug.com/390272573 for context and past debugging attempts.
  if (!has_recorded_display_state_) {
    if (profile_prefs_->HasPrefPath(
            prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState)) {
      const base::DictValue& dict = profile_prefs_->GetDict(
          prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState);
      std::optional<ChoiceScreenDisplayState> pending_display_state =
          ChoiceScreenDisplayState::FromDict(dict);

      if (pending_display_state.has_value() &&
          regional_capabilities_service_
              ->IsInCurrentSearchEngineChoiceScreenRegion(
                  pending_display_state->country_id)) {
        // TODO(crbug.com/513536289): Consider comparing the active programs
        // instead. It would require to start putting it in the display state
        // cache. If programs are compatible, we should NOT have reached this
        // state. Re-entry for the same program is a bug. See
        // crbug.com/390272573.
        NOTREACHED(base::NotFatalUntil::M165);
      }

      // If we are recording a new display state because we changed programs,
      // we should wipe any pending one from that previous session & program.
      profile_prefs_->ClearPref(
          prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState);

      // TODO(crbug.com/515743795): Check whether this also ends up being
      // unreachable, using the histogram below.
      base::UmaHistogramEnumeration(
          "Search.ChoicePrefsCheck.PendingChoiceScreenDisplayStateStatus",
          PendingDisplayStateStatus::kProgramMismatch);
    }
    has_recorded_display_state_ = true;
  } else {
    // Re-entry, we just record a histogram and let the code otherwise
    // proceed.
    base::UmaHistogramBoolean(
        "Search.ChoiceDebug.UnexpectedRecordDisplayStateReentryHasCompletion",
        completion_metadata_store_
            .GetMetadataForActiveProgram(*regional_capabilities_service_)
            .has_value());
  }

  bool record_rejected = !MaybeRecordChoiceScreenDisplayStateInternal(
      *regional_capabilities_service_, display_state,
      /* is_from_cached_state= */ false, *profile_metrics_service_);
  RecordChoiceScreenPositionsCountryMismatch(record_rejected);
  if (record_rejected) {
    // Recording was rejected, persist the data so we can attempt to send it
    // later.
    profile_prefs_->SetDict(
        prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState,
        display_state.ToDict());
  }
}

std::optional<SearchEngineChoiceWipeReason>
SearchEngineChoiceService::CheckPrefsForWipeReason() {
  ChoiceCompletionMetadataSetOrError all_completions =
      completion_metadata_store_.GetAllMetadata();
  if (!all_completions.has_value()) {
    switch (all_completions.error()) {
      case ChoiceCompletionMetadata::ParseError::kAbsent:
        // No choice has been made at all, so there is nothing to reset.
        return std::nullopt;
      case ChoiceCompletionMetadata::ParseError::kMissingVersion:
        return SearchEngineChoiceWipeReason::kMissingMetadataVersion;
      case ChoiceCompletionMetadata::ParseError::kInvalidVersion:
        return SearchEngineChoiceWipeReason::kInvalidMetadataVersion;
      case ChoiceCompletionMetadata::ParseError::kMissingTimestamp:
      case ChoiceCompletionMetadata::ParseError::kNullTimestamp:
      case ChoiceCompletionMetadata::ParseError::kInvalidProgram:
        return SearchEngineChoiceWipeReason::kInvalidMetadata;
    }
  }

  if (!profile_prefs_->HasPrefPath(
          DefaultSearchManager::kDefaultSearchProviderDataPrefName)) {
    // The presence of choice metadata implies that a DSE choice was made, so we
    // also expect a DSE to be set in prefs. Some flows, like pref tampering
    // detection, can cause the DSE pref to be cleared. When this happens, wipe
    // the choice metadata as well to trigger a new choice prompt.
    return SearchEngineChoiceWipeReason::kMissingDefaultSearchEngine;
  }

  // Allow re-triggering the choice screen for testing the screen itself.
  // This flag is deliberately only clearing the prefs instead of more
  // forcefully triggering the screen because this allows to more easily test
  // the flows without risking to put the choice screens in some unstable state.
  // The other conditions (e.g. country, policies, etc) are rather easy to
  // change if we want to re-enable the triggering.
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
  if (command_line->HasSwitch(switches::kForceSearchEngineChoiceScreen)) {
    return SearchEngineChoiceWipeReason::kCommandLineFlag;
  }

  // TODO(crbug.com/593409565): Once one record is persisted per program,
  // decide whether a reprompt should only clear the active program's record.
  if (ChoiceCompletionMetadataOrError active_metadata =
          completion_metadata_store_.GetMetadataForActiveProgram(
              *regional_capabilities_service_);
      active_metadata.has_value() &&
      ShouldRepromptFromFeatureParams(
          active_metadata->version,
          regional_capabilities_service_->GetCountryId().GetRestricted(
              regional_capabilities::CountryAccessKey(
                  regional_capabilities::CountryAccessReason::
                      kSearchEngineChoiceServiceReprompting)))) {
    return SearchEngineChoiceWipeReason::kFinchBasedReprompt;
  }
  return std::nullopt;
}

void SearchEngineChoiceService::ProcessPendingChoiceScreenDisplayState() {
  if (!profile_prefs_->HasPrefPath(
          prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState)) {
    return;
  }

  if (!local_state_) {
    // `g_browser_process->local_state()` is null in unit tests unless properly
    // set up.
    CHECK_IS_TEST();
  } else if (!SearchEngineChoiceMetricsServiceAccessor::
                 IsMetricsReportingEnabled(local_state_)) {
    // The display state should not be cached when UMA is disabled.

    profile_prefs_->ClearPref(
        prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState);
    return;
  }

  PendingDisplayStateStatus status =
      ProcessPendingChoiceScreenDisplayStateInternal(
          *regional_capabilities_service_, *profile_prefs_,
          completion_metadata_store_, *profile_metrics_service_);
  base::UmaHistogramEnumeration(
      "Search.ChoicePrefsCheck.PendingChoiceScreenDisplayStateStatus", status);

  switch (status) {
    case PendingDisplayStateStatus::kParseError:
    case PendingDisplayStateStatus::kTimedOut:
    case PendingDisplayStateStatus::kUploaded:
      profile_prefs_->ClearPref(
          prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState);
      return;
    case PendingDisplayStateStatus::kStayPending:
      // Do nothing. Processing will be attempted again next time.
      return;
    case PendingDisplayStateStatus::kProgramMismatch:
      NOTREACHED();  // No expected to be returned here.
  }
  NOTREACHED();
}

SearchEngineChoiceService::ChoiceRenewalReasons
SearchEngineChoiceService::GetChoiceRenewalReasons(
    const regional_capabilities::ChoiceScreenEligibilityConfig&
        eligibility_config,
    const ChoiceCompletionMetadata& completion_metadata) const {
  // TODO(crbug.com/515743795): Refactor implementation to ensure consistency
  // with `RecordChoiceMade`, as it has a similar logic to decide whether to
  // overwrite previous choices.

  ChoiceRenewalReasons reasons;

  if (!eligibility_config.should_preserve_imported_choice &&
      IsChoiceImported(completion_metadata, CHECK_DEREF(client_.get()))) {
    reasons.Put(ChoiceRenewalReason::kOutdated);
  }

  if (regional_capabilities_service_->GetSerializedActiveProgram() !=
      completion_metadata.serialized_program) {
    reasons.Put(ChoiceRenewalReason::kIncompatibleProgram);
  }

  return reasons;
}

SearchEngineChoiceService::ChoiceStatus
SearchEngineChoiceService::EvaluateSearchProviderChoice(
    const TemplateURLService& template_url_service) const {
  const regional_capabilities::ChoiceScreenEligibilityConfig&
      eligibility_config =
          regional_capabilities_service_->GetChoiceScreenEligibilityConfig()
              .value();

  // Note: The order of the stages below is mentioned in the
  // `ChoiceScreenEligibilityConfig` struct documentation. Please try to keep
  // the doc there in sync when making changes.

  // -- Stage 1: Is a choice already made, and if yes, do we need to renew it?

  ChoiceRenewalReasons renewal_reasons;
  if (ChoiceCompletionMetadataOrError completion_metadata =
          completion_metadata_store_.GetMetadataForActiveProgram(
              *regional_capabilities_service_);
      completion_metadata.has_value()) {
    renewal_reasons =
        GetChoiceRenewalReasons(eligibility_config, *completion_metadata);
    if (renewal_reasons.empty()) {
      // The choice is not outdated and is also not made on an incompatible
      // program, so it's still valid.
      if (IsChoiceImported(*completion_metadata, CHECK_DEREF(client_.get()))) {
        return ChoiceStatus::kValidAndImported;
      }
      return ChoiceStatus::kValid;
    }
  } else if (completion_metadata.error() ==
             ChoiceCompletionMetadata::ParseError::kAbsent) {
    // No completion exists for the active program. Collect renewal reasons from
    // any other programs' stored completions so restore detection (`kOutdated`)
    // and the cross-program exclusion metric below still apply.
    if (ChoiceCompletionMetadataSetOrError all_completions =
            completion_metadata_store_.GetAllMetadata();
        all_completions.has_value()) {
      for (const ChoiceCompletionMetadata& metadata : *all_completions) {
        renewal_reasons.PutAll(
            GetChoiceRenewalReasons(eligibility_config, metadata));
      }
    }
  }

  // -- Stage 2: Is something already controlling the default search provider?

  const TemplateURL* default_search_provider =
      template_url_service.GetDefaultSearchProvider();
  if (!default_search_provider) {
    return ChoiceStatus::kDefaultSearchDisabled;
  }

  if (default_search_provider->CreatedByDefaultSearchProviderPolicy()) {
    return ChoiceStatus::kCurrentIsSetByPolicy;
  }

  if (template_url_service.IsExtensionControlledDefaultSearch()) {
    return ChoiceStatus::kCurrentIsSetByExtension;
  }

  if (default_search_provider->prepopulate_id() >
      TemplateURLPrepopulateData::kMaxPrepopulatedEngineID) {
    // Don't show a choice screen when the user has a distribution custom
    // search engine as default (they have prepopulate ID > 1000).
    // TODO(crbug.com/324880292): Revisit how those are handled.
    return ChoiceStatus::kCurrentIsDistributionCustom;
  }

  // -- Stage 3: Optional program-controlled DSP checks

  // 3.1: Check eligibility based on management status.
  if (!ManagementStatusEligibleForChoiceScreen(eligibility_config,
                                               *platform_management_service_)) {
    return ChoiceStatus::kManaged;
  }

  // 3.2: Check eligibility based on account type.
  if (!AccountCanMakeChoiceScreenChoice(eligibility_config,
                                        *identity_manager_)) {
    return ChoiceStatus::kAccountNotEligible;
  }

  // 3.3: Is it a non-prepopulated entry, that had to be explicitly user-added?

  if (eligibility_config.should_preserve_non_prepopulated_dse) {
    if (!template_url_service.IsPrepopulatedOrDefaultProviderByPolicy(
            default_search_provider)) {
      return ChoiceStatus::kCurrentIsNotPrepopulated;
    }

    if (prepopulate_data_resolver_->GetEngineFromFullList(
            default_search_provider->prepopulate_id()) == nullptr) {
      // The current default search engine was at some point part of the
      // prepopulated data (it has a "normal"-looking ID), but it has since been
      // removed.
      return ChoiceStatus::kCurrentIsUnknownPrepopulated;
    }
  }

  // Note: as of M146, the precedence between the checks below is not very
  // important as there are no program settings requiring multiple of these to
  // be active at the same time. They may need to be reogranized in the future.

  // 3.4: Is the current DSP highlight-able?
  if (eligibility_config.highlight_current_default) {
    if (base::FeatureList::IsEnabled(
            switches::kCurrentDseHighlightOnChoiceScreenSupport) &&
        !MaybeGetCurrentDefaultToHighlight(
             eligibility_config,
             prepopulate_data_resolver_->GetPrepopulatedEngines(),
             default_search_provider)
             .has_value()) {
      return ChoiceStatus::kCurrentCannotBeHighlighted;
    }
  }

  // 3.5: Was the choice made on a different device?

  if (renewal_reasons.Has(ChoiceRenewalReason::kOutdated)) {
    return ChoiceStatus::kFromRestoredDevice;
  }

  // 3.6: Is the current DSP non-Google?

  if (eligibility_config.should_preserve_non_google_dse) {
    if (default_search_provider->GetEngineType(
            template_url_service.search_terms_data()) != SEARCH_ENGINE_GOOGLE) {
      return ChoiceStatus::kCurrentIsNonGooglePrepopulated;
    }
  }

  if (renewal_reasons.Has(ChoiceRenewalReason::kIncompatibleProgram)) {
    regional_capabilities::RecordProgramSpecificExclusion(
        regional_capabilities::ProgramSpecificExclusion::
            kNotPreservingChoiceFromOtherProgram);
  }

  // We don't have a good way for now to distinguish explicit Google selections
  // from the settings, so we consider Google DSP as "user didn't choose and
  // still has the factory default".
  return ChoiceStatus::kNotMade;  // Potentially eligible for choice screens
}

void SearchEngineChoiceService::ResetState() {
  has_recorded_display_state_ = false;
}

// static
void SearchEngineChoiceService::RegisterLocalStatePrefs(
    PrefRegistrySimple* registry) {
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  registry->RegisterInt64Pref(
      prefs::kDefaultSearchProviderGuestModePrepopulatedId, 0);
#endif
}

// static
void SearchEngineChoiceService::RegisterProfilePrefs(
    user_prefs::PrefRegistrySyncable* registry) {
  ChoiceCompletionMetadataStore::RegisterProfilePrefs(registry);
  registry->RegisterDictionaryPref(
      prefs::kDefaultSearchProviderPendingChoiceScreenDisplayState);

#if BUILDFLAG(IS_IOS)
  registry->RegisterIntegerPref(
      prefs::kDefaultSearchProviderChoiceScreenSkippedCount, 0);
#endif
}

SearchEngineChoiceService::Client&
SearchEngineChoiceService::GetClientForTesting() {
  CHECK_IS_TEST();
  return *client_.get();
}

SearchEngineChoiceService::ChoiceStatus
SearchEngineChoiceService::EvaluateSearchProviderChoiceForTesting(
    const TemplateURLService& template_url_service) {
  return EvaluateSearchProviderChoice(template_url_service);
}

bool SearchEngineChoiceService::IsDsePropagationAllowedForGuest() const {
  if (client_->IsProfileEligibleForDseGuestPropagation()) {
    return regional_capabilities_service_->IsInSearchEngineChoiceScreenRegion();
  }
  return false;
}

std::optional<int>
SearchEngineChoiceService::GetSavedSearchEngineBetweenGuestSessions() const {
  if (!IsDsePropagationAllowedForGuest()) {
    return std::nullopt;
  }
  if (local_state_->HasPrefPath(
          prefs::kDefaultSearchProviderGuestModePrepopulatedId)) {
    return local_state_->GetInt64(
        prefs::kDefaultSearchProviderGuestModePrepopulatedId);
  } else {
    return std::nullopt;
  }
}

void SearchEngineChoiceService::SetSavedSearchEngineBetweenGuestSessions(
    std::optional<int> prepopulated_id) {
  CHECK(!prepopulated_id.has_value() ||
        (prepopulated_id > 0 &&
         prepopulated_id <=
             TemplateURLPrepopulateData::kMaxPrepopulatedEngineID));
  CHECK(IsDsePropagationAllowedForGuest());

  if (prepopulated_id == GetSavedSearchEngineBetweenGuestSessions()) {
    return;
  }

  if (prepopulated_id.has_value()) {
    local_state_->SetInt64(prefs::kDefaultSearchProviderGuestModePrepopulatedId,
                           *prepopulated_id);
  } else {
    local_state_->ClearPref(
        prefs::kDefaultSearchProviderGuestModePrepopulatedId);
  }
  observers_.Notify(&Observer::OnSavedGuestSearchChanged);
}

void MarkSearchEngineChoiceCompletedForTesting(
    PrefService& prefs,
    ChoiceCompletionMetadata metadata) {
  CHECK_IS_TEST();
  ChoiceCompletionMetadataStore(prefs).SetMetadata(metadata);
}

void MarkSearchEngineChoiceCompletedForTesting(
    PrefService& prefs,
    regional_capabilities::Program program) {
  MarkSearchEngineChoiceCompletedForTesting(
      prefs, CreateChoiceCompletionMetadataWithProgram(
                 regional_capabilities::SerializeProgram(program)));
}

}  // namespace search_engines
