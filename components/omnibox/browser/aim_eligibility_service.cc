// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/browser/aim_eligibility_service.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/base64.h"
#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/strings/pattern.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "components/contextual_tasks/public/features.h"
#include "components/google/core/common/google_util.h"
#include "components/omnibox/browser/omnibox_prefs.h"
#include "components/omnibox/common/input_state.h"
#include "components/omnibox/common/logger.h"
#include "components/omnibox/common/omnibox_feature_configs.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/search/search.h"
#include "components/search_engines/template_url_service.h"
#include "components/signin/public/base/oauth_consumer_id.h"
#include "components/signin/public/identity_manager/access_token_info.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_access_token_fetcher.h"
#include "components/variations/net/variations_http_headers.h"
#include "components/variations/service/variations_service_utils.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/base/load_flags.h"
#include "net/base/url_util.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/omnibox_proto/aim_eligibility_client_request.pb.h"
#include "third_party/omnibox_proto/aim_eligibility_response.pb.h"
#include "third_party/omnibox_proto/input_type.pb.h"
#include "third_party/omnibox_proto/input_type_config.pb.h"
#include "third_party/omnibox_proto/input_type_rule.pb.h"
#include "third_party/omnibox_proto/rule_set.pb.h"
#include "third_party/omnibox_proto/searchbox_config.pb.h"
#include "third_party/omnibox_proto/tool_config.pb.h"
#include "third_party/omnibox_proto/tool_mode.pb.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace {

// UMA histograms:
// Histogram for whether the primary account exists.
static constexpr char kEligibilityRequestPrimaryAccountExistsHistogramName[] =
    "Omnibox.AimEligibility.EligibilityRequestPrimaryAccountExists";
// Histogram for whether the primary account was found in the cookie jar.
static constexpr char
    kEligibilityRequestPrimaryAccountInCookieJarHistogramName[] =
        "Omnibox.AimEligibility.EligibilityRequestPrimaryAccountInCookieJar";
// Histogram for the eligibility request session index.
static constexpr char kEligibilityRequestPrimaryAccountIndexHistogramName[] =
    "Omnibox.AimEligibility.EligibilityRequestPrimaryAccountIndex";
// Histogram for OAuth fallback.
static constexpr char kEligibilityRequestOAuthFallbackHistogramName[] =
    "Omnibox.AimEligibility.EligibilityRequestOAuthFallback";
// Histogram for the eligibility request status.
static constexpr char kEligibilityRequestStatusHistogramName[] =
    "Omnibox.AimEligibility.EligibilityRequestStatus";
// Histogram for the eligibility request response code.
static constexpr char kEligibilityRequestResponseCodeHistogramName[] =
    "Omnibox.AimEligibility.EligibilityResponseCode";
// Histogram for the eligibility response source.
static constexpr char kEligibilityResponseSourceHistogramName[] =
    "Omnibox.AimEligibility.EligibilityResponseSource";
// Histogram prefix for the eligibility response.
static constexpr char kEligibilityResponseHistogramPrefix[] =
    "Omnibox.AimEligibility.EligibilityResponse";
// Histogram prefix for changes to the eligibility response.
static constexpr char kEligibilityResponseChangeHistogramPrefix[] =
    "Omnibox.AimEligibility.EligibilityResponseChange";
// Histograms for the number of retries for eligibility requests.
static constexpr char kEligibilityRequestRetriesFailedHistogramName[] =
    "Omnibox.AimEligibility.EligibilityRequestRetries.Failed";
static constexpr char kEligibilityRequestRetriesSucceededHistogramName[] =
    "Omnibox.AimEligibility.EligibilityRequestRetries.Succeeded";
// Histogram for the access token fetch status.
static constexpr char kEligibilityRequestOAuthTokenFetchStatusHistogramName[] =
    "Omnibox.AimEligibility.EligibilityRequestOAuthTokenFetchStatus";
// Histogram for whether the OAuth token was provided.
static constexpr char kEligibilityRequestOAuthTokenProvidedHistogramName[] =
    "Omnibox.AimEligibility.EligibilityRequestOAuthTokenProvided";
// Histogram for the eligibility request debounced.
static constexpr char kEligibilityRequestDebouncedHistogramName[] =
    "Omnibox.AimEligibility.EligibilityRequestDebounced";
// Histogram for whether the eligibility response account mismatches.
static constexpr char kEligibilityResponseAccountMismatchHistogramName[] =
    "Omnibox.AimEligibility.EligibilityResponseAccountMismatch";

static constexpr char kRequestPath[] = "/async/folae";
static constexpr char kRequestQuery[] = "async=_fmt:pb";
static constexpr char kAuthUserQueryKey[] = "authuser";

// Reflects the default value for the `kAIModeSettings` pref; 0 = allowed, 1 =
// disallowed. Pref value is determined by: `AIModeSettings` policy,
// `GenAiDefaultSettings` policy if `AIModeSettings` isn't set, or the default
// pref value (0) if neither policy is set. Do not change this value without
// migrating the existing prefs and the policy's prefs mapping.
constexpr int kAiModeAllowedDefault = 0;

// The maximum number of retries for eligibility requests.
constexpr int kMaxRetries = 3;

// The pref name used for storing the eligibility response proto.
constexpr char kResponsePrefName[] =
    "aim_eligibility_service.aim_eligibility_response";

constexpr char kManualOverridePrefName[] =
    "aim_eligibility_service.aim_eligibility_manual_override";

constexpr char kManualOverrideTimestampPrefName[] =
    "aim_eligibility_service.aim_eligibility_manual_override_timestamp";

// Returns a non-empty account info if the primary account exists.
CoreAccountInfo GetPrimaryAccountInfo(
    signin::IdentityManager* identity_manager) {
  if (!identity_manager) {
    return CoreAccountInfo();
  }
  return identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
}

const net::NetworkTrafficAnnotationTag kRequestTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("aim_eligibility_fetch", R"(
      semantics {
        sender: "Chrome AI Mode Eligibility Service"
        description:
          "Retrieves the set of AI Mode features the client is eligible for "
          "from the server."
        trigger:
          "Requests are made on startup, when user's profile state changes, "
          "and periodically while Chrome is running."
        user_data {
          type: NONE
        }
        data:
          "The client's locale information (e.g. en-US) may be sent as a "
          "query parameter or within a proto body in the request."
        destination: GOOGLE_OWNED_SERVICE
        internal {
          contacts { email: "chrome-desktop-search@google.com" }
        }
        last_reviewed: "2025-08-06"
      }
      policy {
        cookies_allowed: YES
        cookies_store: "user"
        setting: "Coupled to Google default search."
        policy_exception_justification:
          "Not gated by policy. Setting AIModeSetting to '1' prevents the "
          "response from being used. But Google Chrome still makes the "
          "requests and saves the response to disk so that it's available when "
          "the policy is unset."
      })");

// Parses `response_string` into `response_proto`. Does not modify
// `response_proto` if parsing fails. Returns false on failure.
bool ParseResponseString(const std::string& response_string,
                         omnibox::AimEligibilityResponse* response_proto) {
  omnibox::AimEligibilityResponse proto;
  if (!proto.ParseFromString(response_string)) {
    return false;
  }
  *response_proto = proto;
  return true;
}

// Determines whether the specified tool mode is permitted based on the
// allowed tools list within the `SearchboxConfig`.
bool IsToolAllowed(const omnibox::SearchboxConfig& config,
                   omnibox::ToolMode tool_mode) {
  for (const auto& tool_config : config.tool_configs()) {
    if (tool_config.tool_key() == tool_mode) {
      return true;
    }
  }
  return false;
}

