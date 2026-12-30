// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/safe_browsing/core/browser/realtime/chrome_enterprise_url_lookup_service.h"

#include <optional>
#include <string_view>
#include <utility>

#include "base/command_line.h"
#include "base/containers/fixed_flat_set.h"
#include "base/functional/callback.h"
#include "base/task/sequenced_task_runner.h"
#include "build/build_config.h"
#include "components/enterprise/common/proto/connectors.pb.h"
#include "components/enterprise/common/proto/synced/browser_events.pb.h"
#include "components/enterprise/connectors/core/common.h"
#include "components/enterprise/connectors/core/connectors_service_base.h"
#include "components/google/core/common/google_util.h"
#include "components/policy/core/common/cloud/dm_token.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/policy_types.h"
#include "components/prefs/pref_service.h"
#include "components/safe_browsing/core/browser/realtime/policy_engine.h"
#include "components/safe_browsing/core/browser/realtime/url_lookup_service_base.h"
#include "components/safe_browsing/core/browser/referrer_chain_provider.h"
#include "components/safe_browsing/core/browser/safe_browsing_token_fetcher.h"
#include "components/safe_browsing/core/browser/sync/sync_utils.h"
#include "components/safe_browsing/core/browser/verdict_cache_manager.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/safe_browsing/core/common/proto/csd.pb.h"
#include "components/safe_browsing/core/common/proto/realtimeapi.pb.h"
#include "components/safe_browsing/core/common/safebrowsing_switches.h"
#include "components/safe_browsing/core/common/utils.h"
#include "components/sessions/core/session_id.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace safe_browsing {

namespace {

// From chrome/common/webui_url_constants.h
inline constexpr char kChromeUINewTabPageURL[] = "chrome://new-tab-page/";
inline constexpr char kChromeUINewTabURL[] = "chrome://newtab/";
inline constexpr char kChromeNativeNewTabURL[] = "chrome-native://newtab/";
inline constexpr char kChromeUIOmniboxPopupAimURL[] =
    "chrome://omnibox-popup.top-chrome/omnibox_popup_aim.html";
inline constexpr char kChromeUIOmniboxPopupURL[] =
    "chrome://omnibox-popup.top-chrome/";

// Search warmup page loaded in the background by the omnibox.
inline constexpr char kWarmupURL[] =
    "https://www.google.com/search/warmup.html";

// From content/public/common/url_constants.h
inline constexpr char kChromeUIScheme[] = "chrome";

// Return an override for the Url filtering endpoint set via command line.
std::optional<GURL> GetUrlOverride(bool is_command_line_switch_supported) {
  // Ignore this flag on Stable and Beta to avoid abuse.
  if (!is_command_line_switch_supported) {
    return std::nullopt;
  }

  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
  if (command_line->HasSwitch(switches::kUrlFilteringEndpointFlag)) {
    GURL url = GURL(
        command_line->GetSwitchValueASCII(switches::kUrlFilteringEndpointFlag));
    if (url.is_valid()) {
      return url;
    } else {
      LOG(ERROR) << "--" << switches::kUrlFilteringEndpointFlag
                 << " is set to an invalid URL";
    }
  }

  return std::nullopt;
}

}  // namespace

ChromeEnterpriseRealTimeUrlLookupService::
    ChromeEnterpriseRealTimeUrlLookupService(
        scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
        VerdictCacheManager* cache_manager,
        base::RepeatingCallback<ChromeUserPopulation()>
            get_user_population_callback,
        std::unique_ptr<SafeBrowsingTokenFetcher> token_fetcher,
        enterprise_connectors::ConnectorsServiceBase* connectors_service,
        ReferrerChainProvider* referrer_chain_provider,
        PrefService* pref_service,
        WebUIDelegate* webui_delegate,
        signin::IdentityManager* identity_manager,
        policy::ManagementService* management_service,
        bool is_off_the_record,
        bool is_guest_session,
        bool is_isolated_profile,
        base::RepeatingCallback<std::string()> get_profile_email_callback,
        base::RepeatingCallback<std::string(const GURL&)>
            get_content_area_account_email_callback,
        base::RepeatingCallback<bool()> is_profile_affiliated_callback,
        bool is_command_line_switch_supported,
        IntelligentScanDelegate* intelligent_scan_delegate,
        base::RepeatingCallback<network::mojom::NetworkContext*()>
            network_context_getter,
        GetEventInitiatorCallback get_event_initiator_callback)
    : RealTimeUrlLookupServiceBase(url_loader_factory,
                                   cache_manager,
                                   get_user_population_callback,
                                   referrer_chain_provider,
                                   std::move(token_fetcher),
                                   pref_service,
                                   webui_delegate,
                                   intelligent_scan_delegate,
                                   std::move(network_context_getter)),
      connectors_service_(connectors_service),
      pref_service_(pref_service),
      identity_manager_(identity_manager),
      management_service_(management_service),
      is_off_the_record_(is_off_the_record),
      is_guest_session_(is_guest_session),
      is_isolated_profile_(is_isolated_profile),
      get_profile_email_callback_(get_profile_email_callback),
      get_content_area_account_email_callback_(
          get_content_area_account_email_callback),
      is_profile_affiliated_callback_(is_profile_affiliated_callback),
      is_command_line_switch_supported_(is_command_line_switch_supported),
      get_event_initiator_callback_(std::move(get_event_initiator_callback)) {}