// Returns true if `tool_config` is disallowed in off-the-record profiles.
// Expects `omnibox::FillMissingKeys()` to have already populated `tool_key`.
// TODO(crbug.com/601569509): Read server-populated off-the-record fields
// directly on `ToolConfig` once synced.
bool IsToolConfigDisallowedOffTheRecord(
    const omnibox::ToolConfig& tool_config) {
  CHECK(tool_config.tool_key() != omnibox::kUnspecifiedToolKey ||
        tool_config.tool() == omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  switch (tool_config.tool_key()) {
    case omnibox::ToolMode::TOOL_MODE_IMAGE_GEN:
    case omnibox::ToolMode::TOOL_MODE_IMAGE_GEN_UPLOAD:
    case omnibox::ToolMode::TOOL_MODE_IMAGE_GEN_SELFIE:
    case omnibox::ToolMode::TOOL_MODE_AIM_GEN_PROMPT:
    case omnibox::ToolMode::TOOL_MODE_GEMINI_PRO:
      return true;
    default:
      return false;
  }
}

// Returns true if `input_type` is disallowed in off-the-record profiles.
// TODO(crbug.com/601569509): Replace with server-populated off-the-record
// fields on `InputTypeConfig` once synced.
bool IsInputTypeDisallowedOffTheRecord(omnibox::InputType input_type) {
  return input_type == omnibox::InputType::INPUT_TYPE_DRIVE;
}

// Kept with an `InputTypeConfig` signature so `NormalizeResponseForProfile()`
// stays unchanged once server-populated off-the-record fields are synced
// (crbug.com/601569509).
bool IsInputTypeConfigDisallowedOffTheRecord(
    const omnibox::InputTypeConfig& input_type_config) {
  return IsInputTypeDisallowedOffTheRecord(input_type_config.input_type());
}

// Determines whether the specified input type is permitted based on the
// allowed input types list within the `SearchboxConfig`.
bool IsInputTypeAllowed(const omnibox::SearchboxConfig& config,
                        omnibox::InputType input_type) {
  for (const auto& type_config : config.input_type_configs()) {
    if (type_config.input_type() == input_type) {
      return true;
    }
  }
  return false;
}

}  // namespace

// static
bool AimEligibilityService::GenericKillSwitchFeatureCheck(
    const AimEligibilityService* aim_eligibility_service,
    const base::Feature& feature) {
  if (!aim_eligibility_service) {
    return false;
  }

  // If not locally eligible, return false.
  if (!aim_eligibility_service->IsAimLocallyEligible()) {
    return false;
  }

  // If the generic feature is overridden, it takes precedence.
  auto* feature_list = base::FeatureList::GetInstance();
  if (feature_list && feature_list->IsFeatureOverridden(feature.name)) {
    return base::FeatureList::IsEnabled(feature);
  }

  // If the server eligibility is enabled, check overall eligibility alone.
  // The service will control locale rollout so there's no need to check locale
  // or the state of kMyFeature below.
  if (aim_eligibility_service->IsServerEligibilityEnabled()) {
    return aim_eligibility_service->IsAimEligible();
  }

  // Otherwise, check the generic entrypoint feature default value.
  return base::FeatureList::IsEnabled(feature);
}

// static
void AimEligibilityService::RegisterProfilePrefs(PrefRegistrySimple* registry) {
  registry->RegisterStringPref(kResponsePrefName, "");
  registry->RegisterBooleanPref(kManualOverridePrefName, false);
  registry->RegisterTimePref(kManualOverrideTimestampPrefName, base::Time());
  registry->RegisterIntegerPref(omnibox::kAIModeSettings,
                                kAiModeAllowedDefault);
  registry->RegisterIntegerPref(omnibox::kThirdPartyAiChatSettings,
                                kAiModeAllowedDefault);
}

// static
bool AimEligibilityService::IsAimAllowedByPolicy(const PrefService* prefs) {
  return prefs->GetInteger(omnibox::kAIModeSettings) == kAiModeAllowedDefault;
}

// static
bool AimEligibilityService::IsAimAllowedByThirdPartyPolicy(
    const PrefService* prefs) {
  return prefs->GetInteger(omnibox::kThirdPartyAiChatSettings) ==
         kAiModeAllowedDefault;
}

// static
std::string AimEligibilityService::EligibilityResponseSourceToString(
    EligibilityResponseSource source) {
  switch (source) {
    case EligibilityResponseSource::kDefault:
      return "Default";
    case EligibilityResponseSource::kPrefs:
      return "Prefs";
    case EligibilityResponseSource::kServer:
      return "Server";
    case EligibilityResponseSource::kBrowserCache:
      return "Browser Cache";
    case EligibilityResponseSource::kUser:
      return "User";
  }
}

// static
AimEligibilityService::ServerEligibilityRequestMode
AimEligibilityService::GetServerEligibilityRequestMode() {
  if (base::FeatureList::IsEnabled(
          omnibox::kAimServerEligibilityIncludeClientLocale)) {
    switch (omnibox::kAimServerEligibilityIncludeClientLocaleMode.Get()) {
      case omnibox::AimServerEligibilityIncludeClientLocaleMode::kPostWithProto:
        return ServerEligibilityRequestMode::kPostWithProto;
      case omnibox::AimServerEligibilityIncludeClientLocaleMode::kGetWithLocale:
        return ServerEligibilityRequestMode::kGetWithLocale;
      case omnibox::AimServerEligibilityIncludeClientLocaleMode::kLegacyGet:
        return ServerEligibilityRequestMode::kLegacyGet;
    }
  }

  // Default behavior is legacy GET (no locale).
  return ServerEligibilityRequestMode::kLegacyGet;
}

AimEligibilityService::AimEligibilityService(
    PrefService& pref_service,
    TemplateURLService* template_url_service,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    signin::IdentityManager* identity_manager,
    const base::i18n::LanguageTag& locale,
    Configuration configuration)
    : pref_service_(pref_service),
      template_url_service_(template_url_service),
      url_loader_factory_(url_loader_factory),
      identity_manager_(identity_manager),
      configuration_(std::move(configuration)) {
  if (!base::FeatureList::IsEnabled(omnibox::kAimEnabled) ||
      !template_url_service_) {
    return;
  }

  const bool isolate_otr_prefs =
      configuration_.is_off_the_record &&
      base::FeatureList::IsEnabled(
          omnibox::kAimEligibilityIsolateOffTheRecordPrefs);
  if (!isolate_otr_prefs) {
    response_prefs_ = &pref_service;
  }

  pref_change_registrar_.Init(&pref_service);
  if (response_prefs_) {
    pref_change_registrar_.Add(
        kResponsePrefName,
        base::BindRepeating(
            &AimEligibilityService::OnEligibilityResponseChanged,
            weak_factory_.GetWeakPtr()));
  }
  pref_change_registrar_.Add(
      omnibox::kAIModeSettings,
      base::BindRepeating(&AimEligibilityService::OnPolicyChanged,
                          weak_factory_.GetWeakPtr()));
  pref_change_registrar_.Add(
      omnibox::kThirdPartyAiChatSettings,
      base::BindRepeating(&AimEligibilityService::OnPolicyChanged,
                          weak_factory_.GetWeakPtr()));

  is_dse_google_ = search::DefaultSearchProviderIsGoogle(template_url_service_);
  template_url_service_->AddObserver(this);

  LoadMostRecentResponse();

  if (std::optional<base::Time> override_time = GetActiveManualOverrideTime()) {
    LOG(WARNING) << "AIM eligibility manual override is active. "
                 << "Automatic background requests are disabled. "
                 << "It will expire on " << (*override_time + base::Hours(24));
  }

  bool startup_request_enabled =
      base::FeatureList::IsEnabled(omnibox::kAimServerRequestOnStartupEnabled);
  bool startup_request_delayed_until_network_available_enabled =
      base::FeatureList::IsEnabled(
          omnibox::kAimStartupRequestDelayedUntilNetworkAvailableEnabled);
  bool is_offline = net::NetworkChangeNotifier::IsOffline();

  if (startup_request_enabled &&
      startup_request_delayed_until_network_available_enabled && is_offline) {
    net::NetworkChangeNotifier::AddNetworkChangeObserver(this);
  } else if (startup_request_enabled) {
    startup_request_sent_ = true;
    ScheduleServerEligibilityRequest(RequestSource::kStartup, locale);
  }

  if (identity_manager_) {
    identity_manager_observation_.Observe(identity_manager_);
  }
}

AimEligibilityService::~AimEligibilityService() {
  if (template_url_service_) {
    template_url_service_->RemoveObserver(this);
  }
  if (base::FeatureList::IsEnabled(
          omnibox::kAimStartupRequestDelayedUntilNetworkAvailableEnabled)) {
    net::NetworkChangeNotifier::RemoveNetworkChangeObserver(this);
  }
}

base::i18n::LanguageTag AimEligibilityService::GetLocale() const {
  return GetLocaleImpl();
}

std::string AimEligibilityService::GetCountryCode() const {
  variations::VariationsService* variations = GetVariationsService();
  std::string country_code = variations::GetCurrentCountryCode(variations);
  base::UmaHistogramBoolean("Omnibox.AimEligibility.CountryCodeEmpty",
                            country_code.empty());
  // The server side sanitizer expects ZZ to be capitalized, so ZZ is capital
  // while the rest of the country codes are converted to lower case.
  if (country_code.empty() ||
      base::EqualsCaseInsensitiveASCII(country_code, "zz")) {
    return "ZZ";
  }

  return base::ToLowerASCII(country_code);
}