ChromeEnterpriseRealTimeUrlLookupService::
    ~ChromeEnterpriseRealTimeUrlLookupService() = default;

bool ChromeEnterpriseRealTimeUrlLookupService::CanPerformFullURLLookup() const {
  return RealTimePolicyEngine::CanPerformEnterpriseFullURLLookup(
      pref_service_,
      connectors_service_->GetDMTokenForRealTimeUrlCheck().has_value(),
      is_off_the_record_, is_guest_session_, is_isolated_profile_);
}

bool ChromeEnterpriseRealTimeUrlLookupService::
    CanPerformFullURLLookupWithToken() const {
  if (!CanPerformFullURLLookup()) {
    return false;
  }

  // Don't allow using the access token if the managed profile doesn't match the
  // managed device and the URL check is set at device level.
  if (management_service_->HasManagementAuthority(
          policy::EnterpriseManagementAuthority::CLOUD_DOMAIN) &&
      !is_profile_affiliated_callback_.Run() &&
      connectors_service_->GetRealtimeUrlCheckScope().value() ==
          policy::POLICY_SCOPE_MACHINE) {
    return false;
  }

  return safe_browsing::SyncUtils::IsPrimaryAccountSignedIn(identity_manager_);
}

int ChromeEnterpriseRealTimeUrlLookupService::GetReferrerUserGestureLimit()
    const {
  return 2;
}

bool ChromeEnterpriseRealTimeUrlLookupService::CanSendPageLoadToken() const {
  // Page load token is disabled for enterprise users.
  return false;
}

bool ChromeEnterpriseRealTimeUrlLookupService::
    CanIncludeIpAddressesInReferrerChain() const {
  return true;
}

bool ChromeEnterpriseRealTimeUrlLookupService::
    CanIncludeSubframeUrlInReferrerChain() const {
  return false;
}

bool ChromeEnterpriseRealTimeUrlLookupService::CanCheckSafeBrowsingDb() const {
  // Check database if safe browsing is enabled.
  return safe_browsing::IsSafeBrowsingEnabled(*pref_service_);
}

bool ChromeEnterpriseRealTimeUrlLookupService::
    CanCheckSafeBrowsingHighConfidenceAllowlist() const {
  // Check allowlist if it can check database and allowlist bypass is
  // disabled.
  return CanCheckSafeBrowsingDb() && !CanPerformFullURLLookup();
}

std::optional<std::string>
ChromeEnterpriseRealTimeUrlLookupService::GetDMTokenString() const {
  DCHECK(connectors_service_);
  base::expected<std::string, enterprise_connectors::ConnectorsServiceBase::
                                  NoDMTokenForRealTimeUrlCheckReason>
      dm_token = connectors_service_->GetDMTokenForRealTimeUrlCheck();
  if (dm_token.has_value()) {
    return dm_token.value();
  }
  return std::nullopt;
}

GURL ChromeEnterpriseRealTimeUrlLookupService::GetRealTimeLookupUrl() const {
  // TODO(471183759): Remove this after the experiment is done.
  if (base::FeatureList::IsEnabled(kEnterpriseRealTimeUrlCheckNewUrl)) {
    return GetUrlOverride(is_command_line_switch_supported_)
        .value_or(
            GURL("https://safebrowsing.google.com/enterprise/url/report"));
  }

  return GetUrlOverride(is_command_line_switch_supported_)
      .value_or(GURL("https://enterprise-safebrowsing.googleapis.com/"
                     "safebrowsing/clientreport/realtime"));
}

net::NetworkTrafficAnnotationTag
ChromeEnterpriseRealTimeUrlLookupService::GetTrafficAnnotationTag() const {
  // Safe Browsing Zwieback cookies are not sent for enterprise users, because
  // DM tokens are sufficient for identification purposes.
  return net::DefineNetworkTrafficAnnotation(
      "enterprise_safe_browsing_realtime_url_lookup",
      R"(
        semantics {
          sender: "Safe Browsing"
          description:
            "This is an enterprise-only feature. "
            "When Safe Browsing can't detect that a URL is safe based on its "
            "local database, it sends the top-level URL to Google to verify it "
            "before showing a warning to the user."
          trigger:
            "When the enterprise policy EnterpriseRealTimeUrlCheckMode is set "
            "and a main frame URL fails to match the local hash-prefix "
            "database of known safe URLs and a valid result from a prior "
            "lookup is not already cached, this will be sent."
          data:
            "The main frame URL that did not match the local safelist and "
            "the DM token of the device."
          destination: GOOGLE_OWNED_SERVICE
          api_service_name: "safebrowsingrealtime.googleapis.com"
        }
        policy {
          cookies_allowed: NO
          setting:
            "This is disabled by default and can only be enabled by policy "
            "through the Google Admin console."
          chrome_policy {
            EnterpriseRealTimeUrlCheckMode {
              EnterpriseRealTimeUrlCheckMode: 0
            }
          }
        })");
}