bool AimEligibilityService::IsLanguage(const std::string& language) const {
  // Locale follows BCP 47 format; e.g., en-US, fr-FR, ja-JP.
  // See ui/base/l10n/l10n_util.h
  return base::StartsWith(GetLocale().tag_string(), language,
                          base::CompareCase::SENSITIVE);
}

base::CallbackListSubscription
AimEligibilityService::RegisterEligibilityChangedCallback(
    base::RepeatingClosure callback) {
  return eligibility_changed_callbacks_.Add(callback);
}

bool AimEligibilityService::IsServerEligibilityEnabled() const {
  return base::FeatureList::IsEnabled(omnibox::kAimServerEligibilityEnabled);
}

bool AimEligibilityService::IsAimAllowedByDse() const {
  return search::DefaultSearchProviderIsGoogle(template_url_service_);
}

bool AimEligibilityService::IsAimAllowedByFeatureAndPolicy() const {
  // Kill switch: If AIM is completely disabled, return false.
  if (!base::FeatureList::IsEnabled(omnibox::kAimEnabled)) {
    return false;
  }

  // Check Policy requirements.
  if (!IsAimAllowedByPolicy(&pref_service_.get())) {
    return false;
  }

  return true;
}

bool AimEligibilityService::IsAimAllowedByThirdPartyPolicy() const {
  return IsAimAllowedByThirdPartyPolicy(&pref_service_.get());
}

bool AimEligibilityService::IsAimLocallyEligible() const {
  // Check core baseline eligibility and Google DSE requirement.
  return IsAimAllowedByFeatureAndPolicy() && IsAimAllowedByDse();
}

bool AimEligibilityService::IsAimEligible() const {
  // Check local eligibility first.
  if (!IsAimLocallyEligible()) {
    return false;
  }

  // Conditionally check server response eligibility requirement.
  if (IsServerEligibilityEnabled()) {
    base::UmaHistogramEnumeration(kEligibilityResponseSourceHistogramName,
                                  most_recent_response_source_);
    return most_recent_response_.is_eligible();
  }

  return true;
}

bool AimEligibilityService::IsPdfUploadEligible() const {
  bool server_eligible = IsInputTypeAllowed(
      *GetSearchboxConfig(), omnibox::InputType::INPUT_TYPE_LENS_FILE);
  return IsEligibleByServer(server_eligible);
}