std::string ChromeEnterpriseRealTimeUrlLookupService::GetMetricSuffix() const {
  return ".Enterprise";
}

bool ChromeEnterpriseRealTimeUrlLookupService::
    ShouldOverrideKnownSafeUrlDecision(const GURL& url) const {
  static constexpr auto kSkippedChromeUIUrls =
      base::MakeFixedFlatSet<std::string_view>({
          kChromeUINewTabPageURL,
          kChromeUINewTabURL,
          kChromeUIOmniboxPopupAimURL,
          kChromeUIOmniboxPopupURL,
      });

  // Override safe chrome:// scheme decisions unless one of
  // kSkippedChromeUIUrls. `GURL::spec()` must not be called on invalid URLs.
  return url.is_valid() && url.SchemeIs(kChromeUIScheme) &&
         !kSkippedChromeUIUrls.contains(url.spec());
}

// LINT.IfChange(CanCheckUrl)
bool ChromeEnterpriseRealTimeUrlLookupService::CanCheckUrl(const GURL& url) {
  // Any URL not on kSkippedChromeUIUrls or kSkippedUrls can be checked
  // in the enterprise case since URLs that might return false when passed to
  // `safe_browsing::CanGetReputationOfUrl` could still trigger DLP rules. For
  // example, this includes publicly routable IP addresses.
  if (url.SchemeIs(kChromeUIScheme)) {
    return ShouldOverrideKnownSafeUrlDecision(url);
  }
  if (base::FeatureList::IsEnabled(kEnterpriseRealTimeUrlCheckUrlSkiplist)) {
#if BUILDFLAG(IS_ANDROID)
    // TODO(b/568906444): validate kEnterpriseRealTimeUrlCheckUrlSkiplist and
    // clean up this check
    if (url.IsAboutBlank()) {
      return false;
    }
#endif  // BUILDFLAG(IS_ANDROID)

    static constexpr auto kSkippedUrls =
        base::MakeFixedFlatSet<std::string_view>({
            kChromeNativeNewTabURL,
            kWarmupURL,
        });

    // `GURL::spec()` must not be called on invalid URLs.
    if (!url.is_valid() || kSkippedUrls.contains(url.spec())) {
      return false;
    }
    // The warmup page follows the Google search host override. Pre-check
    // non-host components and delegate the host check so other URLs don't
    // query the feature.
    if (url.SchemeIs(url::kHttpsScheme) && !url.has_port() &&
        !url.has_query() && !url.has_ref() &&
        url.path() == google_util::kGoogleSearchPrewarmPath &&
        google_util::MatchesGoogleSearchHostOverride(url.host()) &&
        url == google_util::ApplyGoogleSearchHostOverride(GURL(kWarmupURL))) {
      return false;
    }
    return true;
  }
  return true;
}
// LINT.ThenChange(//chrome/browser/enterprise/data_protection/data_protection_navigation_observer_unittest.cc:CanCheckUrl)

bool ChromeEnterpriseRealTimeUrlLookupService::ShouldIncludeCredentials()
    const {
  return false;
}

std::optional<base::Time> ChromeEnterpriseRealTimeUrlLookupService::
    GetMinAllowedTimestampForReferrerChains() const {
  // Enterprise URL lookup is enabled at startup and managed by the admin, so
  // all referrer URLs should be included in the referrer chain.
  return std::nullopt;
}

bool ChromeEnterpriseRealTimeUrlLookupService::CanSendRTSampleRequest() const {
  // Do not send sampled pings for enterprise users.
  return false;
}

std::string ChromeEnterpriseRealTimeUrlLookupService::GetUserEmail() const {
  return get_profile_email_callback_.Run();
}

std::string ChromeEnterpriseRealTimeUrlLookupService::GetBrowserDMTokenString()
    const {
  return connectors_service_->GetBrowserDmToken().value_or("");
}

std::string ChromeEnterpriseRealTimeUrlLookupService::GetProfileDMTokenString()
    const {
#if !BUILDFLAG(IS_CHROMEOS)
  if (!connectors_service_->GetBrowserDmToken().has_value() ||
      is_profile_affiliated_callback_.Run()) {
    return connectors_service_->GetProfileDmToken().value_or("");
  }
#endif
  return "";
}

std::unique_ptr<enterprise_connectors::ClientMetadata>
ChromeEnterpriseRealTimeUrlLookupService::GetClientMetadata() const {
  return connectors_service_->BuildClientMetadata(true);
}

std::string
ChromeEnterpriseRealTimeUrlLookupService::GetContentAreaAccountEmail(
    const GURL& tab_url) const {
  return get_content_area_account_email_callback_.Run(tab_url);
}

std::optional<chrome::cros::reporting::proto::EventInitiatorInfo>
ChromeEnterpriseRealTimeUrlLookupService::GetEventInitiator(
    SessionID tab_id) const {
  if (!get_event_initiator_callback_ || !tab_id.is_valid()) {
    return std::nullopt;
  }
  return get_event_initiator_callback_.Run(tab_id);
}

}  // namespace safe_browsing