bool AimEligibilityService::IsDeepSearchEligible() const {
  bool server_eligible = IsToolAllowed(
      *GetSearchboxConfig(), omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  return IsEligibleByServer(server_eligible);
}

bool AimEligibilityService::IsCreateImagesEligible() const {
  // Kept for when `kAimServerEligibilityEnabled` is disabled; otherwise
  // `NormalizeResponseForProfile()` strips `TOOL_MODE_IMAGE_GEN`.
  if (configuration_.is_off_the_record) {
    return false;
  }
  bool server_eligible = IsToolAllowed(*GetSearchboxConfig(),
                                       omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  return IsEligibleByServer(server_eligible);
}

bool AimEligibilityService::IsCanvasEligible() const {
  bool server_eligible =
      IsToolAllowed(*GetSearchboxConfig(), omnibox::ToolMode::TOOL_MODE_CANVAS);
  return IsEligibleByServer(server_eligible);
}

bool AimEligibilityService::IsCobrowseServerEligible() const {
  if (!base::FeatureList::IsEnabled(
          omnibox::kAimCoBrowseEligibilityCheckEnabled)) {
    return IsEligibleByServer(true);
  }
  return IsEligibleByServer(GetMostRecentResponse().is_cobrowse_eligible());
}

bool AimEligibilityService::IsCobrowseEligible() const {
  if (!base::FeatureList::IsEnabled(contextual_tasks::kContextualTasks)) {
    return false;
  }
  return IsCobrowseServerEligible();
}

bool AimEligibilityService::IsFuseboxEligible() const {
  if (!base::FeatureList::IsEnabled(
          omnibox::kAimFuseboxEligibilityCheckEnabled)) {
    return IsEligibleByServer(true);
  }
  return IsEligibleByServer(GetMostRecentResponse().is_fusebox_eligible());
}

bool AimEligibilityService::IsCsbEligible() const {
  if (!GetMostRecentResponse().has_is_contextual_searchbox_eligible()) {
    return IsFuseboxEligible();
  }
  return IsEligibleByServer(
      GetMostRecentResponse().is_contextual_searchbox_eligible());
}

bool AimEligibilityService::IsAimUrl(
    const GURL& url,
    std::optional<contextual_tasks::HostOverride> host_override) const {
  OMNIBOX_LOG("aim_url_check")
      << "IsAimUrl: Checking " << url
      << " override: " << (host_override ? host_override->ToString() : "");
  bool is_aim_url =
      url.is_valid() &&
      ((url.SchemeIs(url::kHttpsScheme) &&
        (url.host() == "g.ai" || url.host() == "www.g.ai")) ||
       (url.SchemeIsHTTPOrHTTPS() && IsAimHost(url, host_override) &&
        IsAimPath(url) && HasAimUrlParams(url)));
  OMNIBOX_LOG("aim_url_check") << "IsAimUrl: " << (is_aim_url ? "yes" : "no");
  return is_aim_url;
}

bool AimEligibilityService::IsAimHost(
    const GURL& url,
    std::optional<contextual_tasks::HostOverride> host_override) const {
  OMNIBOX_LOG("aim_url_check") << "IsAimHost: Checking host...";
  if (host_override && host_override->Matches(url)) {
    OMNIBOX_LOG("aim_url_check") << "Found overridden host!";
    return true;
  }
  OMNIBOX_LOG("aim_url_check")
      << "IsAimHost: Available hosts: "
      << GetMostRecentResponse().interception_allowed_hosts().size();
  const std::string lower_url_host = base::ToLowerASCII(url.host());
  static const base::NoDestructor<std::string> kGoogleHomepageHost(
      base::ToLowerASCII(GURL(google_util::kGoogleHomepageURL).host()));
  bool allows_google_homepage_host = false;
  for (const auto& host_pattern :
       GetMostRecentResponse().interception_allowed_hosts()) {
    const std::string lower_pattern = base::ToLowerASCII(host_pattern);
    if (base::MatchPattern(lower_url_host, lower_pattern)) {
      OMNIBOX_LOG("aim_url_check") << "IsAimHost: Matched : " << host_pattern;
      return true;
    }
    if (!allows_google_homepage_host &&
        base::MatchPattern(*kGoogleHomepageHost, lower_pattern)) {
      allows_google_homepage_host = true;
    }
  }

  // AI Mode is served from the Google search host override too, as long as the
  // server allowlist accepts the default Google host.
  if (allows_google_homepage_host &&
      google_util::MatchesGoogleSearchHostOverride(url.host())) {
    OMNIBOX_LOG("aim_url_check") << "IsAimHost: Google search host override";
    return true;
  }

  OMNIBOX_LOG("aim_url_check") << "IsAimHost: No host matched";
  return false;
}

bool AimEligibilityService::HasAimUrlParams(const GURL& url) const {
  for (const auto& rule : GetMostRecentResponse().aim_detection_url_rule()) {
    int matched_params = 0;
    for (const auto& required_param : rule.required_params()) {
      std::string param_value;
      if (!net::GetValueForKeyInQuery(url, required_param.key(),
                                      &param_value) ||
          param_value != required_param.value()) {
        break;
      }
      matched_params++;
    }
    if (matched_params == rule.required_params_size()) {
      return true;
    }
  }

  return false;
}

bool AimEligibilityService::HasNoCobrowseParams(const GURL& url) const {
  OMNIBOX_LOG("aim_url_check")
      << "HasNoCobrowseParams: Testing for no-cobrowse params";
  std::string param_value;
  for (const auto& param : GetMostRecentResponse().no_cobrowse_params()) {
    if (net::GetValueForKeyInQuery(url, param.key(), &param_value) &&
        param_value.find(param.value()) != std::string::npos) {
      OMNIBOX_LOG("aim_url_check")
          << "HasNoCobrowseParams: Found " << param.key() << " with value "
          << param_value;
      return true;
    }
  }
  OMNIBOX_LOG("aim_url_check") << "HasNoCobrowseParams: No params detected";
  return false;
}

bool AimEligibilityService::HasValidPrimaryAccount() const {
  if (!identity_manager_) {
    return false;
  }

  CoreAccountId primary_account_id =
      identity_manager_->GetPrimaryAccountId(signin::ConsentLevel::kSignin);

  return !primary_account_id.empty() &&
         !identity_manager_->HasAccountWithRefreshTokenInPersistentErrorState(
             primary_account_id);
}

void AimEligibilityService::ConfigureRequestCookiesAndCredentials(
    network::ResourceRequest* request,
    bool use_oauth) const {
  if (use_oauth) {
    request->credentials_mode = network::mojom::CredentialsMode::kOmit;
    request->load_flags = net::LOAD_DO_NOT_SAVE_COOKIES;
    return;
  }

  request->credentials_mode = network::mojom::CredentialsMode::kInclude;
  // Set the SiteForCookies to the request URL's site to avoid cookie blocking.
  request->site_for_cookies = net::SiteForCookies::FromUrl(request->url);
  if (configuration_.is_off_the_record ||
      !base::FeatureList::IsEnabled(
          omnibox::kAimServerEligibilitySaveCookiesEnabled)) {
    request->load_flags = net::LOAD_DO_NOT_SAVE_COOKIES;
  } else {
    request->load_flags = net::LOAD_NORMAL;
  }
}

GaiaId AimEligibilityService::GetActiveAccount() const {
  if (!base::FeatureList::IsEnabled(
          omnibox::kAimEligibilityServiceIdentityImprovements)) {
    return GaiaId();
  }

  if (omnibox::kAimIdentityOauthEnabled.Get() && HasValidPrimaryAccount()) {
    CoreAccountInfo primary_account_info =
        GetPrimaryAccountInfo(identity_manager_);
    CHECK(!primary_account_info.IsEmpty());
    return primary_account_info.gaia;
  }

  return GetFirstAccountInCookieJarIfValid();
}

GaiaId AimEligibilityService::GetFirstAccountInCookieJarIfValid() const {
  if (!identity_manager_) {
    return GaiaId();
  }

  auto accounts_in_cookie_jar = identity_manager_->GetAccountsInCookieJar();
  const auto& all_accounts = accounts_in_cookie_jar.GetAllAccounts();
  if (!all_accounts.empty()) {
    auto first_account = all_accounts[0];
    bool valid_and_signed_in = first_account.valid && !first_account.signed_out;
    return valid_and_signed_in ? first_account.gaia_id : GaiaId();
  }

  return GaiaId();
}

// Drop the request if the accounts in the cookie jar are not fresh and the
// profile is not OTR. It is expected that `OnAccountsInCookieUpdated()` will
// be called when the accounts in the cookie jar become fresh which will trigger
// another request.
bool AimEligibilityService::ShouldDropRequest() const {
  if (!omnibox::kAimIdentityDropRequestIfCookiesStale.Get()) {
    return false;
  }

  if (!identity_manager_) {
    // If there is no identity manager (OTR profile) do not drop the request
    // since there will be no cookie events to eventually trigger a request.
    return false;
  }

  return !identity_manager_->GetAccountsInCookieJar().AreAccountsFresh();
}

void AimEligibilityService::ScheduleServerEligibilityRequestIfNeeded(
    RequestSource source) {
  GaiaId current_active_id = GetActiveAccount();
  // Schedule a server eligibility request if:
  // a) The most recent response source is default or prefs (no successful
  // startup request).
  // b) The most recent response account does not match the current active
  // account.
  if (most_recent_response_source_ == EligibilityResponseSource::kDefault ||
      most_recent_response_source_ == EligibilityResponseSource::kPrefs ||
      current_active_id != most_recent_response_account_) {
    ScheduleServerEligibilityRequest(source, GetLocale());
  }
}

const omnibox::AimEligibilityResponse&
AimEligibilityService::GetMostRecentResponse() const {
  return most_recent_response_;
}

AimEligibilityService::EligibilityResponseSource
AimEligibilityService::GetMostRecentResponseSource() const {
  return most_recent_response_source_;
}

const omnibox::SearchboxConfig* AimEligibilityService::GetSearchboxConfig()
    const {
  if (most_recent_response_.has_searchbox_config()) {
    return &most_recent_response_.searchbox_config();
  }

  return &omnibox::SearchboxConfig::default_instance();
}

std::vector<omnibox::ToolKey> AimEligibilityService::GetAllowedTools() const {
  std::vector<omnibox::ToolKey> tools;
  const omnibox::SearchboxConfig* searchbox_config = GetSearchboxConfig();
  if (!searchbox_config) {
    return tools;
  }
  tools.reserve(searchbox_config->tool_configs_size());
  for (const auto& tool_config : searchbox_config->tool_configs()) {
    if (tool_config.tool_key() <= omnibox::kUnspecifiedToolKey) {
      continue;
    }
    tools.push_back(tool_config.tool_key());
  }
  return tools;
}

std::vector<omnibox::InputType> AimEligibilityService::GetAllowedInputs()
    const {
  std::vector<omnibox::InputType> inputs;
  const omnibox::SearchboxConfig* searchbox_config = GetSearchboxConfig();
  if (!searchbox_config) {
    return inputs;
  }
  inputs.reserve(searchbox_config->input_type_configs_size());
  for (const auto& input_type_config : searchbox_config->input_type_configs()) {
    inputs.push_back(input_type_config.input_type());
  }
  return inputs;
}

const omnibox::LhsRailConfig* AimEligibilityService::GetLhsRailConfig() const {
  if (most_recent_response_.has_lhs_rail_config()) {
    return &most_recent_response_.lhs_rail_config();
  }

  return nullptr;
}

AimEligibilityService::AuthenticationMethod
AimEligibilityService::GetMostRecentResponseAuthMethod() const {
  return most_recent_response_auth_method_;
}

void AimEligibilityService::StartServerEligibilityRequestForDebugging() {
  SetManualOverride(std::nullopt);
  StartServerEligibilityRequest(RequestSource::kUser, GetLocale());
}

void AimEligibilityService::FetchEligibility(RequestSource source) {
  StartServerEligibilityRequest(source, GetLocale());
}

bool AimEligibilityService::SetEligibilityResponseForDebugging(
    const std::string& base64_encoded_response) {
  std::string response_string;
  if (!base::Base64Decode(base64_encoded_response, &response_string)) {
    return false;
  }
  omnibox::AimEligibilityResponse response_proto;
  if (!ParseResponseString(response_string, &response_proto)) {
    return false;
  }
  SetManualOverride(base::Time::Now());
  UpdateMostRecentResponse(response_proto, EligibilityResponseSource::kUser,
                           AuthenticationMethod::kNone);
  return true;
}

// Private methods -------------------------------------------------------------

// static
std::string AimEligibilityService::RequestSourceToString(RequestSource source) {
  switch (source) {
    case RequestSource::kStartup:
      return "Startup";
    case RequestSource::kCookieChange:
      return "CookieChange";
    case RequestSource::kPrimaryAccountChange:
      return "PrimaryAccountChange";
    case RequestSource::kNetworkChange:
      return "NetworkChange";
    case RequestSource::kUser:
      return "User";
    case RequestSource::kAimUrlNavigation:
      return "AimUrlNavigation";
    case RequestSource::kRefreshTokenUpdated:
      return "RefreshTokenUpdated";
    case RequestSource::kRefreshTokenRemoved:
      return "RefreshTokenRemoved";
    case RequestSource::kRefreshTokenError:
      return "RefreshTokenError";
    case RequestSource::kOAuthFallbackCookieChange:
      return "OAuthFallbackCookieChange";
  }
}

bool AimEligibilityService::IsEligibleByServer(bool server_eligibility) const {
  if (!IsAimEligible()) {
    return false;
  }

  if (IsServerEligibilityEnabled()) {
    return server_eligibility;
  }

  return true;
}

void AimEligibilityService::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event) {
  if (base::FeatureList::IsEnabled(
          omnibox::kAimEligibilityServiceIdentityImprovements) &&
      omnibox::kAimIdentityRefreshOnAccountChanges.Get()) {
    ScheduleServerEligibilityRequestIfNeeded(
        RequestSource::kPrimaryAccountChange);
    return;
  }

  if (!base::FeatureList::IsEnabled(
          omnibox::kAimServerRequestOnIdentityChangeEnabled) ||
      !omnibox::kRequestOnPrimaryAccountChanges.Get()) {
    return;
  }
  // Change to the primary account might affect AIM eligibility.
  // Refresh the server eligibility state.
  ScheduleServerEligibilityRequest(RequestSource::kPrimaryAccountChange,
                                   GetLocale());
}

void AimEligibilityService::OnRefreshTokenUpdatedForAccount(
    const CoreAccountInfo& account_info) {
  if (base::FeatureList::IsEnabled(
          omnibox::kAimEligibilityServiceIdentityImprovements) &&
      omnibox::kAimIdentityRefreshOnAccountChanges.Get()) {
    ScheduleServerEligibilityRequestIfNeeded(
        RequestSource::kRefreshTokenUpdated);
  }
}

void AimEligibilityService::OnRefreshTokenRemovedForAccount(
    const CoreAccountId& account_id) {
  if (base::FeatureList::IsEnabled(
          omnibox::kAimEligibilityServiceIdentityImprovements) &&
      omnibox::kAimIdentityRefreshOnAccountChanges.Get()) {
    ScheduleServerEligibilityRequestIfNeeded(
        RequestSource::kRefreshTokenRemoved);
  }
}

void AimEligibilityService::OnErrorStateOfRefreshTokenUpdatedForAccount(
    const CoreAccountInfo& account_info,
    const GoogleServiceAuthError& error,
    signin_metrics::SourceForRefreshTokenOperation token_operation_source) {
  if (base::FeatureList::IsEnabled(
          omnibox::kAimEligibilityServiceIdentityImprovements) &&
      omnibox::kAimIdentityRefreshOnAccountChanges.Get()) {
    ScheduleServerEligibilityRequestIfNeeded(RequestSource::kRefreshTokenError);
  }
}

void AimEligibilityService::OnAccountsInCookieUpdated(
    const signin::AccountsInCookieJarInfo& accounts_in_cookie_jar_info,
    const GoogleServiceAuthError& error) {
  // `AreAccountsFresh()` is only false when a background `/ListAccounts`
  // network request has failed (e.g., due to being offline or blocked by a test
  // proxy). It does NOT mean the cookies have transitioned to an
  // invalid/logged-out state. If the user actually logs out (valid -> invalid),
  // the `/ListAccounts` request succeeds, `AreAccountsFresh()` will be true,
  // and we will properly fetch the updated eligibility info. Dropping stale
  // events here prevents a potential infinite loop of network failures (see
  // http://crbug.com/490087089).
  if (!accounts_in_cookie_jar_info.AreAccountsFresh()) {
    return;
  }

  bool refresh_on_cookie_changes_enabled =
      base::FeatureList::IsEnabled(
          omnibox::kAimEligibilityServiceIdentityImprovements) &&
      omnibox::kAimIdentityRefreshOnCookieChanges.Get();
  // Refresh on cookie changes if OAuth is disabled or the primary account is
  // not valid (i.e. no OAuth token is available).
  bool should_refresh_on_cookie_changes =
      !omnibox::kAimIdentityOauthEnabled.Get() || !HasValidPrimaryAccount();
  if (refresh_on_cookie_changes_enabled && should_refresh_on_cookie_changes) {
    ScheduleServerEligibilityRequestIfNeeded(
        RequestSource::kOAuthFallbackCookieChange);
    return;
  }

  if (!base::FeatureList::IsEnabled(
          omnibox::kAimServerRequestOnIdentityChangeEnabled) ||
      !omnibox::kRequestOnCookieJarChanges.Get()) {
    return;
  }
  // Change to the accounts in the cookie jar might affect AIM eligibility.
  // Refresh the server eligibility state.
  ScheduleServerEligibilityRequest(RequestSource::kCookieChange, GetLocale());
}

void AimEligibilityService::OnNetworkChanged(
    net::NetworkChangeNotifier::ConnectionType type) {
  bool startup_request_enabled =
      base::FeatureList::IsEnabled(omnibox::kAimServerRequestOnStartupEnabled);
  bool startup_request_delayed_until_network_available_enabled =
      base::FeatureList::IsEnabled(
          omnibox::kAimStartupRequestDelayedUntilNetworkAvailableEnabled);
  CHECK(startup_request_enabled);
  CHECK(startup_request_delayed_until_network_available_enabled);
  bool is_online = !net::NetworkChangeNotifier::IsOffline();
  if (is_online && !startup_request_sent_) {
    startup_request_sent_ = true;
    ScheduleServerEligibilityRequest(RequestSource::kNetworkChange,
                                     GetLocale());
  }
}

void AimEligibilityService::OnTemplateURLServiceChanged() {
  // `OnTemplateURLServiceChanged()` will capture:
  // a) On completing loading TURL service (i.e. syncing keywords).
  // b) The user switches the DSE TURL.
  // c) The user edits the URL of the DSE TURL without switching the TURL
  //    itself.
  // d) Other changes that don't affect the DSE and we don't need to
  //    notify observers of.
  // TODO(crbug.com/474399812): (c) is bugged;
  // `search::DefaultSearchProviderIsGoogle()` returns stale values when the
  // user edits TURL URLs.
  bool is_dse_google =
      search::DefaultSearchProviderIsGoogle(template_url_service_);
  if (is_dse_google != is_dse_google_) {
    is_dse_google_ = is_dse_google;
    eligibility_changed_callbacks_.Notify();
  }
}

void AimEligibilityService::OnTemplateURLServiceShuttingDown() {
  if (template_url_service_) {
    template_url_service_->RemoveObserver(this);
    template_url_service_ = nullptr;
  }
}

void AimEligibilityService::OnPolicyChanged() {
  // Notify observers that eligibility might have changed.
  eligibility_changed_callbacks_.Notify();
}

bool AimEligibilityService::IsAimPath(const GURL& url) const {
  OMNIBOX_LOG("aim_url_check") << "IsAimPath: Testing path...";
  for (const auto& path :
       GetMostRecentResponse().interception_allowed_paths()) {
    if (url.path() == path) {
      OMNIBOX_LOG("aim_url_check") << "IsAimPath: Is an AIM path";
      return true;
    }
  }
  OMNIBOX_LOG("aim_url_check") << "IsAimPath: Not an AIM path";
  return false;
}

void AimEligibilityService::OnEligibilityResponseChanged() {
  eligibility_changed_callbacks_.Notify();
}

void AimEligibilityService::UpdateMostRecentResponse(
    const omnibox::AimEligibilityResponse& response_proto,
    EligibilityResponseSource response_source,
    AuthenticationMethod auth_method) {
  const omnibox::AimEligibilityResponse old_response =
      std::exchange(most_recent_response_, response_proto);
  NormalizeResponseForProfile(most_recent_response_);
  const EligibilityResponseSource old_source =
      std::exchange(most_recent_response_source_, response_source);
  most_recent_response_auth_method_ = auth_method;

  // Check whether the normalized response changed first so identical refreshes
  // avoid base64-encoding, writing to prefs, and notifying observers. Still
  // update and notify on the first response if none was loaded from
  // `response_prefs_`, even if it equals the default proto.
  const bool should_update =
      old_source == EligibilityResponseSource::kDefault ||
      most_recent_response_.SerializeAsString() !=
          old_response.SerializeAsString();
  if (should_update) {
    // Writing a changed value to `kResponsePrefName` fires
    // `OnEligibilityResponseChanged()` synchronously via
    // `pref_change_registrar_`; notify directly if `response_prefs_` is null
    // or already held the exact encoded value (e.g., an existing empty pref).
    if (!response_prefs_ || !SaveResponseToPrefs(response_proto)) {
      OnEligibilityResponseChanged();
    }
  }

  // Log changes.
  LogEligibilityResponseChanges(old_response, most_recent_response_);
}

bool AimEligibilityService::IsManualOverrideActive() {
  return GetActiveManualOverrideTime().has_value();
}

std::optional<base::Time> AimEligibilityService::GetActiveManualOverrideTime() {
  std::optional<base::Time> override_time = GetManualOverrideTime();
  if (!override_time) {
    return std::nullopt;
  }
  if (base::Time::Now() - *override_time > base::Hours(24)) {
    SetManualOverride(std::nullopt);
    return std::nullopt;
  }
  return override_time;
}

std::optional<base::Time> AimEligibilityService::GetManualOverrideTime() const {
  if (!response_prefs_) {
    return manual_override_time_;
  }
  if (!response_prefs_->GetBoolean(kManualOverridePrefName)) {
    return std::nullopt;
  }
  return response_prefs_->GetTime(kManualOverrideTimestampPrefName);
}

void AimEligibilityService::SetManualOverride(
    std::optional<base::Time> override_time) {
  if (!response_prefs_) {
    manual_override_time_ = override_time;
    return;
  }
  response_prefs_->SetBoolean(kManualOverridePrefName,
                              override_time.has_value());
  response_prefs_->SetTime(kManualOverrideTimestampPrefName,
                           override_time.value_or(base::Time()));
}

void AimEligibilityService::LoadMostRecentResponse() {
  std::optional<omnibox::AimEligibilityResponse> stored_response =
      LoadResponseFromPrefs();
  if (!stored_response) {
    return;
  }

  most_recent_response_ = std::move(*stored_response);
  NormalizeResponseForProfile(most_recent_response_);
  most_recent_response_source_ = EligibilityResponseSource::kPrefs;
}

std::optional<omnibox::AimEligibilityResponse>
AimEligibilityService::LoadResponseFromPrefs() const {
  if (!response_prefs_) {
    return std::nullopt;
  }
  const std::string& encoded_response =
      response_prefs_->GetString(kResponsePrefName);
  std::string response_string;
  omnibox::AimEligibilityResponse response_proto;
  if (encoded_response.empty() ||
      !base::Base64Decode(encoded_response, &response_string) ||
      !ParseResponseString(response_string, &response_proto)) {
    return std::nullopt;
  }
  return response_proto;
}

bool AimEligibilityService::SaveResponseToPrefs(
    const omnibox::AimEligibilityResponse& response) {
  CHECK(response_prefs_);
  std::string response_string;
  response.SerializeToString(&response_string);
  std::string encoded_response = base::Base64Encode(response_string);
  const bool pref_unchanged =
      response_prefs_->HasPrefPath(kResponsePrefName) &&
      response_prefs_->GetString(kResponsePrefName) == encoded_response;
  if (pref_unchanged) {
    return false;
  }
  response_prefs_->SetString(kResponsePrefName, encoded_response);
  return true;
}

void AimEligibilityService::NormalizeResponseForProfile(
    omnibox::AimEligibilityResponse& response) const {
  omnibox::SearchboxConfig* config = response.has_searchbox_config()
                                         ? response.mutable_searchbox_config()
                                         : nullptr;
  // Populate `*_key` fields first so off-the-record filtering can inspect
  // `tool_key()` for legacy enum-only responses.
  if (config) {
    omnibox::FillMissingKeys(*config);
  }
  if (!configuration_.is_off_the_record) {
    return;
  }
  response.clear_is_image_generation_eligible();
  response.clear_session_index();
  if (!config) {
    return;
  }
  // Callers enumerate available primitives from top-level `*_configs` and
  // intersect nested rule allowlists (`allowed_input_types`,
  // `allowed_tool_keys`, deprecated `allowed_tools`) against those lists, so
  // stripping top-level `*_configs` keeps all consumers consistent.
  // TODO(crbug.com/601569509): Also filter `model_configs` and read
  // server-populated off-the-record fields directly on `ToolConfig`,
  // `ModelConfig`, and `InputTypeConfig` once synced.
  google::protobuf::erase_if(*config->mutable_tool_configs(),
                             IsToolConfigDisallowedOffTheRecord);
  google::protobuf::erase_if(*config->mutable_input_type_configs(),
                             IsInputTypeConfigDisallowedOffTheRecord);
  if (config->has_rule_set()) {
    // Only `rule_set.input_type_rules` still has a production reader
    // (`InputStateModel` reads `max_instance` for `max_inputs_by_type`);
    // deprecated `allowed_input_types`, `allowed_tools`, and `tool_rules` have
    // no production readers.
    // TODO(crbug.com/601569509): Once off-the-record filtering reads fields on
    // `InputTypeConfig`, collect disallowed `InputType`s from
    // `input_type_configs` before erasing from `rule_set.input_type_rules`.
    google::protobuf::erase_if(
        *config->mutable_rule_set()->mutable_input_type_rules(),
        [](const omnibox::InputTypeRule& rule) {
          return IsInputTypeDisallowedOffTheRecord(rule.input_type());
        });
  }
  config->clear_personalized_hint_text();
  config->clear_account_check_token();
  config->clear_account_check_timestamp();
}

GURL AimEligibilityService::GetRequestUrl(
    RequestSource request_source,
    const TemplateURLService* template_url_service,
    signin::IdentityManager* identity_manager,
    const base::i18n::LanguageTag& locale) {
  if (!search::DefaultSearchProviderIsGoogle(template_url_service)) {
    return GURL();
  }

  GURL base_gurl(
      template_url_service->search_terms_data().GoogleBaseURLValue());
  if (!base_gurl.is_valid()) {
    return GURL();
  }

  GURL::Replacements replacements;
  replacements.SetPathStr(kRequestPath);
  replacements.SetQueryStr(kRequestQuery);
  GURL url = base_gurl.ReplaceComponents(replacements);

  url = net::AppendQueryParameter(url, "udm", "50");
  if (base::FeatureList::IsEnabled(omnibox::kAimEligibilityForceUsCountryCode)) {
    url = net::AppendQueryParameter(url, "gl", "us");
  }

  if (base::FeatureList::IsEnabled(omnibox::kAimUrlInterceptPassthrough) &&
      !omnibox::kAimUrlInterceptionParams.Get().empty()) {
    url = net::AppendQueryParameter(url, "url_intercept_params",
                                    omnibox::kAimUrlInterceptionParams.Get());
  }

  // Append locale if mode is `kGetWithLocale`.
  if (GetServerEligibilityRequestMode() ==
      ServerEligibilityRequestMode::kGetWithLocale) {
    url = net::AppendQueryParameter(url, "client_locale", locale.tag_string());
  }

  if (base::FeatureList::IsEnabled(
          omnibox::kAimEligibilityForceUsCountryCode)) {
    url = net::AppendQueryParameter(url, "client_country", "us");
  } else if (base::FeatureList::IsEnabled(
                 omnibox::kAimServerEligibilityIncludeClientCountry)) {
    std::string country_code = GetCountryCode();
    url = net::AppendQueryParameter(url, "client_country", country_code);
  }

  // Get the index of the primary account in the cookie jar.
  std::optional<size_t> session_index;
  if (identity_manager) {
    session_index = identity_manager->GetSessionIndexForPrimaryAccount();
  }
  // Log whether the primary account exists, if so whether it was found in the
  // cookie jar, and if so its index in the cookie jar.
  auto primary_account_info = GetPrimaryAccountInfo(identity_manager);
  const bool primary_account_exists = !primary_account_info.gaia.empty();
  LogEligibilityRequestPrimaryAccountExists(primary_account_exists,
                                            request_source);
  if (primary_account_exists) {
    const bool primary_account_in_cookie_jar = session_index.has_value();
    LogEligibilityRequestPrimaryAccountInCookieJar(
        primary_account_in_cookie_jar, request_source);
    if (primary_account_in_cookie_jar) {
      LogEligibilityRequestPrimaryAccountIndex(*session_index, request_source);
      // Add authuser=<primary account session index> if applicable.
      // By default the endpoint uses the first account in the cookie jar to
      // authenticate the request. When the primary account is not set or
      // found in the cookie jar, the endpoint should not assume the first
      // account in the cookie jar is the primary account.
      // TODO(crbug.com/452304766): Find a way to force the endpoint to treat
      // these as signed-out sessions.
      if (base::FeatureList::IsEnabled(
              omnibox::kAimServerEligibilityForPrimaryAccountEnabled)) {
        return net::AppendQueryParameter(url, kAuthUserQueryKey,
                                         base::NumberToString(*session_index));
      }
    }
  }

  return url;
}

void AimEligibilityService::ScheduleServerEligibilityRequest(
    RequestSource request_source,
    const base::i18n::LanguageTag& locale) {
  bool is_debounced = false;
  if (base::FeatureList::IsEnabled(omnibox::kAimEligibilityServiceDebounce)) {
    if (request_debounce_timer_.IsRunning()) {
      is_debounced = true;
    }
    request_debounce_timer_.Start(
        FROM_HERE, omnibox::kAimEligibilityServiceDebounceDelay.Get(),
        base::BindOnce(&AimEligibilityService::StartServerEligibilityRequest,
                       base::Unretained(this), request_source, locale));
  } else {
    StartServerEligibilityRequest(request_source, locale);
  }
  LogEligibilityRequestDebounced(is_debounced, request_source);
}

void AimEligibilityService::StartServerEligibilityRequest(
    RequestSource request_source,
    const base::i18n::LanguageTag& locale) {
  if (IsManualOverrideActive() && request_source != RequestSource::kUser) {
    return;
  }
  // Cancel pending requests.
  active_loader_.reset();

  // URLLoaderFactory may be null in tests.
  if (!url_loader_factory_ || !template_url_service_) {
    return;
  }
  bool use_oauth = false;
  if (base::FeatureList::IsEnabled(
          omnibox::kAimEligibilityServiceIdentityImprovements) &&
      omnibox::kAimIdentityOauthEnabled.Get()) {
    use_oauth = HasValidPrimaryAccount();
    LogEligibilityRequestOAuthFallback(use_oauth, request_source);

    if (!use_oauth && ShouldDropRequest()) {
      return;
    }
  }

  // Request URL may be invalid.
  GURL request_url = GetRequestUrl(request_source, template_url_service_.get(),
                                   identity_manager_, locale);
  if (!request_url.is_valid()) {
    return;
  }
  std::unique_ptr<network::ResourceRequest> request =
      std::make_unique<network::ResourceRequest>();
  request->url = request_url;

  ConfigureRequestCookiesAndCredentials(request.get(), use_oauth);

  // If mode is POST with Proto, set method to POST.
  if (GetServerEligibilityRequestMode() ==
      ServerEligibilityRequestMode::kPostWithProto) {
    request->method = "POST";
  }

  if (base::FeatureList::IsEnabled(
          omnibox::kAimServerEligibilitySendCoBrowseUserAgentSuffixEnabled) &&
      !configuration_.user_agent_with_cobrowse_suffix.empty()) {
    request->headers.SetHeader("User-Agent",
                               configuration_.user_agent_with_cobrowse_suffix);
  }

  if (base::FeatureList::IsEnabled(
          omnibox::kAimServerEligibilitySendFullVersionListEnabled) &&
      !configuration_.full_version_list.empty()) {
    request->headers.SetHeader("Sec-CH-UA-Full-Version-List",
                               configuration_.full_version_list);
  }

  if (base::FeatureList::IsEnabled(
          omnibox::kAimServerEligibilitySendSearchCapabilitiesHeaderEnabled) &&
      !configuration_.search_capabilities_version.empty()) {
    request->headers.SetHeader(
        contextual_tasks::kContextualTasksSearchCapabilitiesHeaderName,
        configuration_.search_capabilities_version);
  }

  GaiaId pending_request_account = GetActiveAccount();

  if (use_oauth) {
    // Avoid starting a new token fetch if one is already in progress. In the
    // event a request fires multiple times skip re-fetching to use the
    // original in-flight `PrimaryAccountAccessTokenFetcher`.
    if (access_token_fetcher_) {
      return;
    }

    signin::AccessTokenFetcher::TokenCallback callback =
        base::BindOnce(&AimEligibilityService::OnAccessTokenAvailable,
                       weak_factory_.GetWeakPtr(), request_source, locale,
                       pending_request_account, std::move(request));

    access_token_fetcher_ =
        std::make_unique<signin::PrimaryAccountAccessTokenFetcher>(
            signin::OAuthConsumerId::kAimEligibilityService, identity_manager_,
            std::move(callback),
            signin::PrimaryAccountAccessTokenFetcher::Mode::kWaitUntilAvailable,
            signin::ConsentLevel::kSignin);
  } else {
    SendServerEligibilityRequest(request_source, locale,
                                 pending_request_account, std::move(request),
                                 AuthenticationMethod::kCookie);
  }
}

void AimEligibilityService::OnAccessTokenAvailable(
    RequestSource request_source,
    const base::i18n::LanguageTag& locale,
    GaiaId pending_request_account,
    std::unique_ptr<network::ResourceRequest> request,
    GoogleServiceAuthError error,
    signin::AccessTokenInfo access_token_info) {
  access_token_fetcher_.reset();

  const bool has_token = !access_token_info.token.empty();
  LogEligibilityRequestOAuthTokenProvided(has_token, request_source);
  LogEligibilityRequestOAuthTokenFetchStatus(error.state(), request_source);

  AuthenticationMethod auth_method = AuthenticationMethod::kCookie;
  if (has_token) {
    auth_method = AuthenticationMethod::kOauth;
    request->headers.SetHeader(
        net::HttpRequestHeaders::kAuthorization,
        base::StrCat({"Bearer ", access_token_info.token}));
  } else {
    if (ShouldDropRequest()) {
      // Drop the request if the accounts in the cookie jar are not fresh. It
      // expected that `OnAccountsInCookieUpdated()` will be called when
      // the accounts in the cookie jar become fresh which will trigger another
      // request.
      return;
    }
    // If this state is reached then the effective account id is not the
    // primary account.
    pending_request_account = GetFirstAccountInCookieJarIfValid();
    ConfigureRequestCookiesAndCredentials(request.get(),
                                          /*use_oauth=*/false);
  }

  SendServerEligibilityRequest(request_source, locale, pending_request_account,
                               std::move(request), auth_method);
}

void AimEligibilityService::SendServerEligibilityRequest(
    RequestSource request_source,
    const base::i18n::LanguageTag& locale,
    GaiaId request_account,
    std::unique_ptr<network::ResourceRequest> request,
    AuthenticationMethod auth_method) {
  // The user may be signed in or not. But we only care about experiment IDs
  // from the variations server, which do not require the signed-in version of
  // this method.
  active_loader_ = variations::CreateSimpleURLLoaderWithVariationsHeader(
      std::move(request),
      variations::InIncognitoFromBool(configuration_.is_off_the_record),
      variations::SignedIn::kUnknown, kRequestTrafficAnnotation);

  if (GetServerEligibilityRequestMode() ==
      ServerEligibilityRequestMode::kPostWithProto) {
    omnibox::AimEligibilityClientRequest client_request;
    client_request.set_client_locale(std::string(locale.tag_string()));
    std::string request_body;
    client_request.SerializeToString(&request_body);
    active_loader_->AttachStringForUpload(request_body,
                                          "application/x-protobuf");
  }

  LogEligibilityRequestStatus(EligibilityRequestStatus::kSent, request_source);

  if (base::FeatureList::IsEnabled(
          omnibox::kAimServerEligibilityCustomRetryPolicyEnabled)) {
    // Other places in Chrome suggest that DNS and network change related
    // failures are common on startup and use the retry policy below.
    active_loader_->SetRetryOptions(
        kMaxRetries, network::SimpleURLLoader::RETRY_ON_NAME_NOT_RESOLVED |
                         network::SimpleURLLoader::RETRY_ON_NETWORK_CHANGE);
  }

  active_loader_->DownloadToStringOfUnboundedSizeUntilCrashAndDie(
      url_loader_factory_.get(),
      base::BindOnce(&AimEligibilityService::OnServerEligibilityResponse,
                     weak_factory_.GetWeakPtr(), request_source,
                     request_account, auth_method));
}

void AimEligibilityService::OnServerEligibilityResponse(
    RequestSource request_source,
    GaiaId response_account,
    AuthenticationMethod auth_method,
    std::optional<std::string> response_string) {
  const int response_code =
      active_loader_->ResponseInfo() && active_loader_->ResponseInfo()->headers
          ? active_loader_->ResponseInfo()->headers->response_code()
          : 0;
  const bool was_fetched_via_cache =
      active_loader_->ResponseInfo()
          ? active_loader_->ResponseInfo()->was_fetched_via_cache
          : false;
  const EligibilityRequestStatus request_status =
      was_fetched_via_cache ? EligibilityRequestStatus::kSuccessBrowserCache
                            : EligibilityRequestStatus::kSuccess;

  int num_retries = active_loader_->GetNumRetries();
  active_loader_.reset();

  ProcessServerEligibilityResponse(request_source, response_account,
                                   response_code, request_status, num_retries,
                                   auth_method, std::move(response_string));
}

void AimEligibilityService::ProcessServerEligibilityResponse(
    RequestSource request_source,
    GaiaId response_account,
    int response_code,
    EligibilityRequestStatus request_status,
    int num_retries,
    AuthenticationMethod auth_method,
    std::optional<std::string> response_string) {
  LogEligibilityRequestResponseCode(response_code, request_source);

  const bool custom_retry_policy_enabled = base::FeatureList::IsEnabled(
      omnibox::kAimServerEligibilityCustomRetryPolicyEnabled);

  if (response_code != 200 || !response_string) {
    LogEligibilityRequestStatus(EligibilityRequestStatus::kErrorResponse,
                                request_source);
    if (custom_retry_policy_enabled) {
      base::UmaHistogramExactLinear(
          kEligibilityRequestRetriesFailedHistogramName, num_retries,
          kMaxRetries + 1);
    }
    return;
  }

  if (custom_retry_policy_enabled) {
    base::UmaHistogramExactLinear(
        kEligibilityRequestRetriesSucceededHistogramName, num_retries,
        kMaxRetries + 1);
  }

  omnibox::AimEligibilityResponse response_proto;
  if (!ParseResponseString(*response_string, &response_proto)) {
    LogEligibilityRequestStatus(EligibilityRequestStatus::kFailedToParse,
                                request_source);
    return;
  }

  LogEligibilityRequestStatus(request_status, request_source);
  const EligibilityResponseSource response_source =
      request_status == EligibilityRequestStatus::kSuccessBrowserCache
          ? EligibilityResponseSource::kBrowserCache
          : EligibilityResponseSource::kServer;
  most_recent_response_account_ = response_account;

  UpdateMostRecentResponse(response_proto, response_source, auth_method);

  bool response_account_mismatch =
      most_recent_response_account_ != GetActiveAccount();
  LogEligibilityResponseAccountMismatch(response_account_mismatch,
                                        request_source);

  LogEligibilityResponse(request_source, response_proto);
}

std::string AimEligibilityService::GetHistogramNameSlicedByRequestSource(
    const std::string& histogram_name,
    RequestSource request_source) const {
  return base::StrCat(
      {histogram_name, ".", RequestSourceToString(request_source)});
}

void AimEligibilityService::LogEligibilityRequestPrimaryAccountExists(
    bool exists,
    RequestSource request_source) const {
  const auto& name = kEligibilityRequestPrimaryAccountExistsHistogramName;
  const auto& sliced_name =
      GetHistogramNameSlicedByRequestSource(name, request_source);
  base::UmaHistogramBoolean(name, exists);
  base::UmaHistogramBoolean(sliced_name, exists);
}

void AimEligibilityService::LogEligibilityRequestPrimaryAccountInCookieJar(
    bool in_cookie_jar,
    RequestSource request_source) const {
  const auto& name = kEligibilityRequestPrimaryAccountInCookieJarHistogramName;
  const auto& sliced_name =
      GetHistogramNameSlicedByRequestSource(name, request_source);
  base::UmaHistogramBoolean(name, in_cookie_jar);
  base::UmaHistogramBoolean(sliced_name, in_cookie_jar);
}

void AimEligibilityService::LogEligibilityRequestPrimaryAccountIndex(
    size_t session_index,
    RequestSource request_source) const {
  const auto& name = kEligibilityRequestPrimaryAccountIndexHistogramName;
  const auto& sliced_name =
      GetHistogramNameSlicedByRequestSource(name, request_source);
  base::UmaHistogramSparse(name, session_index);
  base::UmaHistogramSparse(sliced_name, session_index);
}

void AimEligibilityService::LogEligibilityRequestStatus(
    EligibilityRequestStatus status,
    RequestSource request_source) const {
  const auto& name = kEligibilityRequestStatusHistogramName;
  const auto& sliced_name =
      GetHistogramNameSlicedByRequestSource(name, request_source);
  base::UmaHistogramEnumeration(name, status);
  base::UmaHistogramEnumeration(sliced_name, status);
}

void AimEligibilityService::LogEligibilityRequestOAuthTokenFetchStatus(
    GoogleServiceAuthError::State state,
    RequestSource request_source) const {
  const auto& name = kEligibilityRequestOAuthTokenFetchStatusHistogramName;
  const auto& sliced_name =
      GetHistogramNameSlicedByRequestSource(name, request_source);
  base::UmaHistogramEnumeration(name, state,
                                GoogleServiceAuthError::NUM_STATES);
  base::UmaHistogramEnumeration(sliced_name, state,
                                GoogleServiceAuthError::NUM_STATES);
}

void AimEligibilityService::LogEligibilityRequestOAuthTokenProvided(
    bool has_token,
    RequestSource request_source) const {
  const auto& name = kEligibilityRequestOAuthTokenProvidedHistogramName;
  const auto& sliced_name =
      GetHistogramNameSlicedByRequestSource(name, request_source);
  base::UmaHistogramBoolean(name, has_token);
  base::UmaHistogramBoolean(sliced_name, has_token);
}

void AimEligibilityService::LogEligibilityRequestOAuthFallback(
    bool fallback_happened,
    RequestSource request_source) const {
  const auto& name = kEligibilityRequestOAuthFallbackHistogramName;
  const auto& sliced_name =
      GetHistogramNameSlicedByRequestSource(name, request_source);
  base::UmaHistogramBoolean(name, fallback_happened);
  base::UmaHistogramBoolean(sliced_name, fallback_happened);
}

void AimEligibilityService::LogEligibilityRequestResponseCode(
    int response_code,
    RequestSource request_source) const {
  const auto& name = kEligibilityRequestResponseCodeHistogramName;
  const auto& sliced_name =
      GetHistogramNameSlicedByRequestSource(name, request_source);
  base::UmaHistogramSparse(name, response_code);
  base::UmaHistogramSparse(sliced_name, response_code);
}

void AimEligibilityService::LogEligibilityResponse(
    RequestSource request_source,
    const omnibox::AimEligibilityResponse& response) const {
  const auto& prefix = kEligibilityResponseHistogramPrefix;
  const auto& sliced_prefix =
      GetHistogramNameSlicedByRequestSource(prefix, request_source);
  base::UmaHistogramBoolean(base::StrCat({prefix, ".is_eligible"}),
                            response.is_eligible());
  base::UmaHistogramBoolean(base::StrCat({sliced_prefix, ".is_eligible"}),
                            response.is_eligible());
  base::UmaHistogramBoolean(base::StrCat({prefix, ".is_pdf_upload_eligible"}),
                            response.is_pdf_upload_eligible());
  base::UmaHistogramBoolean(
      base::StrCat({sliced_prefix, ".is_pdf_upload_eligible"}),
      response.is_pdf_upload_eligible());
  base::UmaHistogramSparse(base::StrCat({prefix, ".session_index"}),
                           response.session_index());
  base::UmaHistogramSparse(base::StrCat({sliced_prefix, ".session_index"}),
                           response.session_index());
  base::UmaHistogramBoolean(base::StrCat({prefix, ".is_deep_search_eligible"}),
                            response.is_deep_search_eligible());
  base::UmaHistogramBoolean(
      base::StrCat({sliced_prefix, ".is_deep_search_eligible"}),
      response.is_deep_search_eligible());
  base::UmaHistogramBoolean(
      base::StrCat({prefix, ".is_image_generation_eligible"}),
      response.is_image_generation_eligible());
  base::UmaHistogramBoolean(
      base::StrCat({sliced_prefix, ".is_image_generation_eligible"}),
      response.is_image_generation_eligible());
  base::UmaHistogramBoolean(
      base::StrCat({sliced_prefix, ".is_cobrowse_eligible"}),
      response.is_cobrowse_eligible());
  base::UmaHistogramBoolean(base::StrCat({prefix, ".is_cobrowse_eligible"}),
                            response.is_cobrowse_eligible());
  base::UmaHistogramBoolean(
      base::StrCat({sliced_prefix, ".is_fusebox_eligible"}),
      response.is_fusebox_eligible());
  base::UmaHistogramBoolean(base::StrCat({prefix, ".is_fusebox_eligible"}),
                            response.is_fusebox_eligible());
}

void AimEligibilityService::LogEligibilityResponseChanges(
    const omnibox::AimEligibilityResponse& old_response,
    const omnibox::AimEligibilityResponse& new_response) const {
  const auto& prefix = kEligibilityResponseChangeHistogramPrefix;
  base::UmaHistogramBoolean(
      base::StrCat({prefix, ".is_eligible"}),
      old_response.is_eligible() != new_response.is_eligible());
  base::UmaHistogramBoolean(base::StrCat({prefix, ".is_pdf_upload_eligible"}),
                            old_response.is_pdf_upload_eligible() !=
                                new_response.is_pdf_upload_eligible());
  base::UmaHistogramBoolean(
      base::StrCat({prefix, ".session_index"}),
      old_response.session_index() != new_response.session_index());
  base::UmaHistogramBoolean(base::StrCat({prefix, ".is_deep_search_eligible"}),
                            old_response.is_deep_search_eligible() !=
                                new_response.is_deep_search_eligible());
  base::UmaHistogramBoolean(
      base::StrCat({prefix, ".is_image_generation_eligible"}),
      old_response.is_image_generation_eligible() !=
          new_response.is_image_generation_eligible());
  base::UmaHistogramBoolean(base::StrCat({prefix, ".is_cobrowse_eligible"}),
                            old_response.is_cobrowse_eligible() !=
                                new_response.is_cobrowse_eligible());
  base::UmaHistogramBoolean(
      base::StrCat({prefix, ".is_fusebox_eligible"}),
      old_response.is_fusebox_eligible() != new_response.is_fusebox_eligible());
}

void AimEligibilityService::LogEligibilityRequestDebounced(
    bool is_debounced,
    RequestSource request_source) const {
  const auto& name = kEligibilityRequestDebouncedHistogramName;
  const auto& sliced_name =
      GetHistogramNameSlicedByRequestSource(name, request_source);
  base::UmaHistogramBoolean(name, is_debounced);
  base::UmaHistogramBoolean(sliced_name, is_debounced);
}

void AimEligibilityService::LogEligibilityResponseAccountMismatch(
    bool response_account_mismatch,
    RequestSource request_source) const {
  const auto& name = kEligibilityResponseAccountMismatchHistogramName;
  const auto& sliced_name =
      GetHistogramNameSlicedByRequestSource(name, request_source);
  base::UmaHistogramBoolean(name, response_account_mismatch);
  base::UmaHistogramBoolean(sliced_name, response_account_mismatch);
}
